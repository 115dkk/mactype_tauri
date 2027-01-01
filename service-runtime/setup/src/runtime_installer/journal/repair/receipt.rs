use std::fs;
use std::path::Path;

use mactype_service_contract::{GenerationCheck, IMMUTABLE_RUNTIME_FILES, canonical_sha256};

use super::RuntimeDirectoryReceipt;
use crate::profile_bridge::GENERATED_PROFILE_NAME;
use crate::runtime_installer::generation_store::check_generation;
use crate::storage::SetupError;

pub(super) fn valid_runtime_directory_receipt(receipt: &RuntimeDirectoryReceipt) -> bool {
    !receipt.files.is_empty()
        && receipt.files.len() <= IMMUTABLE_RUNTIME_FILES.len() + 1
        && receipt.files.iter().all(|(name, hash)| {
            (IMMUTABLE_RUNTIME_FILES.contains(&name.as_str()) || name == GENERATED_PROFILE_NAME)
                && canonical_sha256(hash)
        })
}

pub(super) fn read_runtime_directory_receipt(
    directory: &Path,
) -> Result<RuntimeDirectoryReceipt, SetupError> {
    let files = check_generation(directory, GenerationCheck::RepairReceipt)?.hashes;
    let receipt = RuntimeDirectoryReceipt { files };
    if !valid_runtime_directory_receipt(&receipt) {
        return Err(SetupError::CleanupUnknown(
            "runtime directory does not have a valid bounded receipt".to_owned(),
        ));
    }
    Ok(receipt)
}

pub(super) fn verify_runtime_directory_receipt(
    directory: &Path,
    expected: &RuntimeDirectoryReceipt,
) -> Result<(), SetupError> {
    let actual = read_runtime_directory_receipt(directory).map_err(|error| {
        SetupError::CleanupUnknown(format!(
            "runtime directory receipt could not be verified: {error}"
        ))
    })?;
    if &actual != expected {
        return Err(SetupError::CleanupUnknown(
            "runtime directory no longer matches its transaction receipt".to_owned(),
        ));
    }
    Ok(())
}

pub(super) fn runtime_directory_matches(
    directory: &Path,
    expected: &RuntimeDirectoryReceipt,
) -> Result<bool, SetupError> {
    Ok(read_runtime_directory_receipt(directory)? == *expected)
}

pub(super) fn remove_receipted_runtime_directory(
    directory: &Path,
    expected: &RuntimeDirectoryReceipt,
) -> Result<(), SetupError> {
    verify_runtime_directory_receipt(directory, expected)?;
    remove_repair_directory(directory)
}

pub(super) fn remove_verified_backup_directory(
    directory: &Path,
    expected: &RuntimeDirectoryReceipt,
) -> Result<(), SetupError> {
    let paths = check_generation(directory, GenerationCheck::Backup(&expected.files))?.paths;
    for path in paths {
        remove_or_defer_after_reboot(&path, false)?;
    }
    remove_or_defer_after_reboot(directory, true)
}

fn remove_or_defer_after_reboot(path: &Path, directory: bool) -> Result<(), SetupError> {
    let removed = if directory {
        fs::remove_dir(path)
    } else {
        fs::remove_file(path)
    };
    match removed {
        Ok(()) => Ok(()),
        Err(removal_error) => defer_delete_after_reboot(path).map_err(|defer_error| {
            SetupError::CleanupUnknown(format!(
                "verified runtime repair cleanup failed ({removal_error}) and could not be deferred until reboot ({defer_error})"
            ))
        }),
    }
}

#[cfg(windows)]
fn defer_delete_after_reboot(path: &Path) -> Result<(), std::io::Error> {
    mactype_service_platform::delay_delete_until_reboot(path)
}

#[cfg(not(windows))]
fn defer_delete_after_reboot(_path: &Path) -> Result<(), std::io::Error> {
    Err(std::io::Error::new(
        std::io::ErrorKind::Unsupported,
        "deferred deletion is available only on Windows",
    ))
}

pub(super) fn remove_repair_directory(directory: &Path) -> Result<(), SetupError> {
    let files = check_generation(directory, GenerationCheck::RepairRemoval)?.paths;
    for path in files {
        fs::remove_file(path)?;
    }
    fs::remove_dir(directory)?;
    Ok(())
}
