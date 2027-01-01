use std::collections::BTreeMap;
use std::ffi::OsString;
use std::path::{Path, PathBuf};

use crate::{
    IMMUTABLE_RUNTIME_FILES, MAX_PROFILE_BYTES, MAX_RUNTIME_FILE_BYTES, MachinePaths,
    MigrationPinnedRuntime, sha256_digest,
};

#[derive(Clone, Copy)]
pub enum GenerationCheck<'a> {
    Startup,
    Payload(&'a BTreeMap<String, Vec<u8>>),
    Retained(&'a BTreeMap<String, String>),
    Pinned(&'a MigrationPinnedRuntime),
    RepairReceipt,
    Backup(&'a BTreeMap<String, String>),
    RepairRemoval,
    Removal,
}

#[derive(Debug)]
pub enum GenerationError<E> {
    Access(E),
    Metadata(std::io::Error),
    NonUnicode,
    Unexpected,
    TooFew,
    Missing,
    ProfileAbsent,
    InvalidFile,
    Mismatch,
    ProfileMismatch,
}

#[derive(Debug, Default)]
pub struct GenerationContents {
    pub files: BTreeMap<String, Vec<u8>>,
    pub hashes: BTreeMap<String, String>,
    pub paths: Vec<PathBuf>,
}

impl GenerationCheck<'_> {
    pub fn limit(self) -> usize {
        IMMUTABLE_RUNTIME_FILES.len()
            + usize::from(!matches!(self, Self::Pinned(pin) if pin.generated_profile().is_none()))
    }

    fn names<E>(
        self,
        entries: impl IntoIterator<Item = Result<OsString, E>>,
    ) -> Result<Vec<String>, GenerationError<E>> {
        use GenerationError::*;
        let mut names = Vec::new();
        for entry in entries.into_iter().take(self.limit() + 1) {
            let name = entry
                .map_err(Access)?
                .into_string()
                .map_err(|_| NonUnicode)?;
            if names.len() == self.limit()
                || names.contains(&name)
                || (name != MachinePaths::GENERATED_PROFILE
                    && !IMMUTABLE_RUNTIME_FILES.contains(&name.as_str()))
                || matches!(self, Self::Backup(expected) if !expected.contains_key(&name))
            {
                return Err(Unexpected);
            }
            names.push(name);
        }
        if matches!(self, Self::Payload(_) | Self::Retained(_))
            && names.len() < IMMUTABLE_RUNTIME_FILES.len()
        {
            return Err(TooFew);
        }
        if matches!(
            self,
            Self::RepairReceipt | Self::Backup(_) | Self::RepairRemoval
        ) {
            return Ok(names);
        }
        if !IMMUTABLE_RUNTIME_FILES
            .iter()
            .all(|required| names.iter().any(|name| name == required))
        {
            return Err(Missing);
        }
        if matches!(self, Self::Pinned(_)) && names.len() != self.limit() {
            return Err(Missing);
        }
        if matches!(self, Self::Startup) {
            if names.len() != self.limit() {
                return Err(ProfileAbsent);
            }
            names = IMMUTABLE_RUNTIME_FILES
                .into_iter()
                .chain([MachinePaths::GENERATED_PROFILE])
                .map(str::to_owned)
                .collect();
        }
        Ok(names)
    }
}

pub fn verify_generation<E>(
    root: &Path,
    check: GenerationCheck<'_>,
    entries: impl IntoIterator<Item = Result<OsString, E>>,
    reject_reparse: impl Fn(&Path) -> Result<(), E>,
    read: impl Fn(&Path, u64) -> Result<Vec<u8>, E>,
) -> Result<GenerationContents, GenerationError<E>> {
    use GenerationCheck::*;
    use GenerationError::*;
    reject_reparse(root).map_err(Access)?;
    let mut result = GenerationContents::default();
    for name in check.names(entries)? {
        let path = root.join(&name);
        reject_reparse(&path).map_err(Access)?;
        let profile = name == MachinePaths::GENERATED_PROFILE;
        let limit = if profile {
            MAX_PROFILE_BYTES
        } else {
            MAX_RUNTIME_FILE_BYTES
        } as u64;
        if matches!(check, Removal | RepairRemoval)
            || (profile && matches!(check, Retained(_) | Payload(_)))
        {
            let metadata = path.metadata().map_err(Metadata)?;
            if !metadata.is_file()
                || (!matches!(check, Removal) && metadata.len() > limit)
                || (!matches!(check, Removal | RepairRemoval) && metadata.len() == 0)
            {
                return Err(InvalidFile);
            }
        } else {
            let bytes = read(&path, limit).map_err(Access)?;
            match check {
                Startup => {
                    if !profile {
                        result.files.insert(name, bytes);
                    }
                }
                RepairReceipt => {
                    result.hashes.insert(name, sha256_digest(&bytes));
                }
                Payload(expected) => {
                    if expected.get(&name) != Some(&bytes) {
                        return Err(Mismatch);
                    }
                }
                Pinned(pin) if profile => {
                    if pin.generated_profile() != Some(sha256_digest(&bytes).as_str()) {
                        return Err(ProfileMismatch);
                    }
                }
                Retained(_) | Backup(_) | Pinned(_) => {
                    let hashes = match check {
                        Retained(hashes) | Backup(hashes) => hashes,
                        Pinned(pin) => pin.files(),
                        _ => unreachable!(),
                    };
                    if hashes.get(&name) != Some(&sha256_digest(&bytes)) {
                        return Err(Mismatch);
                    }
                }
                Removal | RepairRemoval => unreachable!(),
            }
        }
        result.paths.push(path);
    }
    Ok(result)
}
