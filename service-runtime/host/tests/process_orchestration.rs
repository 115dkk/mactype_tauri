#[path = "support/broker.rs"]
mod broker_support;
#[path = "support/event_sink.rs"]
mod event_sink;
#[path = "support/inspector.rs"]
mod inspector_support;

use broker_support::ScriptedBroker;
use event_sink::{RecordingEventSink, discard_events};
use inspector_support::{InspectorResponse, ScriptedInspector};
use std::collections::VecDeque;
use std::sync::Arc;
use std::sync::Mutex;
use std::time::{Duration, Instant};

use mactype_service_contract::{
    ConsoleProcessPolicy, PrivateFreeTypePolicy, ProcessAdmissionPolicies, ProfileDigest,
    RendererRuntimeBinding, RuntimeGenerationId, StructuredServiceError, event_log::read_events,
};
use mactype_service_host::{
    BinarySignaturePolicy, BrokerDisposition, BrokerResult, DynamicCodePolicy, HostEvent,
    HostEventSink, ImageSubsystem, InjectionBroker, InjectionRequest, InspectionEvidence,
    MAX_TRACKED_PROCESS_RESULTS, OrchestratorConfiguration, PROCESS_CREATION_QUERY,
    PrivateFreeTypeClassification, ProcessArchitecture, ProcessEventSource, ProcessIdentity,
    ProcessInspection, ProcessInspectionError, ProcessInspector, ProcessOrchestrator,
    ProcessOutcome, RetryPolicy, RetryScheduler, SessionChange, SystemCallDisablePolicy,
    TARGET_VANISHED_RESULT_CODE, TargetLifecycle, TargetLiveness, initialize_process_orchestration,
    subscribe_process_creation,
};

const PROFILE_DIGEST: &str =
    "sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const RUNTIME_GENERATION: &str = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

fn binding() -> RendererRuntimeBinding {
    RendererRuntimeBinding::new(
        RuntimeGenerationId::parse(RUNTIME_GENERATION).unwrap(),
        ProfileDigest::parse(PROFILE_DIGEST).unwrap(),
    )
}

#[derive(Default)]
struct RecordingEventSource {
    query: Option<String>,
}

impl ProcessEventSource for RecordingEventSource {
    fn subscribe(&mut self, query: &str) -> Result<(), StructuredServiceError> {
        self.query = Some(query.to_owned());
        Ok(())
    }

    fn next_pid(&mut self, _timeout: Duration) -> Result<Option<u32>, StructuredServiceError> {
        Ok(None)
    }
}

#[test]
fn observer_subscribes_to_the_immediate_process_start_trace() {
    let mut source = RecordingEventSource::default();

    subscribe_process_creation(&mut source).unwrap();

    assert_eq!(
        PROCESS_CREATION_QUERY,
        "SELECT ProcessID FROM Win32_ProcessStartTrace"
    );
    assert_eq!(source.query.as_deref(), Some(PROCESS_CREATION_QUERY));
}

struct FixedInspector {
    identity: ProcessIdentity,
}

fn ordinary_inspection(identity: ProcessIdentity) -> ProcessInspection {
    ProcessInspection {
        identity,
        image_name: InspectionEvidence::Known("ordinary.exe".to_owned()),
        protected: InspectionEvidence::Known(false),
        critical: InspectionEvidence::Known(false),
        dynamic_code: InspectionEvidence::Known(DynamicCodePolicy {
            prohibit_dynamic_code: false,
            allow_thread_opt_out: false,
        }),
        binary_signature: InspectionEvidence::Known(BinarySignaturePolicy {
            microsoft_signed_only: false,
            store_signed_only: false,
            mitigation_opt_in: false,
        }),
        system_call_disable: InspectionEvidence::Known(SystemCallDisablePolicy {
            disallow_win32k_system_calls: false,
        }),
    }
}

impl ProcessInspector for FixedInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        assert_eq!(pid, self.identity.pid);
        Ok(ordinary_inspection(self.identity.clone()))
    }
}

struct PrivateFreeTypeInspector {
    identity: ProcessIdentity,
}

impl ProcessInspector for PrivateFreeTypeInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        assert_eq!(pid, self.identity.pid);
        Ok(ordinary_inspection(self.identity.clone()))
    }

    fn classify_private_freetype_process(
        &self,
        _identity: &ProcessIdentity,
    ) -> PrivateFreeTypeClassification {
        PrivateFreeTypeClassification::Detected
    }
}

struct ConsolePolicyInspector {
    identity: ProcessIdentity,
}

impl ProcessInspector for ConsolePolicyInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        assert_eq!(pid, self.identity.pid);
        Ok(ordinary_inspection(self.identity.clone()))
    }

    fn probe_image_subsystem(&self, _identity: &ProcessIdentity) -> ImageSubsystem {
        ImageSubsystem::Console
    }
}

struct InspectionInspector(ProcessInspection);

impl ProcessInspector for InspectionInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        assert_eq!(pid, self.0.identity.pid);
        Ok(self.0.clone())
    }
}

#[derive(Default)]
struct RecordingBroker {
    requests: Mutex<Vec<InjectionRequest>>,
}

impl InjectionBroker for RecordingBroker {
    fn inject(&self, request: &InjectionRequest) -> BrokerResult {
        self.requests.lock().unwrap().push(request.clone());
        BrokerResult {
            disposition: BrokerDisposition::Injected,
            code: "module-loaded".to_owned(),
            win32_error: None,
        }
    }
}

#[test]
fn process_identity_is_requeried_before_the_fixed_broker_request() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 133_967_890_123_456_789,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = FixedInspector {
        identity: identity.clone(),
    };
    let broker = RecordingBroker::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(
        *broker.requests.lock().unwrap(),
        [InjectionRequest {
            identity,
            binding: binding(),
        }]
    );
}

#[test]
fn process_orchestration_does_not_invoke_the_broker_for_detected_private_freetype() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 133_967_890_123_456_789,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = PrivateFreeTypeInspector { identity };
    let broker = RecordingBroker::default();
    let private_freetype =
        PrivateFreeTypePolicy::from_profile_bytes(b"[General]\r\nSkipPrivateFreeType=1\r\n");
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        OrchestratorConfiguration {
            admission_policies: ProcessAdmissionPolicies {
                private_freetype,
                ..Default::default()
            },
            ..Default::default()
        },
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Skipped
    );
    assert!(broker.requests.lock().unwrap().is_empty());
}

#[test]
fn console_policy_skip_records_the_process_local_code_without_invoking_the_broker() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = ConsolePolicyInspector {
        identity: identity.clone(),
    };
    let broker = RecordingBroker::default();
    let console_process =
        ConsoleProcessPolicy::from_profile_bytes(b"[General]\r\nSkipConsoleProcesses=1\r\n");
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        OrchestratorConfiguration {
            admission_policies: ProcessAdmissionPolicies {
                console_process,
                ..Default::default()
            },
            ..Default::default()
        },
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(identity.pid).unwrap(),
        ProcessOutcome::Skipped
    );
    assert!(broker.requests.lock().unwrap().is_empty());
    let result = orchestrator
        .last_result(identity.pid, identity.creation_time)
        .unwrap();
    assert_eq!(result.code, "console-process-policy");
    assert_eq!(result.attempts, 0);
    assert!(orchestrator.generation_health_error().is_none());
}

#[test]
fn session_zero_service_self_protected_and_critical_targets_are_skipped() {
    let service_self = ProcessIdentity {
        pid: 900,
        creation_time: 1,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let broker = RecordingBroker::default();
    let service_inspector = FixedInspector {
        identity: service_self.clone(),
    };
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &service_inspector,
        &broker,
        Default::default(),
        discard_events(),
    );
    assert_eq!(
        orchestrator.handle_pid(service_self.pid).unwrap(),
        ProcessOutcome::Skipped
    );
    assert!(broker.requests.lock().unwrap().is_empty());

    let session_zero = ordinary_inspection(ProcessIdentity {
        pid: 42,
        creation_time: 2,
        session_id: 0,
        architecture: ProcessArchitecture::X64,
    });
    let mut protected = ordinary_inspection(ProcessIdentity {
        pid: 43,
        creation_time: 3,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    });
    protected.protected = InspectionEvidence::Known(true);
    let mut critical = ordinary_inspection(ProcessIdentity {
        pid: 44,
        creation_time: 4,
        session_id: 2,
        architecture: ProcessArchitecture::X86,
    });
    critical.critical = InspectionEvidence::Known(true);

    for inspection in [session_zero, protected, critical] {
        let pid = inspection.identity.pid;
        let inspector = InspectionInspector(inspection);
        let broker = RecordingBroker::default();
        let mut orchestrator = ProcessOrchestrator::new(
            900,
            binding(),
            &inspector,
            &broker,
            Default::default(),
            discard_events(),
        );

        assert_eq!(
            orchestrator.handle_pid(pid).unwrap(),
            ProcessOutcome::Skipped
        );
        assert!(broker.requests.lock().unwrap().is_empty());
    }
}

struct InspectionSequenceInspector {
    inspections: Mutex<VecDeque<ProcessInspection>>,
}

impl ProcessInspector for InspectionSequenceInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        let inspection = self.inspections.lock().unwrap().pop_front().unwrap();
        assert_eq!(inspection.identity.pid, pid);
        Ok(inspection)
    }
}

#[test]
fn an_explicit_hook_block_skips_only_that_process_without_latching_the_image_name() {
    let mut blocked = ordinary_inspection(ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    });
    blocked.image_name = InspectionEvidence::Known("same-app.exe".to_owned());
    blocked.dynamic_code = InspectionEvidence::Known(DynamicCodePolicy {
        prohibit_dynamic_code: true,
        allow_thread_opt_out: false,
    });

    let mut eligible = ordinary_inspection(ProcessIdentity {
        pid: 43,
        creation_time: 101,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    });
    eligible.image_name = InspectionEvidence::Known("same-app.exe".to_owned());

    let inspector = InspectionSequenceInspector {
        inspections: Mutex::new(VecDeque::from([blocked.clone(), blocked, eligible])),
    };
    let broker = RecordingBroker::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Skipped
    );
    assert!(broker.requests.lock().unwrap().is_empty());
    assert!(orchestrator.generation_health_error().is_none());
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Duplicate,
        "the exact explicitly skipped process must stay excluded"
    );
    let skip = orchestrator
        .last_result(42, 100)
        .expect("the process-local skip evidence must be retained");
    assert_eq!(skip.outcome, ProcessOutcome::Skipped);
    assert_eq!(skip.code, "dynamic-code-policy-blocks-hooks");
    assert_eq!(skip.attempts, 0);

    assert_eq!(
        orchestrator.handle_pid(43).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(
        broker.requests.lock().unwrap()[0].identity.pid,
        43,
        "the explicit PID-local block must not become an image-wide ban"
    );
    assert!(orchestrator.generation_health_error().is_none());
}

struct FailingInspector {
    error: ProcessInspectionError,
}

impl ProcessInspector for FailingInspector {
    fn inspect(&self, _pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        Err(self.error.clone())
    }
}

struct MismatchedInspector;

impl ProcessInspector for MismatchedInspector {
    fn inspect(&self, _pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        Ok(ordinary_inspection(ProcessIdentity {
            pid: 77,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        }))
    }
}

#[test]
fn unknown_inspector_failures_and_identity_mismatch_remain_errors_without_helper_retry() {
    let broker = RecordingBroker::default();
    let inspector = FailingInspector {
        error: ProcessInspectionError::Infrastructure(StructuredServiceError {
            code: "inspector-infrastructure-failed".to_owned(),
            message: "the inspector adapter failed".to_owned(),
            win32_error: Some(1722),
        }),
    };
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    let error = orchestrator.handle_pid(42).unwrap_err();
    assert_eq!(error.code, "inspector-infrastructure-failed");
    assert!(broker.requests.lock().unwrap().is_empty());

    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &MismatchedInspector,
        &broker,
        Default::default(),
        discard_events(),
    );
    let error = orchestrator.handle_pid(42).unwrap_err();
    assert_eq!(error.code, "process-identity-mismatch");
    assert!(broker.requests.lock().unwrap().is_empty());
}

struct SequenceInspector {
    identities: Mutex<VecDeque<ProcessIdentity>>,
}

impl ProcessInspector for SequenceInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        let identity = self.identities.lock().unwrap().pop_front().unwrap();
        assert_eq!(identity.pid, pid);
        Ok(ordinary_inspection(identity))
    }
}

#[test]
fn duplicate_identity_is_suppressed_but_a_reused_pid_with_new_creation_time_is_processed() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let reused = ProcessIdentity {
        creation_time: 101,
        ..identity.clone()
    };
    let inspector = SequenceInspector {
        identities: Mutex::new(VecDeque::from([identity.clone(), identity, reused])),
    };
    let broker = RecordingBroker::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Duplicate
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 2);
}

struct SequenceBroker {
    results: Mutex<VecDeque<BrokerResult>>,
    requests: Mutex<Vec<InjectionRequest>>,
}

impl InjectionBroker for SequenceBroker {
    fn inject(&self, request: &InjectionRequest) -> BrokerResult {
        self.requests.lock().unwrap().push(request.clone());
        self.results.lock().unwrap().pop_front().unwrap()
    }
}

#[derive(Default)]
struct RecordingScheduler {
    waits: Mutex<Vec<Duration>>,
}

impl RetryScheduler for RecordingScheduler {
    fn wait(&self, delay: Duration) -> bool {
        self.waits.lock().unwrap().push(delay);
        true
    }
}

#[test]
fn retryable_helper_failures_use_bounded_exponential_backoff() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = FixedInspector { identity };
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([
            BrokerResult {
                disposition: BrokerDisposition::Retryable,
                code: "session-unavailable".to_owned(),
                win32_error: Some(5),
            },
            BrokerResult {
                disposition: BrokerDisposition::Retryable,
                code: "architecture-unavailable".to_owned(),
                win32_error: Some(5),
            },
            BrokerResult {
                disposition: BrokerDisposition::Injected,
                code: "module-loaded".to_owned(),
                win32_error: None,
            },
        ])),
        requests: Mutex::new(Vec::new()),
    };
    let scheduler = RecordingScheduler::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        OrchestratorConfiguration {
            retry_policy: RetryPolicy {
                max_attempts: 3,
                initial_delay: Duration::from_millis(10),
                max_delay: Duration::from_millis(25),
            },
            retry_scheduler: Some(&scheduler),
            ..Default::default()
        },
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 3);
    assert_eq!(
        *scheduler.waits.lock().unwrap(),
        [Duration::from_millis(10), Duration::from_millis(20)]
    );
}

#[test]
fn each_typed_retryable_outcome_retries_the_same_process_identity() {
    for code in [
        "session-unavailable",
        "identity-unavailable",
        "architecture-unavailable",
        "module-inventory-unavailable",
    ] {
        let inspector = FixedInspector {
            identity: ProcessIdentity {
                pid: 42,
                creation_time: 100,
                session_id: 2,
                architecture: ProcessArchitecture::X64,
            },
        };
        let broker = SequenceBroker {
            results: Mutex::new(VecDeque::from([
                BrokerResult {
                    disposition: BrokerDisposition::Retryable,
                    code: code.to_owned(),
                    win32_error: Some(5),
                },
                BrokerResult {
                    disposition: BrokerDisposition::Injected,
                    code: "module-loaded".to_owned(),
                    win32_error: None,
                },
            ])),
            requests: Mutex::new(Vec::new()),
        };
        let scheduler = RecordingScheduler::default();
        let mut orchestrator = ProcessOrchestrator::new(
            900,
            binding(),
            &inspector,
            &broker,
            OrchestratorConfiguration {
                retry_scheduler: Some(&scheduler),
                ..Default::default()
            },
            discard_events(),
        );

        assert_eq!(
            orchestrator.handle_pid(42).unwrap(),
            ProcessOutcome::Injected,
            "typed retryable evidence {code} must retry"
        );
        assert_eq!(broker.requests.lock().unwrap().len(), 2);
        assert_eq!(scheduler.waits.lock().unwrap().len(), 1);
    }
}

#[test]
fn diagnostic_codes_cannot_promote_a_verified_rejection_to_retryable() {
    for code in [
        "remote-load-timeout",
        "remote-load-cleanup-unknown",
        "remote-wait-cleanup-unknown",
        "remote-memory-cleanup-unknown",
        "post-injection-state-cleanup-unknown",
        "helper-absolute-timeout-cleanup-unknown",
        "helper-launch-failed-cleanup-unknown",
        "helper-response-invalid",
        "helper-exit-mismatch",
        "protected-or-inaccessible",
        "fixed-module-missing",
        "remote-allocation-failed",
        "remote-write-failed",
        "loader-address-unavailable",
        "remote-thread-failed",
    ] {
        let inspector = FixedInspector {
            identity: ProcessIdentity {
                pid: 42,
                creation_time: 100,
                session_id: 2,
                architecture: ProcessArchitecture::X64,
            },
        };
        let broker = SequenceBroker {
            results: Mutex::new(VecDeque::from([BrokerResult {
                disposition: BrokerDisposition::Rejected,
                code: code.to_owned(),
                win32_error: Some(5),
            }])),
            requests: Mutex::new(Vec::new()),
        };
        let scheduler = RecordingScheduler::default();
        let mut orchestrator = ProcessOrchestrator::new(
            900,
            binding(),
            &inspector,
            &broker,
            OrchestratorConfiguration {
                retry_scheduler: Some(&scheduler),
                ..Default::default()
            },
            discard_events(),
        );

        assert_eq!(
            orchestrator.handle_pid(42).unwrap(),
            ProcessOutcome::Rejected
        );
        assert_eq!(broker.requests.lock().unwrap().len(), 1);
        assert!(scheduler.waits.lock().unwrap().is_empty());
        let result = orchestrator.last_result(42, 100).unwrap();
        assert_eq!(result.attempts, 1);
        assert_eq!(result.code, code);
        assert!(orchestrator.generation_health_error().is_none());
    }
}

struct CancellingScheduler;

impl RetryScheduler for CancellingScheduler {
    fn wait(&self, _delay: Duration) -> bool {
        false
    }
}

#[test]
fn retry_policy_consumes_typed_broker_semantics_not_diagnostic_code_text() {
    let inspector = FixedInspector {
        identity: ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    };
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([
            BrokerResult {
                disposition: BrokerDisposition::Retryable,
                code: "diagnostic-text-does-not-authorize-retry".to_owned(),
                win32_error: None,
            },
            BrokerResult {
                disposition: BrokerDisposition::Injected,
                code: "module-loaded".to_owned(),
                win32_error: None,
            },
        ])),
        requests: Mutex::new(Vec::new()),
    };
    let scheduler = RecordingScheduler::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        OrchestratorConfiguration {
            retry_scheduler: Some(&scheduler),
            ..Default::default()
        },
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 2);
    assert_eq!(scheduler.waits.lock().unwrap().len(), 1);
}

#[test]
fn invalid_broker_diagnostic_evidence_is_bounded_and_typed_as_integrity_uncertainty() {
    let inspector = FixedInspector {
        identity: ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    };
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([BrokerResult {
            disposition: BrokerDisposition::Rejected,
            code: "x".repeat(129),
            win32_error: None,
        }])),
        requests: Mutex::new(Vec::new()),
    };
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Rejected
    );
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(
        record.broker_disposition,
        BrokerDisposition::UncertainIntegrity
    );
    assert_eq!(record.code, "broker-diagnostic-evidence-invalid");
    assert_eq!(
        orchestrator.generation_health_error().unwrap().code,
        "injection-helper-response-integrity-unknown"
    );
}

#[test]
fn stop_or_shutdown_cancels_retry_without_another_helper_launch() {
    let inspector = FixedInspector {
        identity: ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    };
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([BrokerResult {
            disposition: BrokerDisposition::Retryable,
            code: "session-unavailable".to_owned(),
            win32_error: None,
        }])),
        requests: Mutex::new(Vec::new()),
    };
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        OrchestratorConfiguration {
            retry_scheduler: Some(&CancellingScheduler),
            ..Default::default()
        },
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Cancelled
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 1);
}

#[test]
fn exhausted_retry_records_the_last_bounded_process_result() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = FixedInspector {
        identity: identity.clone(),
    };
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([
            BrokerResult {
                disposition: BrokerDisposition::Retryable,
                code: "identity-unavailable".to_owned(),
                win32_error: Some(87),
            },
            BrokerResult {
                disposition: BrokerDisposition::Retryable,
                code: "module-inventory-unavailable".to_owned(),
                win32_error: Some(1460),
            },
        ])),
        requests: Mutex::new(Vec::new()),
    };
    let scheduler = RecordingScheduler::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        OrchestratorConfiguration {
            retry_policy: RetryPolicy {
                max_attempts: 2,
                initial_delay: Duration::ZERO,
                max_delay: Duration::ZERO,
            },
            retry_scheduler: Some(&scheduler),
            ..Default::default()
        },
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(identity.pid).unwrap(),
        ProcessOutcome::RetryExhausted
    );
    let result = orchestrator
        .last_result(identity.pid, identity.creation_time)
        .expect("the final bounded attempt must remain observable");
    assert_eq!(result.identity, identity);
    assert_eq!(result.binding, binding());
    assert_eq!(result.outcome, ProcessOutcome::RetryExhausted);
    assert_eq!(result.attempts, 2);
    assert_eq!(result.code, "module-inventory-unavailable");
    assert_eq!(result.win32_error, Some(1460));
}

struct IdentityFromPidInspector;

impl ProcessInspector for IdentityFromPidInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        Ok(ordinary_inspection(ProcessIdentity {
            pid,
            creation_time: u64::from(pid),
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        }))
    }
}

#[test]
fn process_result_memory_is_bounded_and_evicts_the_oldest_identity() {
    let broker = RecordingBroker::default();
    let mut orchestrator = ProcessOrchestrator::new(
        u32::MAX,
        binding(),
        &IdentityFromPidInspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    for pid in 1..=(MAX_TRACKED_PROCESS_RESULTS as u32 + 1) {
        assert_eq!(
            orchestrator.handle_pid(pid).unwrap(),
            ProcessOutcome::Injected
        );
    }

    assert_eq!(
        orchestrator.tracked_process_count(),
        MAX_TRACKED_PROCESS_RESULTS
    );
    assert!(orchestrator.last_result(1, 1).is_none());
    assert!(
        orchestrator
            .last_result(
                MAX_TRACKED_PROCESS_RESULTS as u32 + 1,
                MAX_TRACKED_PROCESS_RESULTS as u64 + 1,
            )
            .is_some()
    );
}

#[test]
fn wts_logoff_clears_dedupe_state_for_that_session() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = FixedInspector { identity };
    let broker = RecordingBroker::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Duplicate
    );

    orchestrator.handle_session_change(SessionChange {
        event_type: mactype_service_host::SessionEvent::Logoff,
        session_id: 2,
    });

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 2);
}

#[test]
fn session_queue_overflow_clears_all_dedupe_state() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = FixedInspector { identity };
    let broker = RecordingBroker::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Duplicate
    );

    orchestrator.handle_session_change(SessionChange::overflow());

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
}

struct ServiceStopBroker;

impl InjectionBroker for ServiceStopBroker {
    fn inject(&self, _request: &InjectionRequest) -> BrokerResult {
        BrokerResult {
            disposition: BrokerDisposition::Cancelled,
            code: "helper-cancelled-service-stop".to_owned(),
            win32_error: None,
        }
    }
}

struct LateSuccessBroker;

impl InjectionBroker for LateSuccessBroker {
    fn inject(&self, _request: &InjectionRequest) -> BrokerResult {
        BrokerResult {
            disposition: BrokerDisposition::Injected,
            code: "module-loaded-late".to_owned(),
            win32_error: None,
        }
    }
}

#[test]
fn verified_late_success_records_generation_bound_telemetry() {
    let inspector = FixedInspector {
        identity: ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    };
    let scheduler = RecordingScheduler::default();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &LateSuccessBroker,
        OrchestratorConfiguration {
            retry_scheduler: Some(&scheduler),
            ..Default::default()
        },
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    let telemetry = orchestrator.injection_telemetry();
    assert_eq!(telemetry.x64.success_count, 1);
    assert_eq!(telemetry.x86.success_count, 0);
    let success = telemetry.x64.last_success.unwrap();
    assert_eq!(success.pid, 42);
    assert_eq!(success.creation_time, 100);
    assert_eq!(success.session_id, 2);
    assert_eq!(success.runtime_generation_id, RUNTIME_GENERATION);
    assert_eq!(success.profile_digest, PROFILE_DIGEST);
}

#[test]
fn service_stop_cancellation_is_not_retried_or_classified_as_degraded() {
    let inspector = FixedInspector {
        identity: ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    };
    let broker = ServiceStopBroker;
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Cancelled
    );
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(record.outcome, ProcessOutcome::Cancelled);
    assert_eq!(record.attempts, 1);
}

#[test]
fn post_resume_service_stop_is_terminal_and_degrades_its_generation() {
    let inspector = FixedInspector {
        identity: ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    };
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([BrokerResult {
            disposition: BrokerDisposition::UncertainCleanup,
            code: "helper-service-stop-cleanup-unknown".to_owned(),
            win32_error: Some(1223),
        }])),
        requests: Mutex::new(Vec::new()),
    };
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Rejected
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 1);
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(record.attempts, 1);
    assert_eq!(record.outcome, ProcessOutcome::Rejected);
    let health_error = orchestrator.generation_health_error().unwrap();
    assert_eq!(health_error.code, "injection-cleanup-unknown");
    assert_eq!(health_error.win32_error, Some(1223));
}

struct ProbingInspector {
    identity: ProcessIdentity,
    liveness: TargetLiveness,
    lifecycles: Mutex<VecDeque<TargetLifecycle>>,
    probes: Mutex<Vec<ProcessIdentity>>,
}

impl ProbingInspector {
    fn new(identity: ProcessIdentity, liveness: TargetLiveness) -> Self {
        Self {
            identity,
            liveness,
            lifecycles: Mutex::new(VecDeque::from([TargetLifecycle::Running])),
            probes: Mutex::new(Vec::new()),
        }
    }

    fn with_lifecycle(
        identity: ProcessIdentity,
        liveness: TargetLiveness,
        lifecycle: TargetLifecycle,
    ) -> Self {
        Self {
            identity,
            liveness,
            lifecycles: Mutex::new(VecDeque::from([TargetLifecycle::Running, lifecycle])),
            probes: Mutex::new(Vec::new()),
        }
    }
}

impl ProcessInspector for ProbingInspector {
    fn inspect(&self, pid: u32) -> Result<ProcessInspection, ProcessInspectionError> {
        assert_eq!(pid, self.identity.pid);
        Ok(ordinary_inspection(self.identity.clone()))
    }

    fn probe_target_liveness(&self, identity: &ProcessIdentity) -> TargetLiveness {
        self.probes.lock().unwrap().push(identity.clone());
        self.liveness
    }

    fn probe_target_lifecycle(&self, _identity: &ProcessIdentity) -> TargetLifecycle {
        self.lifecycles
            .lock()
            .unwrap()
            .pop_front()
            .unwrap_or(TargetLifecycle::Running)
    }
}

fn cleanup_unknown_broker() -> SequenceBroker {
    SequenceBroker {
        results: Mutex::new(VecDeque::from([BrokerResult {
            disposition: BrokerDisposition::UncertainCleanup,
            code: "post-injection-state-cleanup-unknown".to_owned(),
            win32_error: Some(299),
        }])),
        requests: Mutex::new(Vec::new()),
    }
}

fn helper_failure_events(events: &[HostEvent]) -> Vec<&HostEvent> {
    events
        .iter()
        .filter(|event| matches!(event, HostEvent::HelperBrokerFailed { .. }))
        .collect()
}

#[test]
#[cfg_attr(
    all(miri, windows),
    ignore = "Windows Miri does not implement CreateDirectoryW"
)]
fn cleanup_unknown_for_a_vanished_target_is_a_trusted_skip_with_a_bounded_result() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = ProbingInspector::new(identity.clone(), TargetLiveness::Vanished);
    let broker = cleanup_unknown_broker();
    let directory = tempfile::tempdir().unwrap();
    let sink = RecordingEventSink::new(directory.path().join("host.log"), Instant::now());
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        sink.clone(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Skipped
    );
    assert_eq!(
        *inspector.probes.lock().unwrap(),
        std::slice::from_ref(&identity)
    );
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(record.outcome, ProcessOutcome::Skipped);
    assert_eq!(record.code, TARGET_VANISHED_RESULT_CODE);
    assert_eq!(record.win32_error, Some(299));
    assert!(
        orchestrator.generation_health_error().is_none(),
        "a proven target vanish must not change global service health"
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Duplicate
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 1);
    assert!(helper_failure_events(&sink.events()).is_empty());
}

#[test]
#[cfg_attr(
    all(miri, windows),
    ignore = "Windows Miri does not implement CreateDirectoryW"
)]
fn cleanup_unknown_for_a_target_still_alive_keeps_the_degraded_classification() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = ProbingInspector::new(identity, TargetLiveness::Alive);
    let broker = cleanup_unknown_broker();
    let directory = tempfile::tempdir().unwrap();
    let sink = RecordingEventSink::new(directory.path().join("host.log"), Instant::now());
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        sink.clone(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Rejected
    );
    assert_eq!(inspector.probes.lock().unwrap().len(), 1);
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(record.outcome, ProcessOutcome::Rejected);
    assert_eq!(record.code, "post-injection-state-cleanup-unknown");
    let health_error = orchestrator.generation_health_error().unwrap();
    assert_eq!(health_error.code, "injection-cleanup-unknown");
    assert_eq!(health_error.win32_error, Some(299));
    let events = sink.events();
    assert_eq!(helper_failure_events(&events).len(), 1);
    assert!(matches!(
        helper_failure_events(&events)[0],
        HostEvent::HelperBrokerFailed { architecture, code, detail }
            if *architecture == ProcessArchitecture::X64
                && code == "post-injection-state-cleanup-unknown"
                && detail.as_deref().is_some_and(|value| value.contains("pid=42"))
    ));
}

#[test]
#[cfg_attr(
    all(miri, windows),
    ignore = "Windows Miri does not implement CreateDirectoryW"
)]
fn cleanup_unknown_for_an_exiting_target_is_a_quiet_target_exiting_skip() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector =
        ProbingInspector::with_lifecycle(identity, TargetLiveness::Alive, TargetLifecycle::Exiting);
    let broker = cleanup_unknown_broker();
    let directory = tempfile::tempdir().unwrap();
    let sink = RecordingEventSink::new(directory.path().join("host.log"), Instant::now());
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        sink.clone(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Skipped
    );
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(record.code, "target-exiting");
    assert!(orchestrator.generation_health_error().is_none());
    assert!(helper_failure_events(&sink.events()).is_empty());
}

#[test]
fn undeterminable_liveness_after_cleanup_unknown_keeps_the_degraded_classification() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = ProbingInspector::new(identity, TargetLiveness::Unknown);
    let broker = cleanup_unknown_broker();
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Rejected
    );
    let health_error = orchestrator.generation_health_error().unwrap();
    assert_eq!(health_error.code, "injection-cleanup-unknown");
}

#[test]
fn terminal_results_without_cleanup_unknown_never_probe_target_liveness() {
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = ProbingInspector::new(identity, TargetLiveness::Vanished);
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([BrokerResult {
            disposition: BrokerDisposition::Rejected,
            code: "module-load-failed".to_owned(),
            win32_error: None,
        }])),
        requests: Mutex::new(Vec::new()),
    };
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Rejected
    );
    assert!(inspector.probes.lock().unwrap().is_empty());
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(record.code, "module-load-failed");
}

#[test]
fn conflicting_mactype_module_is_terminal_deduplicated_and_process_local() {
    let inspector = FixedInspector {
        identity: ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    };
    let broker = SequenceBroker {
        results: Mutex::new(VecDeque::from([BrokerResult {
            disposition: BrokerDisposition::Rejected,
            code: "conflicting-mactype-module-loaded".to_owned(),
            win32_error: None,
        }])),
        requests: Mutex::new(Vec::new()),
    };
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        discard_events(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Rejected
    );
    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Duplicate
    );
    assert_eq!(broker.requests.lock().unwrap().len(), 1);
    let record = orchestrator.last_result(42, 100).unwrap();
    assert_eq!(record.attempts, 1);
    assert_eq!(record.code, "conflicting-mactype-module-loaded");
    assert!(orchestrator.generation_health_error().is_none());
}

struct SharedEventSource {
    query: Arc<Mutex<Option<String>>>,
}

impl ProcessEventSource for SharedEventSource {
    fn subscribe(&mut self, query: &str) -> Result<(), StructuredServiceError> {
        *self.query.lock().unwrap() = Some(query.to_owned());
        Ok(())
    }

    fn next_pid(&mut self, _timeout: Duration) -> Result<Option<u32>, StructuredServiceError> {
        Ok(None)
    }
}

#[derive(Default)]
struct ReadyBroker {
    checked: Arc<Mutex<Vec<ProcessArchitecture>>>,
}

impl InjectionBroker for ReadyBroker {
    fn verify_ready(
        &self,
        architecture: ProcessArchitecture,
    ) -> Result<(), StructuredServiceError> {
        self.checked.lock().unwrap().push(architecture);
        Ok(())
    }

    fn inject(&self, _request: &InjectionRequest) -> BrokerResult {
        unreachable!("this test verifies initialization only")
    }
}

#[test]
fn runtime_is_ready_only_after_exact_subscription_and_both_helpers_are_verified() {
    let query = Arc::new(Mutex::new(None));
    let broker = ReadyBroker::default();
    let checked = broker.checked.clone();
    let runtime = initialize_process_orchestration(
        binding(),
        Default::default(),
        900,
        Box::new(SharedEventSource {
            query: query.clone(),
        }),
        Box::new(FixedInspector {
            identity: ProcessIdentity {
                pid: 42,
                creation_time: 100,
                session_id: 2,
                architecture: ProcessArchitecture::X64,
            },
        }),
        Box::new(broker),
        discard_events(),
    )
    .unwrap();

    assert_eq!(
        runtime.readiness,
        mactype_service_contract::ReadinessReport::ready()
    );
    assert_eq!(runtime.binding, binding());
    assert_eq!(
        query.lock().unwrap().as_deref(),
        Some(PROCESS_CREATION_QUERY)
    );
    assert_eq!(
        *checked.lock().unwrap(),
        [ProcessArchitecture::X86, ProcessArchitecture::X64]
    );
}

#[test]
#[cfg_attr(
    all(miri, windows),
    ignore = "Windows Miri does not implement CreateDirectoryW"
)]
fn repeated_rejected_target_results_emit_one_throttled_injection_failed_event() {
    let directory = tempfile::tempdir().unwrap();
    let sink = RecordingEventSink::new(directory.path().join("host.log"), Instant::now());
    let identities = [
        ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
        ProcessIdentity {
            pid: 43,
            creation_time: 101,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    ];
    let inspector = ScriptedInspector::new(identities.iter().cloned().flat_map(|identity| {
        let pid = identity.pid;
        (0..2).map(move |_| {
            (
                pid,
                InspectorResponse::inspected(
                    ordinary_inspection(identity.clone()),
                    mactype_service_host::TargetLifecycle::Running,
                ),
            )
        })
    }));
    let broker =
        ScriptedBroker::new((0..2).map(|_| {
            BrokerResult::new(BrokerDisposition::Rejected, "module-load-failed", Some(5))
        }));
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        sink.clone(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Rejected
    );
    assert_eq!(
        orchestrator.handle_pid(43).unwrap(),
        ProcessOutcome::Rejected
    );

    let events = read_events(&[sink.path().to_owned()], 20);
    assert_eq!(
        events
            .iter()
            .filter(|event| event.code == "injection-failed")
            .count(),
        1
    );
}

#[test]
#[cfg_attr(
    all(miri, windows),
    ignore = "Windows Miri does not implement CreateDirectoryW"
)]
fn successful_injection_emits_its_success_event_once() {
    let directory = tempfile::tempdir().unwrap();
    let sink = RecordingEventSink::new(directory.path().join("host.log"), Instant::now());
    let identity = ProcessIdentity {
        pid: 42,
        creation_time: 100,
        session_id: 2,
        architecture: ProcessArchitecture::X64,
    };
    let inspector = ScriptedInspector::new([(
        identity.pid,
        InspectorResponse::inspected(
            ordinary_inspection(identity),
            mactype_service_host::TargetLifecycle::Running,
        ),
    )]);
    let broker = ScriptedBroker::new([BrokerResult::new(
        BrokerDisposition::Injected,
        "module-loaded",
        None,
    )]);
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        sink.clone(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );

    assert_eq!(
        sink.events()
            .iter()
            .filter(|event| matches!(
                event,
                HostEvent::InjectionResult { record, .. }
                    if record.outcome == ProcessOutcome::Injected
            ))
            .count(),
        1
    );
}

#[test]
#[cfg_attr(
    all(miri, windows),
    ignore = "Windows Miri does not implement CreateDirectoryW"
)]
fn injection_summary_flushes_each_elapsed_window_and_resets_its_counts() {
    let directory = tempfile::tempdir().unwrap();
    let sink = RecordingEventSink::new(directory.path().join("host.log"), Instant::now());
    let identities = [
        ProcessIdentity {
            pid: 42,
            creation_time: 100,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
        ProcessIdentity {
            pid: 43,
            creation_time: 101,
            session_id: 2,
            architecture: ProcessArchitecture::X64,
        },
    ];
    let inspector = ScriptedInspector::new(identities.iter().cloned().map(|identity| {
        (
            identity.pid,
            InspectorResponse::inspected(
                ordinary_inspection(identity),
                mactype_service_host::TargetLifecycle::Running,
            ),
        )
    }));
    let broker = ScriptedBroker::new(
        (0..2).map(|_| BrokerResult::new(BrokerDisposition::Injected, "module-loaded", None)),
    );
    let mut orchestrator = ProcessOrchestrator::new(
        900,
        binding(),
        &inspector,
        &broker,
        Default::default(),
        sink.clone(),
    );

    assert_eq!(
        orchestrator.handle_pid(42).unwrap(),
        ProcessOutcome::Injected
    );
    sink.advance(Duration::from_secs(60));
    assert_eq!(
        orchestrator.handle_pid(43).unwrap(),
        ProcessOutcome::Injected
    );
    sink.advance(Duration::from_secs(60));
    HostEventSink::record(sink.as_ref(), HostEvent::FlushInjectionSummary);

    let events = read_events(&[sink.path().to_owned()], 20);
    let summaries = events
        .iter()
        .filter(|event| event.code == "injection-summary")
        .collect::<Vec<_>>();
    assert_eq!(summaries.len(), 2);
    assert_eq!(
        summaries[0].params.get("injected").map(String::as_str),
        Some("1")
    );
    assert_eq!(
        summaries[1].params.get("injected").map(String::as_str),
        Some("1")
    );
    assert!(
        summaries
            .iter()
            .all(|summary| summary.params.get("failed").map(String::as_str) == Some("0"))
    );
}
