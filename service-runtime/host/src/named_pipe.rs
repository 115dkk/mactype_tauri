use std::io;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;

use mactype_service_contract::{HealthReport, MAX_HEALTH_BYTES};
use mactype_service_platform::{ConnectOutcome, NamedPipeServer, SecurityDescriptor};

use crate::{HealthPublisher, HostEvent, HostEventSink};

pub const HEALTH_PIPE_SECURITY_SDDL: &str = "D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GR;;;AU)";
const SETUP_HEALTH_PIPE_SECURITY_SDDL: &str = "D:P(A;;GA;;;SY)(A;;GA;;;BA)";

pub struct NamedPipeHealthPublisher {
    current: Arc<Mutex<Vec<u8>>>,
    stop: Arc<AtomicBool>,
    worker: Mutex<Option<JoinHandle<()>>>,
}

impl NamedPipeHealthPublisher {
    /// Any signed-in user can keep a single-instance public pipe busy, so setup
    /// gets one that only administrators may open.
    pub fn start(
        [setup, public, fallback]: [&str; 3],
        events: &dyn HostEventSink,
    ) -> io::Result<Self> {
        let setup = create_server(setup, SETUP_HEALTH_PIPE_SECURITY_SDDL)?;
        let public = create_server(public, HEALTH_PIPE_SECURITY_SDDL).or_else(|_| {
            let server = create_server(fallback, HEALTH_PIPE_SECURITY_SDDL)?;
            events.record(HostEvent::HealthPipeFallback);
            Ok::<_, io::Error>(server)
        })?;

        let current = Arc::new(Mutex::new(Vec::new()));
        let stop = Arc::new(AtomicBool::new(false));
        let worker_current = Arc::clone(&current);
        let worker_stop = Arc::clone(&stop);
        let worker = thread::spawn(move || {
            serve(&[setup, public], &worker_current, &worker_stop);
        });

        Ok(Self {
            current,
            stop,
            worker: Mutex::new(Some(worker)),
        })
    }
}

impl HealthPublisher for NamedPipeHealthPublisher {
    fn publish(&self, report: &HealthReport) -> io::Result<()> {
        let bytes = report
            .encode()
            .map_err(|error| io::Error::new(io::ErrorKind::InvalidData, error))?;
        *self
            .current
            .lock()
            .map_err(|_| io::Error::other("health report lock poisoned"))? = bytes;
        Ok(())
    }
}

impl Drop for NamedPipeHealthPublisher {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        if let Some(worker) = self.worker.lock().ok().and_then(|mut worker| worker.take()) {
            let _ = worker.join();
        }
    }
}

fn create_server(pipe_name: &str, sddl: &str) -> io::Result<NamedPipeServer> {
    let descriptor = SecurityDescriptor::from_sddl(sddl)?;
    NamedPipeServer::create(pipe_name, &descriptor, MAX_HEALTH_BYTES as u32)
}

fn serve(servers: &[NamedPipeServer], current: &Mutex<Vec<u8>>, stop: &AtomicBool) {
    while !stop.load(Ordering::Acquire) {
        for server in servers {
            match server.connect() {
                Ok(ConnectOutcome::Connected) => {
                    let bytes = match current.lock() {
                        Ok(current) => current.clone(),
                        Err(poisoned) => poisoned.into_inner().clone(),
                    };
                    if !bytes.is_empty() {
                        let _ = server.write_message(&bytes);
                    }
                    server.disconnect();
                }
                Ok(ConnectOutcome::Listening) => {}
                Err(_) => server.disconnect(),
            }
        }
        thread::sleep(Duration::from_millis(25));
    }
    // Dropping a server disconnects any attached client and closes the pipe.
}
