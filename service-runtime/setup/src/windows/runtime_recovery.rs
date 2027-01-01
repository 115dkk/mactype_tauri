use std::path::Path;

use super::scm::ServiceManager;
use crate::{OpenServiceObservation, RuntimeService, RuntimeServiceBinding, SetupError};

impl RuntimeService for ServiceManager {
    fn inspect(
        &self,
        candidate: Option<&Path>,
        previous: Option<&Path>,
    ) -> Result<RuntimeServiceBinding, SetupError> {
        match self.observe_fixed_service() {
            OpenServiceObservation::Absent => Ok(RuntimeServiceBinding::Absent),
            OpenServiceObservation::OwnedStopped | OpenServiceObservation::OwnedRunning => {
                if let Some(candidate) = candidate
                    && self.owned_service_points_to(candidate)?
                {
                    return Ok(RuntimeServiceBinding::Candidate);
                }
                if let Some(previous) = previous
                    && self.owned_service_points_to(previous)?
                {
                    return Ok(RuntimeServiceBinding::Previous);
                }
                Err(SetupError::CleanupUnknown(
                    "owned service image matches neither side of the runtime activation receipt"
                        .to_owned(),
                ))
            }
            OpenServiceObservation::Foreign => Err(SetupError::CleanupUnknown(
                "fixed service name became foreign during runtime activation recovery".to_owned(),
            )),
            OpenServiceObservation::Unknown => Err(SetupError::CleanupUnknown(
                "fixed service state is unknown during runtime activation recovery".to_owned(),
            )),
        }
    }

    fn restore(&self, candidate: &Path, previous: Option<&Path>) -> Result<(), SetupError> {
        match self.observe_fixed_service() {
            OpenServiceObservation::OwnedRunning => {
                if !self.owned_service_points_to(candidate)? {
                    return Err(candidate_changed_before_rollback());
                }
                self.stop()?;
            }
            OpenServiceObservation::OwnedStopped => {
                if !self.owned_service_points_to(candidate)? {
                    return Err(candidate_changed_before_rollback());
                }
            }
            OpenServiceObservation::Absent
            | OpenServiceObservation::Foreign
            | OpenServiceObservation::Unknown => {
                return Err(candidate_changed_before_rollback());
            }
        }
        match previous {
            Some(previous) => self.reconfigure(previous),
            None => self.remove(),
        }
    }

    fn rollback_completed(&self, verb: &str) {
        crate::event_log::rollback_completed(verb);
    }
}

fn candidate_changed_before_rollback() -> SetupError {
    SetupError::CleanupUnknown(
        "candidate service binding changed before exact runtime rollback".to_owned(),
    )
}
