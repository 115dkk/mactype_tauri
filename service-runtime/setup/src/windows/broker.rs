mod profile;
mod service;

use mactype_service_contract::{BrokerCommand, MachinePaths};

use super::{known_folders, machine_lock, runtime_recovery, scm};
use crate::{OpenServiceObservation, ProfileStore, RuntimeInstaller, SetupError};

struct BrokerContext {
    paths: MachinePaths,
    manager: scm::ServiceManager,
}

impl BrokerContext {
    /// Leaves the runtime of a stopped service. Without a profile beside the
    /// module, injected programs stop relaying and a start by SCM ends at once.
    /// The one stop that keeps it is a finished migration that waits for a
    /// Windows restart: SCM alone starts this service then.
    fn settle_stopped_runtime(&self) -> Result<(), SetupError> {
        let store = ProfileStore::new(self.paths.clone());
        if self.manager.legacy_retires_at_restart()?
            && !RuntimeInstaller::new(self.paths.clone()).migration_is_in_progress()?
        {
            store.materialize_active_runtime()?;
        } else {
            store.suspend_active_runtime()?;
        }
        Ok(())
    }
}

pub(super) fn run(
    command: BrokerCommand,
    profile_input: Option<&[u8]>,
) -> Result<String, SetupError> {
    let _setup_lock = machine_lock::MachineSetupLock::acquire()?;
    let paths = known_folders::machine_paths()?;
    super::prepare_event_log_directory(&paths)?;
    prepare_machine_storage_for_command(command, paths.service_root())?;
    let manager =
        scm::ServiceManager::connect(paths.service_root().to_owned()).map_err(|error| {
            error.at_machine_path("connect to Service Control Manager", paths.service_root())
        })?;
    runtime_recovery::recover(&paths, &manager).map_err(|error| {
        error.at_machine_path("recover protected runtime state", paths.service_root())
    })?;
    ProfileStore::new(paths.clone())
        .recover_interrupted_activation()
        .map_err(|error| {
            error.at_machine_path("recover protected profile state", paths.active_profile())
        })?;
    let context = BrokerContext { paths, manager };
    match context.manager.observe_fixed_service() {
        OpenServiceObservation::OwnedRunning => {
            ProfileStore::new(context.paths.clone()).synchronize_active_runtime()?;
        }
        OpenServiceObservation::Absent => {
            ProfileStore::new(context.paths.clone()).suspend_active_runtime()?;
        }
        OpenServiceObservation::OwnedStopped => context.settle_stopped_runtime()?,
        OpenServiceObservation::Foreign | OpenServiceObservation::Unknown => {}
    }

    match command {
        BrokerCommand::Install => service::install(&context),
        BrokerCommand::Upgrade => service::upgrade(&context),
        BrokerCommand::Repair => service::repair(&context),
        BrokerCommand::Remove => service::remove(&context),
        BrokerCommand::Start => service::start(&context),
        BrokerCommand::Stop => service::stop(&context),
        BrokerCommand::RestoreRuntime => service::restore_runtime(&context),
        BrokerCommand::PublishProfile => profile::publish(&context, profile_input),
        BrokerCommand::Rollback => profile::rollback(&context),
        BrokerCommand::MigrateFromLegacy => Err(SetupError::Runtime(
            "legacy migration requires the separately verified migration workflow".to_owned(),
        )),
    }
}

pub(super) fn prepare_machine_storage_for_command(
    command: BrokerCommand,
    service_root: &std::path::Path,
) -> Result<(), SetupError> {
    if command == BrokerCommand::Repair {
        super::acl::harden_machine_directory(service_root)?;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use std::sync::mpsc;
    use std::time::Duration;

    use super::*;

    #[test]
    fn machine_setup_lock_rejects_a_concurrent_writer_with_a_bounded_wait() {
        let (acquired_tx, acquired_rx) = mpsc::channel();
        let (release_tx, release_rx) = mpsc::channel();
        let holder = std::thread::spawn(move || {
            let _guard =
                match machine_lock::MachineSetupLock::acquire_for_test(Duration::from_secs(2)) {
                    Ok(guard) => guard,
                    Err(SetupError::Io(error)) if error.raw_os_error() == Some(1307) => {
                        acquired_tx.send(false).unwrap();
                        return;
                    }
                    Err(error) => panic!("failed to acquire the first setup lock: {error}"),
                };
            acquired_tx.send(true).unwrap();
            release_rx.recv().unwrap();
        });
        if !acquired_rx.recv().unwrap() {
            holder.join().unwrap();
            return;
        }

        let error = machine_lock::MachineSetupLock::acquire_for_test(Duration::from_millis(25))
            .unwrap_err();
        assert!(
            error
                .to_string()
                .contains("another machine setup operation"),
            "unexpected lock error: {error}"
        );

        release_tx.send(()).unwrap();
        holder.join().unwrap();
    }
}
