use mactype_service_contract::{
    HealthReport, HealthState, InjectionTelemetry, ReadinessReport, RendererRuntimeBinding,
    StructuredServiceError,
};

use super::{HealthPublisher, HostError, RuntimeInitializer, ServiceRuntime, StopSignal};
use crate::{HostEvent, ServiceStatus, StartupError, StatusReporter};

const ERROR_SERVICE_SPECIFIC_ERROR: u32 = 1066;

impl ServiceRuntime<'_> {
    pub fn run(
        &self,
        status: &dyn StatusReporter,
        health: &dyn HealthPublisher,
        initializer: &dyn RuntimeInitializer,
        stop: &dyn StopSignal,
    ) -> Result<(), HostError> {
        if let Err(error) = status.report(ServiceStatus::start_pending(1, 10_000)) {
            return Err(self.report_io_failure(
                status,
                health,
                "start-pending-report-failed",
                error,
            ));
        }
        if let Err(error) = health.publish(&HealthReport::initializing(self.service_version)) {
            return Err(self.report_io_failure(
                status,
                health,
                "initializing-health-publish-failed",
                error,
            ));
        }

        let mut initialized = match initializer.initialize() {
            Ok(initialized) => initialized,
            Err(StartupError::Stopped(error)) => {
                return self.report_supported_stop(status, health, &error);
            }
            Err(StartupError::Failed(error)) => {
                self.report_failure(status, health, &error);
                return Err(HostError::Runtime(error));
            }
        };

        if let Err(error) = status.report(ServiceStatus::running()) {
            return Err(self.report_io_failure(
                status,
                health,
                "running-status-report-failed",
                error,
            ));
        }
        let mut ready = HealthReport::ready(
            self.service_version,
            Some(initialized.binding.profile_digest().to_string()),
        );
        ready.readiness = initialized.readiness;
        if ready.validate().is_err() {
            let error = StructuredServiceError {
                code: "readiness-incomplete".to_owned(),
                message: "required runtime components are not ready".to_owned(),
                win32_error: None,
            };
            self.report_failure(status, health, &error);
            return Err(HostError::Runtime(error));
        }
        if let Err(publish_error) = health.publish(&ready) {
            let error = StructuredServiceError {
                code: "health-publish-failed".to_owned(),
                message: publish_error.to_string(),
                win32_error: publish_error.raw_os_error().map(|code| code as u32),
            };
            self.report_failure(status, health, &error);
            return Err(HostError::Runtime(error));
        }
        self.events.record(HostEvent::ServiceStarted {
            version: self.service_version.to_owned(),
        });

        let runtime_health = RuntimeHealthReporter {
            publisher: health,
            service_version: self.service_version,
            binding: initialized.binding,
            events: self.events.as_ref(),
        };
        let wait_result = match initialized.driver.as_mut() {
            Some(driver) => driver.run(stop, &runtime_health),
            None => stop.wait(),
        };
        let terminal_error = match wait_result {
            Ok(()) => None,
            Err(error) if stop.stop_requested() => Some(error),
            Err(error) => {
                self.report_failure(status, health, &error);
                return Err(HostError::Runtime(error));
            }
        };

        let _ = health.publish(&HealthReport::unknown(self.service_version, terminal_error));
        self.events.record(HostEvent::ServiceStopped);
        if let Err(error) = status.report(ServiceStatus::stopped()) {
            return Err(self.report_io_failure(
                status,
                health,
                "stopped-status-report-failed",
                error,
            ));
        }
        Ok(())
    }

    fn report_supported_stop(
        &self,
        status: &dyn StatusReporter,
        health: &dyn HealthPublisher,
        error: &StructuredServiceError,
    ) -> Result<(), HostError> {
        let _ = health.publish(&HealthReport::unknown(
            self.service_version,
            Some(error.clone()),
        ));
        self.events.record(HostEvent::ServiceStartSkipped {
            error: error.clone(),
        });
        if let Err(error) = status.report(ServiceStatus::stopped()) {
            return Err(self.report_io_failure(
                status,
                health,
                "stopped-status-report-failed",
                error,
            ));
        }
        Ok(())
    }

    fn report_io_failure(
        &self,
        status: &dyn StatusReporter,
        health: &dyn HealthPublisher,
        code: &str,
        error: std::io::Error,
    ) -> HostError {
        let structured = StructuredServiceError {
            code: code.to_owned(),
            message: error.to_string(),
            win32_error: error.raw_os_error().map(|value| value as u32),
        };
        self.report_failure(status, health, &structured);
        HostError::Io(error)
    }

    fn report_failure(
        &self,
        status: &dyn StatusReporter,
        health: &dyn HealthPublisher,
        error: &StructuredServiceError,
    ) {
        if health
            .publish(&HealthReport::failed(self.service_version, error.clone()))
            .is_ok()
        {
            self.events.record(HostEvent::HealthChanged {
                state: HealthState::Failed,
                error: Some(error.clone()),
            });
        }
        let _ = status.report(ServiceStatus::stopped_with_error(
            ERROR_SERVICE_SPECIFIC_ERROR,
            1,
        ));
    }
}

pub struct RuntimeHealthReporter<'a> {
    publisher: &'a dyn HealthPublisher,
    service_version: &'a str,
    binding: RendererRuntimeBinding,
    events: &'a dyn crate::HostEventSink,
}

impl RuntimeHealthReporter<'_> {
    pub fn report(
        &self,
        health: HealthState,
        readiness: ReadinessReport,
        injection: InjectionTelemetry,
        last_error: Option<StructuredServiceError>,
    ) -> Result<(), StructuredServiceError> {
        let invalid = || StructuredServiceError {
            code: "runtime-health-invalid".to_owned(),
            message: "the runtime attempted to publish an invalid health report".to_owned(),
            win32_error: None,
        };
        let digest = Some(self.binding.profile_digest().to_string());
        let mut report = match (health, last_error) {
            (HealthState::Ready, None) => HealthReport::ready(self.service_version, digest),
            (HealthState::Degraded, Some(error)) => {
                HealthReport::degraded(self.service_version, digest, error)
            }
            (HealthState::Failed, Some(error)) => {
                let mut report = HealthReport::failed(self.service_version, error);
                report.active_profile_digest = digest;
                report
            }
            (HealthState::Unknown, error) => {
                let mut report = HealthReport::unknown(self.service_version, error);
                report.active_profile_digest = digest;
                report
            }
            _ => return Err(invalid()),
        };
        report.readiness = readiness;
        report.injection = injection;
        report.validate().map_err(|_| invalid())?;
        self.publisher
            .publish(&report)
            .map_err(|error| StructuredServiceError {
                code: "health-publish-failed".to_owned(),
                message: error.to_string(),
                win32_error: error.raw_os_error().map(|code| code as u32),
            })?;
        self.events.record(HostEvent::HealthChanged {
            state: report.health,
            error: report.last_error.clone(),
        });
        Ok(())
    }
}
