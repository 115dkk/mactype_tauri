use mactype_service_contract::{GenerationId, SourceMetadata};

use super::WindowsInstallerBackend;
use super::preflight::validate_mode_matches_profile;
use crate::storage::create_protected_directory;
use crate::{
    BootstrapPlan, BootstrapPreflight, BootstrapProfileMode, FixedPayload, OpenServiceObservation,
    ProfileStore, RuntimeInstaller, SetupError,
};

const BUNDLED_DEFAULT_PROFILE: &[u8] =
    include_bytes!("../../../../../distribution/ini/Default.ini");

fn preserve_stopped_state(observation: OpenServiceObservation) -> bool {
    observation == OpenServiceObservation::OwnedStopped
}

impl WindowsInstallerBackend {
    pub(super) fn apply_transaction(
        &self,
        snapshot: &BootstrapPreflight,
        plan: &BootstrapPlan,
    ) -> Result<Option<String>, SetupError> {
        let installer = RuntimeInstaller::new(self.paths.clone());
        let store = ProfileStore::new(self.paths.clone());
        let previous_runtime = installer.inspect_current_stable()?;
        let previous_profile = store.inspect_active_generation_stable()?;
        validate_mode_matches_profile(&plan.profile, previous_profile.as_ref())?;

        create_protected_directory(self.paths.service_root())?;
        super::super::acl::harden_machine_directory(self.paths.service_root())?;
        if snapshot.open_service == OpenServiceObservation::OwnedRunning {
            self.manager.stop()?;
        }
        if matches!(
            snapshot.open_service,
            OpenServiceObservation::OwnedStopped | OpenServiceObservation::OwnedRunning
        ) {
            store.suspend_active_runtime()?;
        }

        let payload = FixedPayload::beside_setup_executable()?;
        let published_default = std::cell::Cell::new(false);
        let (_, generation) = installer.maintain(
            &self.manager,
            crate::RuntimeVerb::Bootstrap,
            || {
                installer.deploy_with_prepare_and_health_check(
                    &payload,
                    |binary| {
                        let generation = match &plan.profile {
                            BootstrapProfileMode::PublishBundledDefault => {
                                if store.inspect_active_generation_stable()?.is_some() {
                                    return Err(SetupError::Runtime(
                                        "an active profile appeared after fresh-install preflight"
                                            .to_owned(),
                                    ));
                                }
                                let data_root =
                                    self.paths.active_profile().parent().ok_or_else(|| {
                                        SetupError::Runtime(
                                            "protected profile root is unavailable".to_owned(),
                                        )
                                    })?;
                                create_protected_directory(data_root)?;
                                super::super::acl::harden_machine_directory(data_root)?;
                                let generation = store.publish_and_activate(
                                    BUNDLED_DEFAULT_PROFILE,
                                    SourceMetadata {
                                        display_name: "MacType Control Center bundled default"
                                            .to_owned(),
                                    },
                                )?;
                                published_default.set(true);
                                Some(generation)
                            }
                            BootstrapProfileMode::PreserveExisting { generation } => {
                                let generation =
                                    GenerationId::parse(format!("sha256:{generation}"))?;
                                if store.inspect_active_generation_stable()?.as_ref()
                                    != Some(&generation)
                                {
                                    return Err(SetupError::Runtime(
                                        "protected active profile changed after preflight"
                                            .to_owned(),
                                    ));
                                }
                                store.synchronize_active_runtime()?;
                                Some(generation)
                            }
                            BootstrapProfileMode::LeaveUnpublished => {
                                if store.inspect_active_generation_stable()?.is_some() {
                                    return Err(SetupError::Runtime(
                                "a protected profile appeared after fresh-install preflight"
                                    .to_owned(),
                            ));
                                }
                                None
                            }
                        };
                        if generation.is_some() {
                            let data_root =
                                self.paths.active_profile().parent().ok_or_else(|| {
                                    SetupError::Runtime(
                                        "protected profile root is unavailable".to_owned(),
                                    )
                                })?;
                            super::super::acl::harden_machine_directory(data_root)?;
                        }
                        super::super::acl::harden_machine_directory(self.paths.service_root())?;

                        match snapshot.open_service {
                            OpenServiceObservation::Absent => self.manager.install(binary)?,
                            OpenServiceObservation::OwnedStopped
                            | OpenServiceObservation::OwnedRunning => {
                                self.manager.reconfigure(binary)?;
                            }
                            OpenServiceObservation::Foreign | OpenServiceObservation::Unknown => {
                                return Err(SetupError::Runtime(
                                    "bootstrap service identity changed after preflight".to_owned(),
                                ));
                            }
                        }
                        Ok(generation)
                    },
                    |_, generation| {
                        if !plan.start_service {
                            // The preserve policy leaves an observed-stopped service stopped.
                            // PreserveExisting re-materialised the DLL-adjacent profile above,
                            // and a supported stop requires that child-relay lease to be
                            // absent, so clear it again instead of probing Ready.
                            if preserve_stopped_state(snapshot.open_service) {
                                store.suspend_active_runtime()?;
                            }
                            return Ok(());
                        }
                        let generation = generation.as_ref().ok_or_else(|| {
                            SetupError::Runtime(
                                "bootstrap cannot start the service without a published profile"
                                    .to_owned(),
                            )
                        })?;
                        self.manager
                            .start_and_wait_ready_for_profile(generation.as_str())
                    },
                )
            },
            |recovered| {
                self.restore_after_failure(
                    snapshot,
                    recovered,
                    previous_runtime,
                    previous_profile.as_ref(),
                    published_default.get(),
                )
            },
        )?;
        Ok(generation.map(|generation| generation.as_str().to_owned()))
    }

    fn restore_after_failure(
        &self,
        snapshot: &BootstrapPreflight,
        recovered: Option<crate::InstalledRuntime>,
        previous_runtime: Option<crate::InstalledRuntime>,
        previous_profile: Option<&GenerationId>,
        published_default: bool,
    ) -> Result<(), SetupError> {
        let mut failures = Vec::new();
        if recovered.as_ref() != previous_runtime.as_ref() {
            return Err(SetupError::CleanupUnknown(
                "bootstrap failure did not recover the exact previous runtime; refusing to infer profile or service state"
                    .to_owned(),
            ));
        }
        let store = ProfileStore::new(self.paths.clone());
        if published_default && let Err(error) = store.rollback() {
            failures.push(format!("restore profile: {error}"));
        }
        match snapshot.open_service {
            OpenServiceObservation::Absent | OpenServiceObservation::OwnedStopped => {
                if let Err(error) = store.suspend_active_runtime() {
                    failures.push(format!("suspend restored runtime profile: {error}"));
                }
            }
            OpenServiceObservation::OwnedRunning => match previous_profile {
                Some(generation) => {
                    if let Err(error) = store.synchronize_active_runtime() {
                        failures.push(format!("restore runtime profile: {error}"));
                    } else if let Err(error) = self
                        .manager
                        .start_and_wait_ready_for_profile(generation.as_str())
                    {
                        failures.push(format!("restart prior service: {error}"));
                    }
                }
                None => {
                    failures.push("running service snapshot had no protected profile".to_owned())
                }
            },
            OpenServiceObservation::Foreign | OpenServiceObservation::Unknown => {
                failures.push("service identity changed during rollback".to_owned());
            }
        }
        if failures.is_empty() {
            Ok(())
        } else {
            Err(SetupError::CleanupUnknown(failures.join("; ")))
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn preserve_bootstrap_clears_the_relay_lease_only_for_an_owned_stopped_service() {
        assert!(preserve_stopped_state(OpenServiceObservation::OwnedStopped));
        assert!(!preserve_stopped_state(OpenServiceObservation::Absent));
        assert!(!preserve_stopped_state(
            OpenServiceObservation::OwnedRunning
        ));
    }
}
