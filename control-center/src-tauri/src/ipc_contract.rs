use crate::{app, diagnostics, execution, machine_integration, preview, profile};
use serde::{Serialize, de::DeserializeOwned};
use serde_json::Value;

fn round_trip<T: DeserializeOwned + Serialize>(value: &Value) {
    let payload = serde_json::from_value::<T>(value.clone())
        .unwrap_or_else(|error| panic!("{}: {error}", std::any::type_name::<T>()));
    assert_eq!(
        serde_json::to_value(payload).unwrap(),
        *value,
        "{}",
        std::any::type_name::<T>()
    );
}

#[test]
fn invoke_payloads_match_typescript() {
    let literal = include_str!("../../tests/ipc.fixture.ts")
        .split_once("export const payloads = ")
        .unwrap()
        .1
        .trim_end()
        .strip_suffix(" satisfies Payloads;")
        .unwrap();
    let wire: Value = serde_json::from_str(literal).unwrap();
    assert_eq!(
        serde_json::json!(crate::command_error::CommandError::installation_not_found()),
        wire["error"]
    );
    round_trip::<app::LaunchContext>(&wire["launch"]);
    round_trip::<preview::InstallationStatus>(&wire["installation"]);
    round_trip::<execution::RepublishOutcome>(&wire["republish"]);
    for process in wire["processStates"].as_object().unwrap().values() {
        round_trip::<machine_integration::LegacyTrayProcessState>(process);
    }
    for startup in wire["startupStates"].as_object().unwrap().values() {
        round_trip::<machine_integration::LegacyTrayStartupState>(startup);
    }
    round_trip::<machine_integration::LegacyTrayExitRequest>(&wire["expectedIdentity"]);
    round_trip::<Vec<machine_integration::PublicMachineAction>>(&wire["actions"]);
    round_trip::<execution::ManualLaunchCandidate>(&wire["candidate"]);
    round_trip::<execution::AppliedProfile>(&wire["applied"]);
    round_trip::<profile::ProfileEntry>(&wire["entry"]);
    round_trip::<profile::LegacyProfileCandidate>(&wire["legacy"]);
    round_trip::<profile::ProfileSnapshot>(&wire["profile"]);
    round_trip::<mactype_service_contract::event_log::EventRecord>(&wire["event"]);
    round_trip::<diagnostics::EventFilter>(&wire["filter"]);
    round_trip::<diagnostics::EventLogSummary>(&wire["summary"]);
    round_trip::<preview::PreviewSample>(&wire["sample"]);
    round_trip::<preview::PreviewResult>(&wire["result"]);
    round_trip::<preview::NativePreviewOptions>(&wire["options"]);
    round_trip::<preview::NativePreviewState>(&wire["state"]);
}
