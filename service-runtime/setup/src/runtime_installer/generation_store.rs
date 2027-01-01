//! The bookkeeping over the generation directories, their receipts and the
//! migration pins: staging and verifying a payload, keeping the generations
//! retention must preserve, and removing only an installation every part of
//! which carries this installer's receipt. The methods live next to the code
//! they own (deployment, retention, uninstall); this type is the one owner
//! they hang off, so no generation is written or removed except through it.

use crate::storage::{
    SetupError, read_bounded_directory, read_bounded_regular_file, reject_reparse_ancestors,
};
use mactype_service_contract::{
    GenerationCheck, GenerationContents, GenerationError, MachinePaths, verify_generation,
};
use std::path::Path;

pub(super) fn check_generation(
    directory: &Path,
    check: GenerationCheck<'_>,
) -> Result<GenerationContents, SetupError> {
    use GenerationCheck::*;
    use GenerationError::*;
    let (count, file) = match check {
        Payload(_) => ("installed runtime entry count", "installed runtime file"),
        Retained(_) => ("runtime generation entry count", "runtime generation file"),
        Pinned(_) => ("pinned runtime entry count", "pinned runtime file"),
        RepairReceipt => (
            "runtime repair receipt entry count",
            "runtime receipt entry",
        ),
        Backup(_) => (
            "verified runtime repair backup entry count",
            "verified runtime repair backup entry",
        ),
        Removal => ("runtime removal entry count", ""),
        RepairRemoval => ("runtime repair removal entry count", ""),
        Startup => unreachable!(),
    };
    let entries = read_bounded_directory(directory, check.limit(), count)?;
    verify_generation(
        directory,
        check,
        entries.into_iter().map(|entry| Ok(entry.file_name())),
        reject_reparse_ancestors,
        |path, limit| {
            let description =
                if matches!(check, Pinned(_)) && path.ends_with(MachinePaths::GENERATED_PROFILE) {
                    "pinned generated profile"
                } else {
                    file
                };
            read_bounded_regular_file(path, limit, description)
        },
    )
    .map_err(|error| {
        let message = match (check, error) {
            (_, Access(error)) => return error,
            (_, Metadata(error)) => return SetupError::Io(error),
            (Backup(_), NonUnicode) => {
                return SetupError::CleanupUnknown(
                    "verified runtime repair backup filename is not Unicode".to_owned(),
                );
            }
            (Backup(_), Unexpected) => {
                return SetupError::CleanupUnknown(
                    "verified runtime repair backup contains an unexpected entry".to_owned(),
                );
            }
            (Backup(_), Mismatch) => {
                return SetupError::CleanupUnknown(
                    "verified runtime repair backup entry no longer matches its receipt".to_owned(),
                );
            }
            (RepairReceipt, Unexpected) => {
                return SetupError::CleanupUnknown(
                    "runtime receipt found an unexpected entry".to_owned(),
                );
            }
            (RepairReceipt, NonUnicode) => "runtime receipt filename is not Unicode",
            (Removal, NonUnicode) => "runtime removal filename is not Unicode",
            (_, NonUnicode) => "runtime filename is not Unicode",
            (Payload(_), InvalidFile) => "generated runtime profile is not a bounded regular file",
            (Payload(_), Unexpected) => "runtime contains an unsigned file",
            (Payload(_), TooFew) => "installed runtime contains an unexpected file set",
            (Payload(_), Mismatch) => "installed runtime hash verification failed",
            (Payload(_), Missing) => "installed runtime is missing a manifest file",
            (Retained(_), InvalidFile) => "generated profile is not a bounded regular file",
            (Retained(_), Unexpected) => "runtime generation contains an unsigned file",
            (Retained(_), Mismatch) => "runtime generation file differs from its receipt",
            (Retained(_), Missing) => "runtime generation is missing a receipt file",
            (Pinned(_), Mismatch) => "pinned runtime file differs from its migration hash",
            (Pinned(_), ProfileMismatch) => {
                "pinned generated profile differs from its migration hash"
            }
            (Pinned(_), _) => "pinned runtime contains an unexpected file set",
            (Removal, Unexpected) => "runtime removal found an unsigned file after verification",
            (Removal, InvalidFile) => "runtime removal found a non-regular file after verification",
            (Removal, Missing) => "runtime removal file set changed after verification",
            (RepairRemoval, Unexpected) => "runtime repair found an unexpected entry",
            (RepairRemoval, InvalidFile) => "runtime repair found a non-regular or oversized entry",
            _ => "runtime generation contains an unexpected file set",
        };
        SetupError::Runtime(message.to_owned())
    })
}

pub(super) struct RuntimeGenerationStore<'a> {
    pub(super) paths: &'a MachinePaths,
}

impl<'a> RuntimeGenerationStore<'a> {
    pub(super) const fn new(paths: &'a MachinePaths) -> Self {
        Self { paths }
    }
}
