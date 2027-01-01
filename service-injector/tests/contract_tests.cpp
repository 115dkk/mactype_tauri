#include "broker_request.h"
#include "handle_rights.h"
#include "module_inventory.h"
#include "process_lifecycle.h"
#include "remote_injection_verdict.h"
#include "result.h"
#include "safety_policy.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

bool valid_fixed_broker_request_is_accepted() {
    constexpr std::array arguments{
        std::wstring_view{L"mactype-injector.exe"},
        std::wstring_view{L"--process-handle"},
        std::wstring_view{L"4096"},
        std::wstring_view{L"--pid"},
        std::wstring_view{L"1234"},
        std::wstring_view{L"--creation-time"},
        std::wstring_view{L"133967890123456789"},
        std::wstring_view{L"--session-id"},
        std::wstring_view{L"2"},
        std::wstring_view{L"--generation-id"},
        std::wstring_view{L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
        std::wstring_view{L"--profile-digest"},
        std::wstring_view{L"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
    };

    const auto parsed = mactype::injector::parse_broker_request(arguments);
    return parsed.has_value() && parsed->process_handle == 4096U && parsed->pid == 1234U &&
           parsed->expected_creation_time == 133967890123456789ULL &&
           parsed->expected_session_id == 2U &&
           parsed->profile_digest ==
               "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
}

bool arbitrary_runtime_selectors_are_rejected() {
    constexpr std::array base_arguments{
        std::wstring_view{L"mactype-injector.exe"},
        std::wstring_view{L"--process-handle"},
        std::wstring_view{L"4096"},
        std::wstring_view{L"--pid"},
        std::wstring_view{L"1234"},
        std::wstring_view{L"--creation-time"},
        std::wstring_view{L"133967890123456789"},
        std::wstring_view{L"--session-id"},
        std::wstring_view{L"2"},
        std::wstring_view{L"--generation-id"},
        std::wstring_view{L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
        std::wstring_view{L"--profile-digest"},
        std::wstring_view{L"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
    };
    constexpr std::array selectors{
        std::array{std::wstring_view{L"--dll"},
                   std::wstring_view{L"C:\\untrusted\\evil.dll"}},
        std::array{std::wstring_view{L"--executable"},
                   std::wstring_view{L"C:\\untrusted\\evil.exe"}},
        std::array{std::wstring_view{L"--service-name"},
                   std::wstring_view{L"UntrustedService"}},
    };
    for (const auto& selector : selectors) {
        std::vector<std::wstring_view> arguments{base_arguments.begin(), base_arguments.end()};
        arguments.insert(arguments.end(), selector.begin(), selector.end());
        if (mactype::injector::parse_broker_request(arguments).has_value()) {
            return false;
        }
    }
    return true;
}

bool malformed_generation_is_rejected() {
    constexpr std::array arguments{
        std::wstring_view{L"mactype-injector.exe"},
        std::wstring_view{L"--process-handle"},
        std::wstring_view{L"4096"},
        std::wstring_view{L"--pid"},
        std::wstring_view{L"1234"},
        std::wstring_view{L"--creation-time"},
        std::wstring_view{L"133967890123456789"},
        std::wstring_view{L"--session-id"},
        std::wstring_view{L"2"},
        std::wstring_view{L"--generation-id"},
        std::wstring_view{L"not-a-digest"},
        std::wstring_view{L"--profile-digest"},
        std::wstring_view{L"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
    };
    if (mactype::injector::parse_broker_request(arguments).has_value()) {
        return false;
    }
    constexpr std::array uppercase{
        std::wstring_view{L"mactype-injector.exe"},
        std::wstring_view{L"--process-handle"},
        std::wstring_view{L"4096"},
        std::wstring_view{L"--pid"},
        std::wstring_view{L"1234"},
        std::wstring_view{L"--creation-time"},
        std::wstring_view{L"133967890123456789"},
        std::wstring_view{L"--session-id"},
        std::wstring_view{L"2"},
        std::wstring_view{L"--generation-id"},
        std::wstring_view{L"0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef"},
        std::wstring_view{L"--profile-digest"},
        std::wstring_view{L"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
    };
    return !mactype::injector::parse_broker_request(uppercase).has_value();
}

bool malformed_profile_digest_is_rejected() {
    constexpr std::array arguments{
        std::wstring_view{L"mactype-injector.exe"},
        std::wstring_view{L"--process-handle"},
        std::wstring_view{L"4096"},
        std::wstring_view{L"--pid"},
        std::wstring_view{L"1234"},
        std::wstring_view{L"--creation-time"},
        std::wstring_view{L"133967890123456789"},
        std::wstring_view{L"--session-id"},
        std::wstring_view{L"2"},
        std::wstring_view{L"--generation-id"},
        std::wstring_view{L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
        std::wstring_view{L"--profile-digest"},
        std::wstring_view{L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
    };
    return !mactype::injector::parse_broker_request(arguments).has_value();
}

bool malformed_or_missing_process_handle_is_rejected() {
    constexpr std::wstring_view digest =
        L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    constexpr std::array invalid_handles{
        std::wstring_view{L"0"},
        std::wstring_view{L"-1"},
        std::wstring_view{L"not-a-handle"},
        std::wstring_view{L"18446744073709551616"},
    };
    for (const auto handle : invalid_handles) {
        const std::array arguments{
            std::wstring_view{L"mactype-injector.exe"},
            std::wstring_view{L"--process-handle"},
            handle,
            std::wstring_view{L"--pid"},
            std::wstring_view{L"1234"},
            std::wstring_view{L"--creation-time"},
            std::wstring_view{L"133967890123456789"},
            std::wstring_view{L"--session-id"},
            std::wstring_view{L"2"},
            std::wstring_view{L"--generation-id"},
            digest,
            std::wstring_view{L"--profile-digest"},
            std::wstring_view{L"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
        };
        if (mactype::injector::parse_broker_request(arguments).has_value()) {
            return false;
        }
    }
    constexpr std::array missing{
        std::wstring_view{L"mactype-injector.exe"},
        std::wstring_view{L"--pid"},
        std::wstring_view{L"1234"},
        std::wstring_view{L"--creation-time"},
        std::wstring_view{L"133967890123456789"},
        std::wstring_view{L"--session-id"},
        std::wstring_view{L"2"},
        std::wstring_view{L"--generation-id"},
        digest,
        std::wstring_view{L"--profile-digest"},
        std::wstring_view{L"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
    };
    return !mactype::injector::parse_broker_request(missing).has_value();
}

bool helper_frames_match() {
    using namespace mactype::injector;
    const BrokerRequest request{
        4096U, 42U, 1234U, 2U,
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
    };
    std::ifstream frames{"helper-v2.frames"};
    std::size_t bound{};
    if (!(frames >> bound) || bound != 1536U) {
        return false;
    }
    constexpr std::array statuses{
        ResultStatus::injected, ResultStatus::skipped, ResultStatus::rejected,
        ResultStatus::failed, ResultStatus::integrity_failed, ResultStatus::timed_out,
    };
    unsigned seen{};
    std::string row;
    std::getline(frames, row);
    while (std::getline(frames, row)) {
        std::istringstream fields{row};
        unsigned status{}, load{}, disposition{};
        int exit{};
        bool cleanup{};
        std::uint16_t reason{};
        std::string code, expected, json;
        if (!(fields >> status >> exit >> expected >> code >> cleanup >> load >> disposition >> reason >> json)
            || status >= statuses.size()) {
            return false;
        }
        seen |= 1U << status;
        auto result = make_result(request, statuses[status], code, "MacType64.dll", 0U, cleanup);
        if (load != 0U) {
            auto& evidence = result.renderer_evidence.emplace();
            evidence.struct_size = MACTYPE_RENDERER_ACTIVATION_EVIDENCE_V1_SIZE;
            evidence.schema_version = MACTYPE_RENDERER_ACTIVATION_SCHEMA_VERSION;
            evidence.architecture = MACTYPE_RENDERER_ARCHITECTURE_X64;
            evidence.module_load = static_cast<std::uint8_t>(load);
            evidence.disposition = static_cast<std::uint8_t>(disposition);
            evidence.reason = reason;
            evidence.pid = request.pid;
            evidence.session_id = request.expected_session_id;
            evidence.creation_time = request.expected_creation_time;
            std::memcpy(evidence.binding.runtime_generation_id, request.generation_id.data(), request.generation_id.size());
            std::memcpy(evidence.binding.profile_digest, request.profile_digest.data(), request.profile_digest.size());
            std::memcpy(evidence.effective_profile_digest, request.profile_digest.data(), request.profile_digest.size());
            evidence.lifecycle_revision = 1U;
            evidence.capability_active = disposition == MACTYPE_RENDERER_DISPOSITION_ACTIVE;
            evidence.capability_unavailable = disposition == MACTYPE_RENDERER_DISPOSITION_QUIET_SKIP;
            evidence.capability_failed = disposition == MACTYPE_RENDERER_DISPOSITION_FAILED;
            if (!MacTypeValidateRendererActivationEvidenceV1(&evidence)) {
                return false;
            }
            if (reason != 0U && result.status != ResultStatus::timed_out) {
                result.code = MacTypeRendererActivationReasonCode(reason);
            }
        }
        if (exit_code(result.status) != exit || to_json(result) != json) {
            std::cerr << "helper frame mismatch: " << code << '\n';
            return false;
        }
    }
    if (!frames.eof() || seen != (1U << statuses.size()) - 1U) {
        return false;
    }
    auto result = make_result(request, ResultStatus::failed, "", "MacType64.dll");
    std::string code(bound - to_json(result).size(), 'x');
    result.code = code;
    if (to_json(result).size() != bound) {
        return false;
    }
    code.push_back('x');
    result.code = code;
    try {
        static_cast<void>(to_json(result));
    } catch (const std::length_error&) {
        return true;
    }
    return false;
}

bool structured_result_is_bounded() {
    const mactype::injector::BrokerRequest request{
        4096U,
        1234U,
        133967890123456789ULL,
        2U,
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
    };
    const auto result = mactype::injector::make_result(
        request, mactype::injector::ResultStatus::injected, "module-loaded", "MacType64.dll");
    const auto json = mactype::injector::to_json(result);
    return json.size() <= 1536U && json.find("\"schemaVersion\":2") != std::string::npos &&
           json.find("\"cleanupComplete\":true") != std::string::npos &&
           json.find("\"rendererEvidence\":null") != std::string::npos;
}

bool unknown_process_protection_is_rejected() {
    using mactype::injector::protection_state_allows_injection;
    return protection_state_allows_injection(true, true) &&
           !protection_state_allows_injection(true, false) &&
           !protection_state_allows_injection(false, true) &&
           !protection_state_allows_injection(false, false);
}

bool renderer_evidence_is_emitted_as_one_fixed_hex_frame() {
    const mactype::injector::BrokerRequest request{
        4096U,
        1234U,
        133967890123456789ULL,
        2U,
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
    };
    MacTypeRendererActivationEvidenceV1 evidence{};
    evidence.struct_size = MACTYPE_RENDERER_ACTIVATION_EVIDENCE_V1_SIZE;
    evidence.schema_version = MACTYPE_RENDERER_ACTIVATION_SCHEMA_VERSION;
    evidence.architecture = MACTYPE_RENDERER_ARCHITECTURE_X64;
    evidence.module_load = MACTYPE_RENDERER_MODULE_LOAD_LOADED_BY_REQUEST;
    evidence.disposition = MACTYPE_RENDERER_DISPOSITION_ACTIVE;
    evidence.pid = request.pid;
    evidence.session_id = request.expected_session_id;
    evidence.creation_time = request.expected_creation_time;
    std::memcpy(evidence.binding.runtime_generation_id,
                request.generation_id.data(), request.generation_id.size());
    std::memcpy(evidence.binding.profile_digest,
                request.profile_digest.data(), request.profile_digest.size());
    std::memcpy(evidence.effective_profile_digest,
                request.profile_digest.data(), request.profile_digest.size());
    evidence.lifecycle_revision = 1U;
    evidence.capability_active = MACTYPE_RENDERER_CAPABILITY_GDI;
    if (!MacTypeValidateRendererActivationEvidenceV1(&evidence)) {
        return false;
    }
    auto result = mactype::injector::make_result(
        request, mactype::injector::ResultStatus::injected,
        "renderer-active", "MacType64.dll");
    result.renderer_evidence = evidence;
    const auto json = mactype::injector::to_json(result);
    constexpr std::string_view prefix = "\"rendererEvidence\":\"";
    const auto marker = json.find(prefix);
    if (json.size() > 1536U || marker == std::string::npos) {
        return false;
    }
    const auto first = marker + prefix.size();
    const auto last = json.find('"', first);
    return last != std::string::npos && last - first == sizeof(evidence) * 2U &&
           std::all_of(json.begin() + static_cast<std::ptrdiff_t>(first),
                       json.begin() + static_cast<std::ptrdiff_t>(last),
                       [](const char value) {
                           return (value >= '0' && value <= '9') ||
                                  (value >= 'a' && value <= 'f');
                       });
}

bool incompatible_process_mitigations_are_classified_before_injection() {
    using mactype::injector::HookCompatibility;
    using mactype::injector::HookCompatibilityEvidence;
    using mactype::injector::classify_hook_compatibility;
    using mactype::injector::hook_compatibility_code;

    const HookCompatibilityEvidence compatible{
        true, false, false,
        true, false, false, false,
        true, false,
    };
    const HookCompatibilityEvidence thread_opt_out{
        true, true, true,
        true, false, false, false,
        true, false,
    };
    const HookCompatibilityEvidence dynamic_code_blocked{
        true, true, false,
        true, false, false, false,
        true, false,
    };
    const HookCompatibilityEvidence microsoft_only{
        true, false, false,
        true, true, false, false,
        true, false,
    };
    const HookCompatibilityEvidence store_only{
        true, false, false,
        true, false, true, false,
        true, false,
    };
    const HookCompatibilityEvidence mitigation_opt_in{
        true, false, false,
        true, false, false, true,
        true, false,
    };
    const HookCompatibilityEvidence win32k_locked{
        true, false, false,
        true, false, false, false,
        true, true,
    };
    const HookCompatibilityEvidence unavailable_but_not_explicitly_blocked{
        false, false, false,
        true, false, false, false,
        false, false,
    };
    const HookCompatibilityEvidence partially_observed_signature_block{
        false, false, false,
        true, true, false, false,
        false, false,
    };

    return classify_hook_compatibility(compatible) == HookCompatibility::compatible &&
           classify_hook_compatibility(thread_opt_out) == HookCompatibility::compatible &&
           classify_hook_compatibility(dynamic_code_blocked) ==
               HookCompatibility::dynamic_code_prohibited &&
           hook_compatibility_code(HookCompatibility::dynamic_code_prohibited) ==
               "dynamic-code-policy-blocks-hooks" &&
           classify_hook_compatibility(microsoft_only) ==
               HookCompatibility::binary_signature_restricted &&
           classify_hook_compatibility(store_only) ==
               HookCompatibility::binary_signature_restricted &&
           classify_hook_compatibility(mitigation_opt_in) ==
               HookCompatibility::binary_signature_restricted &&
           hook_compatibility_code(HookCompatibility::binary_signature_restricted) ==
               "binary-signature-policy-blocks-module" &&
           classify_hook_compatibility(win32k_locked) ==
               HookCompatibility::win32k_lockdown &&
           hook_compatibility_code(HookCompatibility::win32k_lockdown) ==
               "win32k-lockdown-blocks-module" &&
           classify_hook_compatibility(unavailable_but_not_explicitly_blocked) ==
               HookCompatibility::compatible &&
           classify_hook_compatibility(partially_observed_signature_block) ==
               HookCompatibility::binary_signature_restricted;
}

bool a_stripped_injection_right_is_detected() {
    using mactype::injector::injection_rights_present;
    constexpr ACCESS_MASK complete =
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE;
    if (!injection_rights_present(complete)) {
        return false;
    }
    // Every right injection needs, one at a time. A kernel callback that
    // defends a process strips these while the open still succeeds.
    for (const ACCESS_MASK stripped :
         {ACCESS_MASK{PROCESS_CREATE_THREAD}, ACCESS_MASK{PROCESS_VM_OPERATION},
          ACCESS_MASK{PROCESS_VM_WRITE}}) {
        if (injection_rights_present(complete & ~stripped)) {
            return false;
        }
    }
    // The rights we merely read with are not enough on their own.
    return !injection_rights_present(0U) &&
           !injection_rights_present(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ);
}

bool process_lifecycle_flags_are_decoded_independently() {
    struct Case final {
        std::uint32_t flags;
        bool frozen;
        bool deleting;
    };
    constexpr std::array cases{
        Case{0x00U, false, false},
        Case{0x04U, false, true},
        Case{0x10U, true, false},
        Case{0x14U, true, true},
        Case{0x58U, true, false},
        Case{0x48U, false, false},
    };
    for (const auto& item : cases) {
        const auto lifecycle =
            mactype::injector::decode_process_lifecycle_flags(item.flags);
        if (lifecycle.frozen != item.frozen || lifecycle.deleting != item.deleting) {
            return false;
        }
    }
    return true;
}

bool current_process_lifecycle_is_queryable_and_active() {
    const auto lifecycle =
        mactype::injector::query_process_lifecycle(GetCurrentProcess());
    return lifecycle.has_value() && !lifecycle->frozen && !lifecycle->deleting;
}

bool completed_remote_execution_is_cross_checked_against_module_inventory() {
    using mactype::injector::ModuleInventoryEvidence;
    using mactype::injector::RemoteCompletion;
    using mactype::injector::RemoteInjectionEvidence;
    using mactype::injector::ThreadResultEvidence;
    using mactype::injector::adjudicate_remote_injection;

    const auto late_success = adjudicate_remote_injection(RemoteInjectionEvidence{
        RemoteCompletion::completed_after_deadline,
        ThreadResultEvidence::loaded,
        ModuleInventoryEvidence::loaded,
        true,
    });
    const auto definitive_failure = adjudicate_remote_injection(RemoteInjectionEvidence{
        RemoteCompletion::completed_on_time,
        ThreadResultEvidence::not_loaded,
        ModuleInventoryEvidence::not_loaded,
        true,
    });
    return late_success.status == mactype::injector::ResultStatus::injected &&
           late_success.code == "module-loaded-late" && late_success.cleanup_complete &&
           definitive_failure.status == mactype::injector::ResultStatus::failed &&
           definitive_failure.code == "module-load-failed" &&
           definitive_failure.cleanup_complete;
}

bool unverifiable_post_injection_state_fails_closed() {
    using mactype::injector::ModuleInventoryEvidence;
    using mactype::injector::RemoteCompletion;
    using mactype::injector::RemoteInjectionEvidence;
    using mactype::injector::ThreadResultEvidence;
    using mactype::injector::adjudicate_remote_injection;

    constexpr std::array evidence{
        RemoteInjectionEvidence{
            RemoteCompletion::completed_on_time,
            ThreadResultEvidence::unavailable,
            ModuleInventoryEvidence::loaded,
            true,
        },
        RemoteInjectionEvidence{
            RemoteCompletion::completed_on_time,
            ThreadResultEvidence::loaded,
            ModuleInventoryEvidence::unavailable,
            true,
        },
        RemoteInjectionEvidence{
            RemoteCompletion::grace_exhausted,
            ThreadResultEvidence::unavailable,
            ModuleInventoryEvidence::unavailable,
            false,
        },
        RemoteInjectionEvidence{
            RemoteCompletion::wait_failed,
            ThreadResultEvidence::unavailable,
            ModuleInventoryEvidence::unavailable,
            false,
        },
        RemoteInjectionEvidence{
            RemoteCompletion::completed_on_time,
            ThreadResultEvidence::loaded,
            ModuleInventoryEvidence::loaded,
            false,
        },
        RemoteInjectionEvidence{
            RemoteCompletion::completed_on_time,
            ThreadResultEvidence::loaded,
            ModuleInventoryEvidence::not_loaded,
            true,
        },
        RemoteInjectionEvidence{
            RemoteCompletion::completed_on_time,
            ThreadResultEvidence::not_loaded,
            ModuleInventoryEvidence::loaded,
            true,
        },
    };
    for (const auto& item : evidence) {
        const auto verdict = adjudicate_remote_injection(item);
        if (verdict.status == mactype::injector::ResultStatus::injected ||
            !verdict.code.ends_with("-cleanup-unknown") || verdict.cleanup_complete) {
            return false;
        }
    }
    return true;
}

bool fixed_module_identity_is_an_exact_normalized_full_path() {
    using InventoryFunction = mactype::injector::FixedModuleState (*)(
        HANDLE, const std::filesystem::path&) noexcept;
    static_assert(std::is_same_v<
                  decltype(&mactype::injector::fixed_module_state),
                  InventoryFunction>);
    using mactype::injector::module_paths_equal;
    return module_paths_equal(LR"(C:\Program Files\MacType\MacType64.dll)",
                              LR"(c:\PROGRAM FILES\MacType\.\MacType64.dll)") &&
           module_paths_equal(LR"(\\?\C:\Program Files\MacType\MacType64.dll)",
                              LR"(C:\Program Files\MacType\MacType64.dll)") &&
           !module_paths_equal(LR"(C:\Other\MacType64.dll)",
                               LR"(C:\Program Files\MacType\MacType64.dll)") &&
           !module_paths_equal(LR"(C:\Other\Program Files\MacType\MacType64.dll)",
                               LR"(C:\Program Files\MacType\MacType64.dll)");
}

bool module_presence_ignores_another_module_with_the_same_file_name() {
    using mactype::injector::FixedModuleState;
    using mactype::injector::fixed_module_presence;
    using mactype::injector::fixed_module_state;

    std::array<wchar_t, MAX_PATH> loaded{};
    const DWORD length = GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"), loaded.data(),
                                            static_cast<DWORD>(loaded.size()));
    if (length == 0U || length >= loaded.size()) {
        return false;
    }
    const std::filesystem::path elsewhere{LR"(C:\MacType\kernel32.dll)"};
    const HANDLE process = GetCurrentProcess();
    return fixed_module_state(process, elsewhere) == FixedModuleState::SameBasenameDifferentPath &&
           fixed_module_presence(process, elsewhere) == FixedModuleState::Absent &&
           fixed_module_presence(process, loaded.data()) == FixedModuleState::ExpectedModuleLoaded;
}

bool transient_inventory_failures_are_retried_only_within_the_bound() {
    using mactype::injector::inventory_failure_is_transient;
    using mactype::injector::inventory_retry_action;
    using mactype::injector::kInventoryRetryBudget;
    using mactype::injector::InventoryRetry;
    using std::chrono::milliseconds;
    constexpr milliseconds just_inside = kInventoryRetryBudget - milliseconds{1};
    return inventory_failure_is_transient(ERROR_PARTIAL_COPY) &&
           !inventory_failure_is_transient(ERROR_ACCESS_DENIED) &&
           !inventory_failure_is_transient(ERROR_SUCCESS) &&
           inventory_retry_action(ERROR_PARTIAL_COPY, milliseconds{0}, false) ==
               InventoryRetry::Retry &&
           inventory_retry_action(ERROR_PARTIAL_COPY, just_inside, false) ==
               InventoryRetry::Retry &&
           inventory_retry_action(ERROR_PARTIAL_COPY, kInventoryRetryBudget, false) ==
               InventoryRetry::GiveUp &&
           inventory_retry_action(ERROR_PARTIAL_COPY, milliseconds{0}, true) ==
               InventoryRetry::GiveUp &&
           inventory_retry_action(ERROR_ACCESS_DENIED, milliseconds{0}, false) ==
               InventoryRetry::GiveUp &&
           inventory_retry_action(ERROR_SUCCESS, milliseconds{0}, false) ==
               InventoryRetry::GiveUp;
}

bool stale_module_snapshots_are_retried_like_an_inconsistent_loader_list() {
    using mactype::injector::inventory_failure_is_transient;
    using mactype::injector::module_path_read_error;
    using mactype::injector::ModuleRelisting;
    return inventory_failure_is_transient(
               module_path_read_error(ERROR_INVALID_HANDLE, ModuleRelisting::NoLongerListed)) &&
           inventory_failure_is_transient(
               module_path_read_error(ERROR_MOD_NOT_FOUND, ModuleRelisting::LoaderListInFlux)) &&
           module_path_read_error(ERROR_INVALID_HANDLE, ModuleRelisting::StillListed) ==
               ERROR_INVALID_HANDLE &&
           module_path_read_error(ERROR_ACCESS_DENIED, ModuleRelisting::Unreadable) ==
               ERROR_ACCESS_DENIED &&
           module_path_read_error(ERROR_INSUFFICIENT_BUFFER, ModuleRelisting::StillListed) ==
               ERROR_INSUFFICIENT_BUFFER &&
           module_path_read_error(ERROR_PARTIAL_COPY, ModuleRelisting::StillListed) ==
               ERROR_PARTIAL_COPY;
}

}  // namespace

int wmain() {
    if (!valid_fixed_broker_request_is_accepted()) {
        std::cerr << "valid fixed broker request was rejected\n";
        return 1;
    }
    if (!arbitrary_runtime_selectors_are_rejected()) {
        std::cerr << "arbitrary DLL path was accepted\n";
        return 2;
    }
    if (!malformed_generation_is_rejected()) {
        std::cerr << "malformed generation ID was accepted\n";
        return 3;
    }
    if (!malformed_profile_digest_is_rejected()) {
        std::cerr << "malformed profile digest was accepted\n";
        return 11;
    }
    if (!helper_frames_match()) {
        std::cerr << "helper envelope violated the shared contract\n";
        return 19;
    }
    if (!structured_result_is_bounded()) {
        std::cerr << "structured result violated its public bound\n";
        return 4;
    }
    if (!renderer_evidence_is_emitted_as_one_fixed_hex_frame()) {
        std::cerr << "renderer evidence did not use the fixed hex frame\n";
        return 12;
    }
    if (!unknown_process_protection_is_rejected()) {
        std::cerr << "unknown process protection was allowed to inject\n";
        return 5;
    }
    if (!incompatible_process_mitigations_are_classified_before_injection()) {
        std::cerr << "incompatible process mitigations were not classified\n";
        return 10;
    }
    if (!malformed_or_missing_process_handle_is_rejected()) {
        std::cerr << "malformed or missing inherited process handle was accepted\n";
        return 6;
    }
    if (!a_stripped_injection_right_is_detected()) {
        std::cerr << "a handle missing an injection right was treated as usable\n";
        return 16;
    }
    if (!process_lifecycle_flags_are_decoded_independently()) {
        std::cerr << "process lifecycle flags were decoded incorrectly\n";
        return 14;
    }
    if (!current_process_lifecycle_is_queryable_and_active()) {
        std::cerr << "current process lifecycle was unavailable or inactive\n";
        return 15;
    }
    if (!completed_remote_execution_is_cross_checked_against_module_inventory()) {
        std::cerr << "completed remote execution was not cross-checked\n";
        return 7;
    }
    if (!unverifiable_post_injection_state_fails_closed()) {
        std::cerr << "unverifiable post-injection state did not fail closed\n";
        return 8;
    }
    if (!fixed_module_identity_is_an_exact_normalized_full_path()) {
        std::cerr << "fixed module identity accepted a basename or suffix match\n";
        return 9;
    }
    if (!module_presence_ignores_another_module_with_the_same_file_name()) {
        std::cerr << "a module at another path changed whether the fixed module is present\n";
        return 18;
    }
    if (!transient_inventory_failures_are_retried_only_within_the_bound()) {
        std::cerr << "transient module inventory failures were not retried within the bound\n";
        return 13;
    }
    if (!stale_module_snapshots_are_retried_like_an_inconsistent_loader_list()) {
        std::cerr << "a module that unloaded after the inventory snapshot was not retried\n";
        return 17;
    }
    return 0;
}
