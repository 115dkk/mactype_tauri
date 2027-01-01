use std::collections::BTreeMap;
use std::fs;

use mactype_service_contract::{
    GenerationCheck, MAX_MIGRATION_RUNTIME_PIN_BYTES, MAX_PINNED_RUNTIMES, MigrationPinnedRuntime,
    MigrationRuntimePin,
};

use super::super::generation_store::{RuntimeGenerationStore, check_generation};
use crate::storage::{
    SetupError, read_bounded_directory, read_bounded_regular_file, reject_reparse_ancestors,
};

impl RuntimeGenerationStore<'_> {
    pub(in crate::runtime_installer) fn load_verified_migration_pins(
        &self,
    ) -> Result<BTreeMap<String, MigrationPinnedRuntime>, SetupError> {
        let root = self.paths.migration_runtime_pins_root();
        if !root.exists() {
            return Ok(BTreeMap::new());
        }
        reject_reparse_ancestors(&root)?;
        if !fs::metadata(&root)?.is_dir() {
            return Err(SetupError::Runtime(
                "migration runtime pin root is not a directory".to_owned(),
            ));
        }
        let entries =
            read_bounded_directory(&root, MAX_PINNED_RUNTIMES, "migration runtime pin count")?;
        let mut pinned = BTreeMap::new();
        for entry in entries {
            let name = entry
                .file_name()
                .into_string()
                .map_err(|_| SetupError::Runtime("migration pin name is not Unicode".to_owned()))?;
            let nonce = name.strip_suffix(".json").ok_or_else(|| {
                SetupError::Runtime("migration pin filename is not canonical".to_owned())
            })?;
            if nonce.len() != 32
                || !nonce
                    .bytes()
                    .all(|byte| byte.is_ascii_digit() || (b'a'..=b'f').contains(&byte))
            {
                return Err(SetupError::Runtime(
                    "migration pin filename is not canonical".to_owned(),
                ));
            }
            let bytes = read_bounded_regular_file(
                &entry.path(),
                MAX_MIGRATION_RUNTIME_PIN_BYTES,
                "migration runtime pin",
            )?;
            let pin: MigrationRuntimePin = serde_json::from_slice(&bytes)
                .map_err(|_| SetupError::Runtime("migration runtime pin is invalid".to_owned()))?;
            pin.validate().map_err(|error| {
                SetupError::Runtime(format!("migration runtime pin is invalid: {error}"))
            })?;
            if pin.nonce() != nonce {
                return Err(SetupError::Runtime(
                    "migration runtime pin nonce does not match its filename".to_owned(),
                ));
            }
            for runtime in pin.runtimes() {
                self.verify_pinned_runtime(runtime)?;
                match pinned.get(runtime.version()) {
                    Some(existing) if existing != runtime => {
                        return Err(SetupError::Runtime(
                            "migration pins disagree about a runtime generation".to_owned(),
                        ));
                    }
                    Some(_) => {}
                    None => {
                        pinned.insert(runtime.version().to_owned(), runtime.clone());
                        if pinned.len() > MAX_PINNED_RUNTIMES {
                            return Err(SetupError::Runtime(
                                "migration pinned runtime count exceeds the fixed limit".to_owned(),
                            ));
                        }
                    }
                }
            }
        }
        Ok(pinned)
    }

    fn verify_pinned_runtime(&self, runtime: &MigrationPinnedRuntime) -> Result<(), SetupError> {
        runtime.validate().map_err(|error| {
            SetupError::Runtime(format!("migration runtime pin is invalid: {error}"))
        })?;
        let root = self.paths.runtime_versions().join(runtime.version());
        reject_reparse_ancestors(&root)?;
        if !fs::metadata(&root)?.is_dir() {
            return Err(SetupError::Runtime(
                "pinned runtime generation is unavailable".to_owned(),
            ));
        }
        check_generation(&root, GenerationCheck::Pinned(runtime))?;
        Ok(())
    }
}
