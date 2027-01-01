mod activation_transaction;
mod deferred_delete;
mod deployment;
mod generation_store;
mod journal;
mod retention;
mod uninstall;

use std::fs;
use std::path::{Path, PathBuf};

use mactype_service_contract::MachinePaths;

use self::activation_transaction::RuntimeActivationTransaction;
use self::generation_store::RuntimeGenerationStore;
use crate::storage::SetupError;

pub struct FixedPayload {
    root: PathBuf,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct InstalledRuntime {
    version: String,
    service_binary: PathBuf,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RuntimeServiceBinding {
    Candidate,
    Previous,
    Absent,
}

pub trait RuntimeService {
    fn inspect(
        &self,
        candidate: Option<&Path>,
        previous: Option<&Path>,
    ) -> Result<RuntimeServiceBinding, SetupError>;
    fn restore(&self, candidate: &Path, previous: Option<&Path>) -> Result<(), SetupError>;
    fn rollback_completed(&self, verb: &str);
}

#[derive(Debug, Clone, Copy)]
pub enum RuntimeVerb {
    Install,
    Repair,
    Upgrade,
    Bootstrap,
}

impl RuntimeVerb {
    fn name(self) -> &'static str {
        match self {
            Self::Install => "install",
            Self::Repair => "repair",
            Self::Upgrade => "upgrade",
            Self::Bootstrap => "bootstrap-install",
        }
    }
}

#[derive(Debug)]
pub enum RuntimeFailure {
    Restored(SetupError),
    RollbackFailed {
        verb: RuntimeVerb,
        operation: SetupError,
        restoration: SetupError,
    },
}

impl From<RuntimeFailure> for SetupError {
    fn from(value: RuntimeFailure) -> Self {
        match value {
            RuntimeFailure::Restored(error) => error,
            RuntimeFailure::RollbackFailed {
                verb: RuntimeVerb::Bootstrap,
                operation,
                restoration,
            } => Self::RollbackFailed {
                operation: format!("bootstrap failed ({operation})"),
                restoration: format!("rollback failed ({restoration})"),
            },
            RuntimeFailure::RollbackFailed {
                operation,
                restoration,
                ..
            } => Self::combine_operation_and_restore_error(operation, restoration),
        }
    }
}

impl InstalledRuntime {
    pub fn version(&self) -> &str {
        &self.version
    }

    pub fn service_binary(&self) -> &Path {
        &self.service_binary
    }
}

pub struct RuntimeInstaller {
    paths: MachinePaths,
}

impl RuntimeInstaller {
    pub const fn new(paths: MachinePaths) -> Self {
        Self { paths }
    }

    pub fn recover_before_maintenance(
        &self,
        service: &impl RuntimeService,
    ) -> Result<(), SetupError> {
        self.recover_runtime(service).map_err(|error| {
            error.at_machine_path("recover protected runtime state", self.paths.service_root())
        })?;
        crate::ProfileStore::new(self.paths.clone())
            .recover_interrupted_activation()
            .map_err(|error| {
                error.at_machine_path(
                    "recover protected profile state",
                    self.paths.active_profile(),
                )
            })?;
        Ok(())
    }

    pub fn recover_runtime(
        &self,
        service: &impl RuntimeService,
    ) -> Result<Option<InstalledRuntime>, SetupError> {
        self.recover_interrupted_activation_with_service_binding(
            |candidate, previous| service.inspect(candidate, previous),
            |candidate, previous| service.restore(candidate, previous),
        )
    }

    pub(crate) fn settle_stopped_runtime(&self, legacy_retires: bool) -> Result<(), SetupError> {
        let store = crate::ProfileStore::new(self.paths.clone());
        // After a completed migration SCM alone starts the service at reboot.
        if legacy_retires && !self.migration_is_in_progress()? {
            store.materialize_active_runtime()?;
        } else {
            store.suspend_active_runtime()?;
        }
        Ok(())
    }

    pub fn finish_bootstrap(
        &self,
        outcome: Result<crate::BootstrapOutcome, SetupError>,
        service: crate::OpenServiceObservation,
        legacy_retires: impl FnOnce() -> Result<bool, SetupError>,
    ) -> Result<crate::BootstrapOutcome, SetupError> {
        // SCM restarts a service that stops after reporting ready, and that restart needs the profile.
        if matches!(
            outcome,
            Ok(crate::BootstrapOutcome::Applied {
                service_started: true,
                ..
            })
        ) {
            return outcome;
        }
        let settlement = match service {
            crate::OpenServiceObservation::OwnedStopped => {
                legacy_retires().and_then(|retires| self.settle_stopped_runtime(retires))
            }
            crate::OpenServiceObservation::Absent => self.settle_stopped_runtime(false),
            _ => return outcome,
        };
        match (outcome, settlement) {
            (outcome, Ok(())) => outcome,
            (Ok(_), Err(error)) => Err(error),
            (Err(operation), Err(restoration)) => Err(RuntimeFailure::RollbackFailed {
                verb: RuntimeVerb::Bootstrap,
                operation,
                restoration,
            }
            .into()),
        }
    }

    pub fn maintain<T>(
        &self,
        service: &impl RuntimeService,
        verb: RuntimeVerb,
        operation: impl FnOnce() -> Result<T, SetupError>,
        restore: impl FnOnce(Option<InstalledRuntime>) -> Result<(), SetupError>,
    ) -> Result<T, RuntimeFailure> {
        operation().map_err(
            |operation| match self.recover_runtime(service).and_then(restore) {
                Ok(()) => {
                    service.rollback_completed(verb.name());
                    RuntimeFailure::Restored(operation)
                }
                Err(restoration) => RuntimeFailure::RollbackFailed {
                    verb,
                    operation,
                    restoration,
                },
            },
        )
    }

    fn activation_transaction(&self) -> RuntimeActivationTransaction<'_> {
        RuntimeActivationTransaction::new(&self.paths)
    }

    fn generation_store(&self) -> RuntimeGenerationStore<'_> {
        RuntimeGenerationStore::new(&self.paths)
    }

    /// Run inside `maintain` so the external binding is restored before the pointer.
    pub fn deploy_with_prepare_and_health_check<P, H, T>(
        &self,
        payload: &FixedPayload,
        prepare: P,
        health_check: H,
    ) -> Result<(InstalledRuntime, T), SetupError>
    where
        P: FnOnce(&Path) -> Result<T, SetupError>,
        H: FnOnce(&Path, &T) -> Result<(), SetupError>,
    {
        self.deploy(payload, prepare, health_check, false)
    }

    /// Same-version bindings count as the exact previous binding during recovery.
    pub fn repair_current_with_prepare_and_health_check<P, H, T>(
        &self,
        payload: &FixedPayload,
        prepare: P,
        health_check: H,
    ) -> Result<(InstalledRuntime, T), SetupError>
    where
        P: FnOnce(&Path) -> Result<T, SetupError>,
        H: FnOnce(&Path, &T) -> Result<(), SetupError>,
    {
        self.deploy(payload, prepare, health_check, true)
    }

    fn validate_repair_payload(&self, payload: &FixedPayload) -> Result<(), SetupError> {
        let current = self.current()?.ok_or_else(|| {
            SetupError::Runtime("no active protected runtime is installed".to_owned())
        })?;
        let bundled_version = payload.load()?.verified.version().to_owned();
        if current.version() != bundled_version {
            return Err(SetupError::Runtime(
                "repair cannot replace an outdated runtime; use upgrade".to_owned(),
            ));
        }
        Ok(())
    }

    pub fn recover_interrupted_activation(&self) -> Result<Option<InstalledRuntime>, SetupError> {
        self.recover_interrupted_repair()?;
        self.activation_transaction().recover()
    }

    pub fn recover_interrupted_activation_with_service_binding<I, R>(
        &self,
        inspect_service_binding: I,
        restore_previous_service_binding: R,
    ) -> Result<Option<InstalledRuntime>, SetupError>
    where
        I: FnMut(Option<&Path>, Option<&Path>) -> Result<RuntimeServiceBinding, SetupError>,
        R: FnOnce(&Path, Option<&Path>) -> Result<(), SetupError>,
    {
        self.recover_interrupted_repair()?;
        self.activation_transaction()
            .recover_with_service_binding(inspect_service_binding, restore_previous_service_binding)
    }

    /// Whether a migration still holds pins. They record every runtime exactly
    /// as it was captured, including whether a profile lay beside it.
    pub fn migration_is_in_progress(&self) -> Result<bool, SetupError> {
        let pins = self.paths.migration_runtime_pins_root();
        match std::fs::read_dir(&pins) {
            Ok(mut entries) => Ok(entries.next().transpose()?.is_some()),
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => Ok(false),
            Err(error) => Err(error.into()),
        }
    }

    pub fn restore_pinned_current_with_health_check<F>(
        &self,
        health_check: F,
    ) -> Result<InstalledRuntime, SetupError>
    where
        F: FnOnce(&Path) -> Result<(), SetupError>,
    {
        self.recover_interrupted_activation()?;
        let current = self.current()?.ok_or_else(|| {
            SetupError::Runtime("no active protected runtime is installed".to_owned())
        })?;
        if !self.generation_store().verify_pinned(current.version())? {
            return Err(SetupError::Runtime(
                "the active runtime is not protected by a migration pin".to_owned(),
            ));
        }
        health_check(current.service_binary())?;
        Ok(current)
    }

    fn deploy<P, H, T>(
        &self,
        payload: &FixedPayload,
        prepare: P,
        health_check: H,
        replace_invalid: bool,
    ) -> Result<(InstalledRuntime, T), SetupError>
    where
        P: FnOnce(&Path) -> Result<T, SetupError>,
        H: FnOnce(&Path, &T) -> Result<(), SetupError>,
    {
        self.reject_pending_runtime_transaction()?;
        if replace_invalid {
            self.validate_repair_payload(payload)?;
        }
        let payload = payload.load()?;
        let version = payload.verified.version().to_owned();
        let destination =
            self.generation_store()
                .stage(&payload, replace_invalid, |destination, payload| {
                    self.replace_runtime_payload(destination, payload)
                })?;

        let service_binary = destination.join(MachinePaths::SERVICE);
        let activation = self.activation_transaction().activate(
            &version,
            &service_binary,
            prepare,
            health_check,
        )?;
        let prepared = self.activation_transaction().finalize(activation)?;

        Ok((
            InstalledRuntime {
                version,
                service_binary,
            },
            prepared,
        ))
    }

    fn reject_pending_runtime_transaction(&self) -> Result<(), SetupError> {
        let repair_journal = self.paths.runtime_repair_journal();
        for (path, label) in [
            (self.paths.runtime_activation_journal(), "activation"),
            (repair_journal.as_path(), "repair"),
        ] {
            match fs::symlink_metadata(path) {
                Ok(_) => {
                    return Err(SetupError::Runtime(format!(
                        "a pending runtime {label} transaction requires exact service-binding recovery"
                    )));
                }
                Err(error) if error.kind() == std::io::ErrorKind::NotFound => {}
                Err(error) => {
                    return Err(SetupError::CleanupUnknown(format!(
                        "pending runtime {label} transaction could not be inspected at {}: {error}",
                        path.display()
                    )));
                }
            }
        }
        Ok(())
    }

    pub fn current(&self) -> Result<Option<InstalledRuntime>, SetupError> {
        self.activation_transaction().current()
    }

    pub fn inspect_current_stable(&self) -> Result<Option<InstalledRuntime>, SetupError> {
        let repair_journal = self.paths.runtime_repair_journal();
        if self.paths.runtime_activation_journal().exists() || repair_journal.exists() {
            return Err(SetupError::Runtime(
                "a runtime transaction is pending".to_owned(),
            ));
        }
        let current = self.current()?;
        if let Some(current) = &current {
            let directory = current.service_binary().parent().ok_or_else(|| {
                SetupError::Runtime("active runtime has no generation directory".to_owned())
            })?;
            self.generation_store()
                .verify(current.version(), directory)?;
        }
        if self.paths.runtime_activation_journal().exists() || repair_journal.exists() {
            return Err(SetupError::Runtime(
                "a runtime transaction is pending".to_owned(),
            ));
        }
        Ok(current)
    }
}
