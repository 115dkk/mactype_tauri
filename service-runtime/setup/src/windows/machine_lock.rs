mod security;

use std::path::{Path, PathBuf};
use std::thread;
use std::time::{Duration, Instant};

use mactype_service_contract::MachinePaths;
use mactype_service_platform::ExclusiveFileLock;
use windows_sys::Win32::Foundation::{ERROR_ACCESS_DENIED, ERROR_SHARING_VIOLATION};

use crate::SetupError;

const SETUP_LOCK_FILE_NAME: &str = ".mactype-setup.lock";
const SETUP_LOCK_TIMEOUT: Duration = Duration::from_secs(30);
const SETUP_LOCK_POLL_INTERVAL: Duration = Duration::from_millis(25);

/// The held machine setup lock. Dropping it closes the exclusive file handle.
#[derive(Debug)]
pub(super) struct MachineSetupLock {
    _file: ExclusiveFileLock,
}

impl MachineSetupLock {
    pub(super) fn acquire(paths: &MachinePaths) -> Result<Self, SetupError> {
        // The application root is in Program Files and is hardened by the
        // installer. Unlike the public named-object namespace, ordinary users
        // cannot create this child before an elevated setup process does.
        let path = setup_lock_path(paths)?;
        crate::storage::reject_reparse_ancestors(&path)?;
        Self::acquire_path_with_timeout(&path, SETUP_LOCK_TIMEOUT)
            .map_err(|error| error.at_machine_path("acquire protected setup lock", &path))
    }

    #[cfg(test)]
    pub(super) fn acquire_path_for_test(
        path: &Path,
        timeout: Duration,
    ) -> Result<Self, SetupError> {
        Self::acquire_path_with_timeout(path, timeout)
    }

    fn acquire_path_with_timeout(path: &Path, timeout: Duration) -> Result<Self, SetupError> {
        let descriptor = security::machine_setup_lock_descriptor()?;
        let deadline = Instant::now() + timeout;
        loop {
            let file = match ExclusiveFileLock::open_or_create(path, &descriptor) {
                Ok(file) => file,
                Err(error)
                    if error.raw_os_error() == Some(ERROR_SHARING_VIOLATION as i32)
                        && Instant::now() < deadline =>
                {
                    thread::sleep(
                        deadline
                            .saturating_duration_since(Instant::now())
                            .min(SETUP_LOCK_POLL_INTERVAL),
                    );
                    continue;
                }
                Err(error)
                    if error.raw_os_error() == Some(ERROR_SHARING_VIOLATION as i32) =>
                {
                    return Err(SetupError::Runtime(
                        "another machine setup operation did not finish before the bounded wait expired"
                            .to_owned(),
                    ));
                }
                Err(error) if error.raw_os_error() == Some(ERROR_ACCESS_DENIED as i32) => {
                    return Err(foreign_lock_error(
                        "the protected lock file cannot be opened for security verification",
                    ));
                }
                Err(error) => return Err(SetupError::Io(error)),
            };
            // A verification failure drops the file, which closes the
            // exclusive handle before the error is returned.
            security::verify_machine_setup_lock(file.handle())?;
            crate::storage::reject_reparse_ancestors(path)?;
            return Ok(Self { _file: file });
        }
    }
}

fn setup_lock_path(paths: &MachinePaths) -> Result<PathBuf, SetupError> {
    let application_root = paths.service_root().parent().ok_or_else(|| {
        SetupError::Runtime("protected application root is unavailable".to_owned())
    })?;
    Ok(application_root.join(SETUP_LOCK_FILE_NAME))
}

fn foreign_lock_error(detail: &str) -> SetupError {
    SetupError::Runtime(format!("foreign machine setup lock rejected: {detail}"))
}

#[cfg(test)]
mod tests {
    use super::*;
    use mactype_service_platform::{ExclusiveFileLock, SecurityDescriptor};

    #[test]
    fn the_setup_lock_lives_in_the_protected_application_root() {
        let paths = MachinePaths::from_trusted_os_roots(
            Path::new(r"C:\Program Files"),
            Path::new(r"C:\ProgramData"),
        )
        .unwrap();

        assert_eq!(
            setup_lock_path(&paths).unwrap(),
            Path::new(r"C:\Program Files\MacType Control Center\.mactype-setup.lock")
        );
    }

    #[test]
    fn a_permissive_file_outside_the_protected_root_is_rejected_as_foreign() {
        let directory = tempfile::tempdir().unwrap();
        let path = directory.path().join("foreign.lock");
        let descriptor = SecurityDescriptor::from_sddl("D:P(A;;GA;;;AU)").unwrap();
        let foreign = ExclusiveFileLock::open_or_create(&path, &descriptor)
            .expect("failed to create the foreign test lock");
        drop(foreign);

        let error =
            MachineSetupLock::acquire_path_for_test(&path, Duration::from_millis(25)).unwrap_err();
        assert!(
            error.to_string().contains("foreign machine setup lock"),
            "unexpected lock error: {error}"
        );
    }
}
