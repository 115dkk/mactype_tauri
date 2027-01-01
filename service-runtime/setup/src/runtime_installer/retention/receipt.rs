use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};

use mactype_service_contract::{
    GenerationCheck, canonical_sha256, exact_runtime_file_set, sha256_digest,
    valid_runtime_version_component,
};
use serde::{Deserialize, Serialize};

use super::super::deployment::LoadedPayload;
use super::super::generation_store::{RuntimeGenerationStore, check_generation};
use crate::storage::{
    SetupError, atomic_write, create_protected_directory, read_bounded_regular_file,
    reject_reparse_ancestors,
};

const RUNTIME_RECEIPT_SCHEMA: u32 = 1;
const MAX_RUNTIME_RECEIPT_BYTES: u64 = 16 * 1024;

#[derive(Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct RuntimeReceipt {
    schema: u32,
    version: String,
    files: BTreeMap<String, String>,
}

impl RuntimeReceipt {
    fn is_valid_for(&self, version: &str) -> bool {
        self.schema == RUNTIME_RECEIPT_SCHEMA
            && self.version == version
            && valid_runtime_version_component(&self.version)
            && exact_runtime_file_set(&self.files)
            && self.files.values().all(|digest| canonical_sha256(digest))
    }
}

impl RuntimeGenerationStore<'_> {
    pub(in crate::runtime_installer) fn verify(
        &self,
        version: &str,
        directory: &Path,
    ) -> Result<(), SetupError> {
        reject_reparse_ancestors(directory)?;
        if !fs::metadata(directory)?.is_dir() {
            return Err(SetupError::Runtime(
                "runtime generation is not a regular directory".to_owned(),
            ));
        }
        let receipt_bytes = read_bounded_regular_file(
            &self.runtime_receipt_path(version),
            MAX_RUNTIME_RECEIPT_BYTES,
            "runtime generation receipt",
        )?;
        let receipt: RuntimeReceipt = serde_json::from_slice(&receipt_bytes)
            .map_err(|_| SetupError::Runtime("runtime generation receipt is invalid".to_owned()))?;
        if !receipt.is_valid_for(version) {
            return Err(SetupError::Runtime(
                "runtime generation receipt violates the fixed manifest contract".to_owned(),
            ));
        }
        check_generation(directory, GenerationCheck::Retained(&receipt.files))?;
        Ok(())
    }

    pub(in crate::runtime_installer) fn write_runtime_receipt(
        &self,
        payload: &LoadedPayload,
    ) -> Result<(), SetupError> {
        create_protected_directory(&self.paths.runtime_receipts_root())?;
        let files = payload
            .files
            .iter()
            .map(|(name, bytes)| (name.clone(), sha256_digest(bytes)))
            .collect();
        atomic_write(
            &self.runtime_receipt_path(payload.verified.version()),
            &serde_json::to_vec(&RuntimeReceipt {
                schema: RUNTIME_RECEIPT_SCHEMA,
                version: payload.verified.version().to_owned(),
                files,
            })?,
        )
    }

    pub(in crate::runtime_installer) fn runtime_receipt_path(&self, version: &str) -> PathBuf {
        self.paths
            .runtime_receipts_root()
            .join(format!("{version}.json"))
    }
}
