use crate::{BootstrapOutcome, UninstallOutcome};

impl BootstrapOutcome {
    pub(crate) fn to_json(&self, verb: &str) -> String {
        match self {
            Self::Applied {
                active_profile_digest,
                preserved_existing_profile,
                service_started,
            } => {
                let digest = active_profile_digest
                    .as_ref()
                    .map_or_else(|| "null".to_owned(), |digest| format!("\"{digest}\""));
                format!(
                    "{{\"ok\":true,\"verb\":\"{verb}\",\"outcome\":\"applied\",\"activeProfileDigest\":{digest},\"preservedExistingProfile\":{preserved_existing_profile},\"serviceStarted\":{service_started}}}"
                )
            }
            Self::SkippedBlocked { reason } => format!(
                "{{\"ok\":true,\"verb\":\"{verb}\",\"outcome\":\"skipped-blocked\",\"reason\":\"{}\"}}",
                reason.code()
            ),
        }
    }
}

impl UninstallOutcome {
    pub(crate) fn to_json(&self) -> String {
        match self {
            Self::Removed => {
                "{\"ok\":true,\"verb\":\"uninstall-owned\",\"outcome\":\"removed\"}".to_owned()
            }
            Self::AlreadyAbsent => {
                "{\"ok\":true,\"verb\":\"uninstall-owned\",\"outcome\":\"already-absent\"}"
                    .to_owned()
            }
            Self::SkippedBlocked { reason } => format!(
                "{{\"ok\":true,\"verb\":\"uninstall-owned\",\"outcome\":\"skipped-blocked\",\"reason\":\"{}\"}}",
                reason.code()
            ),
        }
    }
}

impl crate::BootstrapBlocker {
    fn code(&self) -> &'static str {
        match self {
            Self::LegacyService => "legacy-service",
            Self::LegacyTrayMode => "legacy-tray-mode",
            Self::AppInit => "appinit",
            Self::ForeignOpenService => "foreign-open-service",
            Self::UnknownMachineState => "unknown-machine-state",
            Self::InconsistentOwnedState => "inconsistent-owned-state",
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::BootstrapBlocker::*;
    use serde_json::{Value, from_str};

    #[test]
    fn installer_results_use_the_shared_outcomes_and_blockers() {
        let contract: Value = from_str(include_str!(
            "../../../../../shared/installer-contract.json"
        ))
        .unwrap();
        let bootstrap = |outcome: BootstrapOutcome| {
            from_str::<Value>(&outcome.to_json("bootstrap-install")).unwrap()
        };
        let uninstall = |outcome: UninstallOutcome| from_str::<Value>(&outcome.to_json()).unwrap();
        let applied = bootstrap(BootstrapOutcome::Applied {
            active_profile_digest: None,
            preserved_existing_profile: false,
            service_started: false,
        });
        let success = contract["successKey"].as_str().unwrap();
        assert_eq!(applied[success], true);
        assert_eq!(applied["outcome"], contract["outcomes"][0]);
        assert_eq!(
            uninstall(UninstallOutcome::Removed)["outcome"],
            contract["outcomes"][2]
        );
        assert_eq!(
            uninstall(UninstallOutcome::AlreadyAbsent)["outcome"],
            contract["outcomes"][3]
        );
        for reason in [
            LegacyService,
            LegacyTrayMode,
            AppInit,
            ForeignOpenService,
            UnknownMachineState,
            InconsistentOwnedState,
        ] {
            let token = &contract["reasons"][format!("{reason:?}")];
            for output in [
                bootstrap(BootstrapOutcome::SkippedBlocked {
                    reason: reason.clone(),
                }),
                uninstall(UninstallOutcome::SkippedBlocked { reason }),
            ] {
                assert_eq!(output[success], true);
                assert_eq!(output["outcome"], contract["outcomes"][1]);
                assert_eq!(&output["reason"], token);
            }
        }
    }
}
