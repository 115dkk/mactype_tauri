mod pins;
mod receipt;

use std::collections::BTreeSet;
use std::fs;
use std::path::Path;

use mactype_service_contract::{
    GenerationCheck, MAX_PINNED_RUNTIMES, valid_runtime_version_component,
};

use super::deferred_delete::{remove_directory_or_defer, remove_file_or_defer};
use super::generation_store::{RuntimeGenerationStore, check_generation};
use super::journal::{MAX_POINTER_BYTES, RuntimePointer, validate_runtime_pointer};
use crate::storage::{
    SetupError, atomic_write, read_bounded_directory, read_bounded_regular_file,
    reject_reparse_ancestors,
};

impl RuntimeGenerationStore<'_> {
    pub(super) fn verify_pinned(&self, version: &str) -> Result<bool, SetupError> {
        Ok(self.load_verified_migration_pins()?.contains_key(version))
    }

    pub(super) fn retain(
        &self,
        old_pointer: Option<&RuntimePointer>,
        current_version: &str,
    ) -> Result<(), SetupError> {
        let previous = if let Some(previous) = old_pointer
            .filter(|pointer| pointer.version() != current_version)
            .cloned()
        {
            atomic_write(
                &self.paths.previous_runtime_pointer_path(),
                &previous.to_bytes().map_err(|_| {
                    SetupError::Runtime("previous runtime pointer is invalid".to_owned())
                })?,
            )?;
            Some(previous)
        } else if self.paths.previous_runtime_pointer_path().exists() {
            let bytes = read_bounded_regular_file(
                &self.paths.previous_runtime_pointer_path(),
                MAX_POINTER_BYTES,
                "previous runtime pointer",
            )?;
            Some(validate_runtime_pointer(&bytes)?)
        } else {
            None
        };
        let mut retained = BTreeSet::from([current_version.to_owned()]);
        if let Some(previous) = previous {
            retained.insert(previous.version().to_owned());
        }
        retained.extend(self.load_verified_migration_pins()?.into_keys());
        self.cleanup_stale_generations(&retained)
    }

    fn cleanup_stale_generations(&self, retained: &BTreeSet<String>) -> Result<(), SetupError> {
        if !self.paths.runtime_versions().is_dir() {
            return Ok(());
        }
        reject_reparse_ancestors(self.paths.runtime_versions())?;
        for entry in read_bounded_directory(
            self.paths.runtime_versions(),
            MAX_PINNED_RUNTIMES + 2,
            "runtime retention generation count",
        )? {
            let version = match entry.file_name().into_string() {
                Ok(version) => version,
                Err(_) => continue,
            };
            if retained.contains(&version) || !valid_runtime_version_component(&version) {
                continue;
            }
            let path = entry.path();
            if let Err(error) = self.remove_manifest_verified_generation(&version, &path) {
                eprintln!("preserved stale runtime generation {version}: {error}");
            }
        }
        Ok(())
    }

    pub(super) fn remove_manifest_verified_generation(
        &self,
        version: &str,
        directory: &Path,
    ) -> Result<(), SetupError> {
        self.remove_manifest_verified_generation_with_policy(version, directory, false)
    }

    pub(super) fn remove_manifest_verified_generation_for_uninstall(
        &self,
        version: &str,
        directory: &Path,
    ) -> Result<(), SetupError> {
        self.remove_manifest_verified_generation_with_policy(version, directory, true)
    }

    fn remove_manifest_verified_generation_with_policy(
        &self,
        version: &str,
        directory: &Path,
        defer_locked_files: bool,
    ) -> Result<(), SetupError> {
        self.verify(version, directory)?;
        let paths = check_generation(directory, GenerationCheck::Removal)?.paths;
        for path in paths {
            if defer_locked_files {
                remove_file_or_defer(&path, "remove verified runtime file")?;
            } else {
                fs::remove_file(&path).map_err(|error| {
                    SetupError::Io(error).at_machine_path("remove stale runtime file", &path)
                })?;
            }
        }
        if defer_locked_files {
            remove_directory_or_defer(directory, "remove verified runtime generation")?;
        } else {
            fs::remove_dir(directory).map_err(|error| {
                SetupError::Io(error).at_machine_path("remove stale runtime generation", directory)
            })?;
        }
        let receipt = self.runtime_receipt_path(version);
        if defer_locked_files {
            remove_file_or_defer(&receipt, "remove verified runtime receipt")?;
        } else {
            fs::remove_file(&receipt).map_err(|error| {
                SetupError::Io(error).at_machine_path("remove stale runtime receipt", &receipt)
            })?;
        }
        Ok(())
    }
}
