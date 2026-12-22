# Tech debt audit: 115dkk/mactype_tauri

| | |
|---|---|
| Repository | 115dkk/mactype_tauri |
| Branch | `codex/alpha-plus-dll` |
| Commit | `5398804` (committed 2026-12-05) |
| Date | 2026-12-22 |
| Mode | CI (non-interactive; nothing committed; questions are under Open questions) |
| Scope | Whole repository. `docs/`, `doc/`, `evidence/`, `assets/` and generated files are cited only where they expose a code or build problem. |
| Baseline | None. No `TECH_DEBT_AUDIT.md` existed in the checkout, so every finding is `NEW`. |
| Architecture review | `ARCHITECTURE_AUDIT.md` (same run). Candidates are cited as `C1`…`C18`; nothing in its **Fine as is** section is recommended for splitting, merging or removal here. |
| Run shape | Four read-only explorers by area, then serial verification and merging by the main agent. |

## How to read the evidence

Each finding states how it was checked:

- **run**: a command was executed in this checkout and its output is the evidence.
- **read**: the reviewer read the cited lines; nothing was executed against the behaviour.
- **explorer**: reported by a read-only explorer and not re-read by the reviewer.

Checks that were run, and their results:

| Check | Result |
|---|---|
| `scripts/ci/Test-RendererStackFrames.ps1` | Pass. Largest first-party frame 4384 bytes (budget 16384); largest dependency frame 25616 (ceiling 32768). |
| `scripts/ci/Test-RendererAsan.ps1 -Architecture x64` | Pass. Win32 was not run. |
| `cargo clippy --workspace --all-targets --all-features -- -D warnings` in `service-runtime` | Pass. |
| `cargo test --workspace --all-targets --all-features` in `service-runtime` | Pass: 47 suites, 559 tests, 0 failed. |
| `cargo clippy --all-targets -- -D warnings`, `cargo test` in `control-center/src-tauri` | Pass: 308 passed, 8 ignored. |
| `pnpm lint`, `tsc -b`, `vite build`, `scripts/ci/Test-I18n.mjs`, `scripts/ci/Test-SettingsCoverage.mjs` | Pass. Vite warns about a 1,062.65 kB chunk. |
| `cargo audit` in `service-runtime` | Fail: 3 vulnerabilities. |
| `cargo audit` in `control-center/src-tauri` | Fail: 5 vulnerabilities, 16 warnings. |
| `pnpm audit` in `control-center` | 20 advisories, all in development dependencies; `pnpm audit --prod` is clean. |
| `python -m lizard` over `renderer`, `service-injector/src`, `preview-helper` | 1702 functions; 90 above cyclomatic complexity 15; 16 above 150 lines. |
| `tools/service-characterization/tests/Test-MatrixPlanContract.ps1` | Fails on a missing module import. |

Not run: `Test-OpenCoreCppcheck.ps1` (the pinned Cppcheck build was absent), `Test-RendererActivationContract.ps1`, `Test-RendererProfileContract.ps1`, the Playwright gallery, Win32 ASan, MSVC `/analyze`, `cargo machete`, `cargo deny`, `knip`, `madge`, `depcheck`, clippy pedantic. No coverage tool was run; statements about test reach come from the build files, which list what each test target compiles.

## Executive summary

57 findings: **3 High, 26 Medium, 28 Low**. All `NEW`.

1. **Unloading a GDI-only process does not wait for running hook bodies** (TD-01). `SafeUnload` waits for one of two lease counters; the other is waited for only inside the DirectWrite commit, which is skipped when DirectWrite never started. FreeType is then destroyed and the image freed. The documented contract says the leases are drained.
2. **A failed rollback is reported as an ordinary failure for three of four setup verbs** (TD-02). Install, upgrade and repair exit 1 where the documentation and the Control Center expect 3, so the user is not told the machine may be half-restored.
3. **About half of the renderer has no focused test, including its most-changed file** (TD-03). `renderer/directwrite.cpp` (4284 lines, 34 changes in six months) is compiled by no test target.
4. **Known-vulnerable Rust dependencies ship, and CI cannot notice** (TD-04, TD-05). `serde_json`, `url` and `cookie` have advisories that reach Windows targets; no workflow scans advisories.
5. **Development and CI behaviour is compiled into the release Control Center** (TD-06, TD-07). An environment variable makes "apply profile" report success without touching the machine, and the preview helper is looked up along a development search path.
6. **The host and the setup broker read the same registry value differently** (TD-09), so the 신식 서비스 can refuse to start on a machine the setup broker considers normal.
7. **Three cross-process text contracts are maintained by hand on both sides with no shared fixture** (TD-13, TD-14, TD-15): the fixed-helper envelope, the installer result, and the Control Center IPC types.
8. **About 1,600 lines of unreachable injection code keep a third-party dependency in the build** (TD-11), with more dead conditional branches and orphan files around it (TD-31 to TD-34).
9. **The Control Center has no unit-test runner** (TD-23); pure logic is tested through a 3440-line browser suite that changed 120 times in six months (TD-24), and the gallery's fake backend has drifted from the Rust rules (TD-26).
10. **Three Event codes reach the user untranslated and undocumented** (TD-12).

Quality gates are otherwise in good shape: every lint, type, unit and focused sanitizer gate that was run passed, comments are clean of task markers and narration, and no hardcoded secret or string-built shell command was found.

## Architectural mental model

MacType changes how Windows draws text by loading a renderer DLL into other programs. This fork wraps that renderer in a managed product with five parts.

**The renderer** (`renderer/`, built from `gdipp.vcxproj` as `MacType.Core.dll`, x86 and x64) is C++ that Detours-hooks GDI, Direct2D and DirectWrite entry points and draws glyphs with a pinned FreeType. It is inherited code with a new skeleton laid over it: HookCoordinator owns admission and capability state, ProfileRuntime publishes an immutable RendererPolicySnapshot, FontSubstitutionSnapshot feeds GDI and DirectWrite, RendererUnloadLifecycle owns the self-reference and one provider-drain transaction, and two providers (DirectWrite alias collection, Unity font hook) have their own start and transactional stop. The new skeleton is small, deep and tested; the inherited body (`ft.cpp`, `override.cpp`, `settings.cpp`, `hook.cpp`, `expfunc.cpp`) and the large provider files (`directwrite.cpp`, `unity_font_hook.cpp`) are not reached by any focused test.

**The 신식 서비스** (`service-runtime/`, four Rust crates) is a LocalSystem host that observes process starts (ETW or WMI), validates each target (ProcessTargetValidator), and asks a **fixed helper** (`service-injector/`, `mactype-injector32/64`) to load the renderer and return RendererActivationEvidence. `contract` holds wire and layout rules with no dependencies, `platform` holds every `unsafe` Win32 call, `host` is the orchestrator, `setup` is the elevated broker that installs, upgrades, repairs and removes protected runtime generations with journals and rollback.

**The Control Center** (`control-center/`) is a Tauri 2 app: a React 19 frontend with four Skins over shared page models, and a Rust backend that edits profiles, drives the setup broker, reads health and Events, and runs an x86 **preview helper** (`preview-helper/`). A browser gallery adapter stands in for the backend so Playwright can photograph every view.

**Build and proof** (`.github/`, `scripts/ci/`, `tools/service-probe/`, `installer/`): MSBuild and CMake for native code, cargo for Rust, Vite for the frontend, Inno Setup for the installer, and a large set of PowerShell policy gates that pin workflow shape, stack frames, sanitizer runs and contract drift.

Trust runs in one direction: Control Center (user) → setup broker (elevated, fixed verbs) → protected runtime directory → host (LocalSystem) → fixed helper → target process. Each hop is a text or file contract. The debt concentrates in two places: the hand-maintained contracts between hops, and the inherited renderer body under the new skeleton.

The `README.md` describes none of this. It is the upstream project's README (see TD-49).

## Findings

Severity: Critical, High, Medium, Low. Effort: S (under a day), M (days), L (weeks). All statuses are `NEW`.

### Security, lifetime and trust points

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-01 | NEW | Security (lifetime) | `renderer/expfunc.cpp:191-240`; `renderer/unload_lifecycle.cpp:103-112`; `renderer/directwrite.cpp:2856-2858`, `:3775-3778`; `renderer/hook.cpp:193-199`, `:751` | High | S | Every Detours hook body leases `HCounter`; `SafeUnload` waits only for `CThreadCounter`. The single `HCounter::wait` on that path is inside the DirectWrite commit, which the drain transaction skips when DirectWrite is `dormant` (`IsRunAsUser() && bEnableDW` false). In that case `SafeUnload` destroys FreeType and frees the image with no wait for GDI hook bodies. `docs/renderer-activation-architecture.md:84-88` and `CONTEXT.md:71` say the leases are drained. *read; not reproduced at runtime.* | Wait for `HCounter` in `SafeUnload` itself, after detach and before `CompleteStop`, on every path; return `ERROR_BUSY` through the existing retry route on timeout. See Top 5. Structural fix: C1. |
| TD-06 | NEW | Security | `control-center/src-tauri/src/preview/helper.rs:24-46` | Medium | S | The release build resolves the preview helper from environment variable `MACTYPE_PREVIEW_HELPER`, and, if the adjacent file is missing, from `build/preview-helper/Release/mactype-preview32.exe` under **every ancestor** of the executable. For an install under `Program Files` that includes the drive root, where ordinary users can usually create directories. *read.* | Compile the override and the ancestor walk only under `cfg(debug_assertions)`; in release accept only the file beside the executable. |
| TD-07 | NEW | Security / config | `control-center/src-tauri/src/execution.rs:385-391`, `:494`, `:589`; `app.rs:138-154`; `lib.rs:101-108`; `profile/commands.rs:296`; `preview/commands.rs:70`; `desktop_shell.rs:75` | Medium | M | CI smoke behaviour ships. With `MACTYPE_CI_SMOKE_FILE` set, "apply profile" returns success without calling `designate_run_profile`, and four `ci_*` commands are registered in the production command handler. The variable is read at eleven sites. *read.* | Put the smoke paths behind a Cargo feature, as `service-runtime` does with `ci-test-adapter` (which `.github/scripts/Build-ServiceRuntime.ps1:58-62` leaves out of shipped builds), and build only the CI bundle with it. |
| TD-08 | NEW | Security (native) | `run.cpp:89-127` | Medium | S | `isX64PE` reads the DOS header, seeks to `e_lfanew` and reads the NT headers without checking the bytes read, the offset, or either signature. A short or hostile file makes the architecture decision from uninitialised stack bytes. *read.* | Check both read lengths, `e_magic` and `Signature`, and bound `e_lfanew` by the file size; treat any failure as "not a PE". |
| TD-09 | NEW | Contract | `service-runtime/host/src/windows_startup_safety/appinit.rs:53-61`; `service-runtime/setup/src/windows/appinit.rs:52-67`; `service-runtime/contract/src/appinit.rs:24-26`; `service-runtime/platform/src/registry.rs:187-250` | Medium | S | The registry reader returns the stored units as they are. The contract parser rejects a value whose last unit is not NUL. Setup appends the NUL and applies a 64 KiB cap first; the host does neither. With AppInit enabled and `AppInit_DLLs` stored without a terminator, the host fails startup with `appinit-inspection-failed` while setup evaluates the same value normally. *read; not reproduced.* | Move the terminator normalisation and the cap into `appinit_mactype_conflict` (or one shared reader both call) and add a contract test with unterminated units. |
| TD-10 | NEW | Resource | `renderer/hookCounter.h:18-23`; `renderer/hook.cpp:304`; `renderer/directwrite.cpp:3777` | Medium | S | `HCounter::wait(n)` loops `n` times over a 1 ms sleep, and callers pass milliseconds. A sleep of 1 ms lasts one scheduler tick, so a held lease turns "3000 ms" into as much as roughly 47 s at the default 15.6 ms tick. `hook.cpp:304` runs inside DllMain detach, under the loader lock. *reasoned from the code; not measured.* | Wait against a `GetTickCount64` deadline. |

### Contracts and types

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-02 | NEW | Contract | `service-runtime/setup/src/windows/broker/service.rs:87`, `:130`, `:184`, `:188`, `:191`, `:286-293`; `service-runtime/setup/src/main.rs:11-17`; `control-center/src-tauri/src/machine_integration/open_service/broker/setup.rs:192-202`; `docs/service-maintenance.md:13` | High | S | When install, upgrade or repair fails **and** restoring the caller's state fails, the broker returns `SetupError::Runtime`, which exits 1. The documentation assigns exit 3 to that outcome and the Control Center sets `RollbackOutcome::Failed` only on 3. Only bootstrap (`installer/transaction.rs:142`) returns `RollbackFailed`. *read.* | Return `SetupError::RollbackFailed` from `combine_operation_and_restore_error`. See Top 5. Structural fix: C8. |
| TD-13 | NEW | Contract | `service-injector/src/result.cpp:61-102`; `service-runtime/host/src/helper_broker.rs:23-24`, `:242-357`, `:382-456`; `service-injector/include/operation_deadline.h:11`; `service-runtime/host/tests/helper_broker.rs`; `service-injector/tests/contract_tests.cpp:195-197` | Medium | M | The fixed-helper envelope is concatenated by hand (no escaping of `code`, `generationId`, `module`) and re-parsed by hand; the byte bound (1536), the exit mapping and the policy-bearing code strings are stated on both sides; no frame is shared between the C++ and Rust tests. `docs/renderer-activation-architecture.md` lists "C++ golden frames are accepted by the Rust parser" as required verification. *read.* | Add shared golden frames that the C++ test emits and the Rust test parses; draw codes, exit mapping and bound from one table. C12. |
| TD-14 | NEW | Contract | `installer/mactype-control-center.iss:442-451`, `:560`; `service-runtime/setup/src/windows/installer/output.rs:3-56` | Medium | M | The installer decides its messages by substring tests (`Pos('"ok":true', S)`, `'"reason":"legacy-tray-mode"'`) against JSON that Rust builds with `format!`; the payload count is the literal `7`. A change in spacing or key order changes installer behaviour silently. *read.* | State the outcome and reason tokens and the payload list once and gate both sides against them. C13. |
| TD-15 | NEW | Type | `control-center/src/app/runtimeAdapters/tauriRuntimeAdapter.ts` (each `invoke<T>`); `control-center/src/app/model.ts`; `control-center/src/app/runtimeAdapter.ts:29-109` | Medium | M | About 70 backend operations return values through unchecked `invoke<T>` casts to types hand-mirrored from Rust serde structs. The settings have a generator and a drift gate; the IPC payloads have neither. *read for the adapter; the count of mirrored types (about 30) is explorer.* | Emit the payload types from the Rust definitions, or add a contract test that serialises each Rust payload and checks it against a committed fixture the TypeScript side also loads. |
| TD-16 | NEW | Contract | `control-center/src-tauri/src/profile/mutation/validated_input.rs:96`, `:167-174`; `control-center/src/features/profiles/IndividualSettings.tsx:22`; `control-center/src/features/profiles/AdvancedSettings.tsx:70-71` | Medium | M | Structured settings are validated twice by hand and already differ: the editor limits shadow offsets to −128..128, the Rust validation bounds only alpha and colour. *read.* | Describe structured settings in `shared/settings-schema.json` and generate both sides. C17. Until then, add the offset bound to `render_shadow`. |
| TD-37 | NEW | Type | `service-runtime/host/src/injection_orchestrator.rs:512`; `service-runtime/host/src/runtime/lifecycle.rs:17-22`; `service-runtime/host/src/windows_helper_launcher.rs:48-53` | Low | S | Untyped values carry decisions: `matches!(change.event_type, 2 \| 4 \| 6 \| 11)` on a raw `u32`; clean stop versus failure chosen by matching an error's code string; the helper launch cause carried as `io::ErrorKind`, so a real OS timeout is indistinguishable from the launcher's own. *read for the first two; third is explorer.* | An enum for session changes; a three-way result from `RuntimeInitializer::initialize`; a typed cause in `HelperLaunchError`. |
| TD-57 | NEW | Type | `control-center/src/app/executionViewModel.ts:125`, `:127`, `:128`, `:248` (19 sites in `control-center/src`) | Low | S | `as MessageKey` casts build catalog keys from strings, so a missing key is found at runtime, not by `tsc`. *run (grep).* | Build keys from typed maps (`Record<State, MessageKey>`) so the compiler checks each one. |

### Dependencies and configuration

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-04 | NEW | Dependency | `service-runtime/Cargo.lock` (`serde_json 1.0.150`); `control-center/src-tauri/Cargo.lock` (`serde_json 1.0.150`, `url 2.5.8`, `cookie 0.18.1`, `tokio 1.52.3`) | Medium | S | `cargo audit` reports RUSTSEC-2026-0649, -0650, -0659 (`serde_json`, fixed in 1.0.157), RUSTSEC-2026-0592 (`url`, fixed in 2.5.9), RUSTSEC-2026-0594 (`cookie`, fixed in 0.18.3) and an unsoundness warning for `tokio` (RUSTSEC-2026-0386). `cargo tree --target x86_64-pc-windows-msvc -i` shows all four on the Windows target. The host parses helper output as `serde_json::Value` (`helper_broker.rs:242`), bounded to 1536 bytes. *run.* | `cargo update -p serde_json -p url -p cookie` in both workspaces, then rerun the audit. |
| TD-05 | NEW | Dependency | `.github/workflows/lint.yml:62`; `.github/workflows/build.yml:465`; `scripts/ci/Test-RustAdvisoryScope.ps1:19-31` | Medium | S | No workflow scans advisories. The one advisory script asserts that the single documented `glib` exception is still shaped as recorded; it does not look for new advisories, so TD-04 passes every gate. There is no `.github/dependabot.yml`. *run (grep) and read.* | Add `cargo audit` (ignoring RUSTSEC-2024-0429 while its exception stands) for both workspaces and `pnpm audit --prod` to the lint workflow. |
| TD-30 | NEW | Dependency | `control-center/package.json` (`vite`, `eslint`, `typescript-eslint`, `@vitejs/plugin-react`) | Low | S | `pnpm audit` lists 20 advisories (2 critical, 8 high) in `vite`, `cross-spawn`, `brace-expansion`, `minimatch`, `semver`, `source-map-js`. All are development dependencies; `--prod` is clean. `vite preview` serves the gallery in CI. *run.* | Raise `vite` to 6.4.6 or later and refresh the ESLint toolchain. |
| TD-52 | NEW | Config | `renderer/override.cpp:100-114`; `renderer/settings.cpp:1283`, `:1307`, `:1324`, `:1432`; `control-center/src-tauri/src/lib.rs:20`; `control-center/src-tauri/src/preview/helper.rs:25` | Low | S | `MACTYPE_FORCE_LOAD`, `MACTYPE_FORCE_EXCLUDE`, `MACTYPE_DIRECTWRITE_DIAGNOSTICS`, `MACTYPE_HOME` and `MACTYPE_PREVIEW_HELPER` change product behaviour and appear in no document (`docs/`, `README.md`, `CONTEXT.md`, `CLAUDE.md`). `MACTYPE_HOME` overrides the installation root in release builds. *run (grep).* | List them in one document with their effect and audience; decide per variable whether it belongs in a release build (see TD-06). |
| TD-53 | NEW | Config | `control-center/src/skins/classic/ClassicDiagnostics.tsx:41`; `console/ConsoleDiagnostics.tsx:49`; `console/ConsoleOverview.tsx:41`; `cupertino/CupertinoDiagnostics.tsx:48`; `fluent/FluentDiagnostics.tsx:50` | Low | S | The version shown to the user is the literal `0.1.0` in five files, separate from `package.json:4`, `tauri.conf.json:4` and `Cargo.toml:3`. *read.* | Read the version once (Tauri's app version, or a build-time constant) in the diagnostics page model. C15. |

### Error handling and observability

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-12 | NEW | Observability | `service-runtime/host/src/event_log.rs:258` (`service-start-skipped`); `service-runtime/setup/src/event_log.rs:67` (`service-configuration-repaired`); `control-center/src-tauri/src/diagnostics/panic_log.rs:79` (`session-ending`); `docs/event-log-policy.md:30-48`; `control-center/src/i18n/en.json` | Medium | S | Three Event codes have no row in the policy table, which says a new code needs one, and no `event.<code>` message in the catalogs, so the Event view shows the raw code. Nothing checks code literals against the table or the catalogs. *run (grep).* | Add the rows and the keys in all ten catalogs; add a gate that collects Event code literals from the Rust sources and fails on a missing key. |
| TD-17 | NEW | Error handling | `control-center/src-tauri/src/` (486 `Result<_, String>`, 207 `map_err(…to_string())`); `control-center/src-tauri/src/execution.rs:382`; `control-center/src/app/operationError.ts:3-12` | Medium | L | Backend errors are flattened to strings at the point of failure; the frontend recovers meaning by matching seven string prefixes. `"MacType installation was not found"` is written eight times. Unrelated failures arrive in one shape. *run (grep) and read.* | One serialisable command-error enum with a `code`; convert module by module, starting with `installation_root()` callers. Not a rewrite: each command changes its return type alone. |
| TD-35 | NEW | Observability | `service-runtime/setup/src/event_log.rs:32-35` | Low | S | The Event's `stage` parameter is cut from the error's display text with `split_once(':')`. `CleanupUnknown` and `RollbackFailed` both display as "machine cleanup state is unknown", so the Event cannot tell them apart. *read.* | Give `SetupError` a method that returns a fixed stage token per variant. |
| TD-36 | NEW | Error handling | `service-runtime/host/src/` (15 definitions of `fn service_error` or `fn os_error`, 45 `StructuredServiceError {` literals), for example `etw_observer.rs:116-120`, `windows_process.rs:395-399`, `windows_startup_safety/appinit.rs:70` | Low | S | The same three-line constructor is defined per file with three different signatures. *run (grep).* | One constructor on `StructuredServiceError` in the contract crate; delete the local helpers. |

### Tests

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-03 | NEW | Test debt | `tools/service-probe/CMakeLists.txt:333-357`; `renderer/directwrite.cpp` (4284 lines), `ft.cpp` (3141), `settings.cpp` (2176), `unity_font_hook.cpp` (1550), `directwrite_alias.cpp` (1529), `override.cpp` (1339), `fteng.cpp` (1215), `hook.cpp` (880), `directwrite_fallback.cpp` (852), `child_process_relay.cpp` (831) | High | L | None of these files is compiled by a focused test target. Together they are about half of the renderer's lines and include its most-changed file and both provider lifecycles (stop, abort, commit). The mandatory ASan lane therefore instruments only the other half. *read (build file).* | Do not try to cover the files whole. Extract the three pieces the architecture review names (C1 lease drain, C2 stop phase, C3 system-font answer and slot table) and test those; each lands in an existing target. |
| TD-21 | NEW | Test debt / excess | `service-runtime/setup/src/runtime_installer.rs:62-141`, `:205-221`; `service-runtime/setup/src/runtime_installer/activation_transaction.rs:115-156`; `service-runtime/setup/tests/runtime_installer_*.rs` | Medium | M | Three public entry points have no production caller (`deploy_with_health_check`: 69 test call sites; `remove_receipted_installation`: 5; `repair_with_health_check`: 1). The in-transaction rollback they exercise never runs in production, where `defer_external_rollback` is always true. The deferred path that ships has 14 test call sites, and the verbs that sequence it (`broker/service.rs:71-197`) have no test below the real-SCM script. *run (grep).* | Move the tests to the entry points production uses and delete the unused wrappers and the `false` branch. C8. |
| TD-23 | NEW | Test debt | `control-center/package.json` (scripts); `tests/frontend-gallery/gallery.spec.ts:169`, `:191`, `:232`, `:268`, `:396`, `:408`; `control-center/src/app/executionViewModel.ts` (645 lines) | Medium | S | The frontend has no unit-test runner. Pure-logic tests live in the Playwright suite and run once per viewport project against a built bundle. *read.* | Add a unit script (Node 24's built-in runner is enough) and move the pure tests. C14. |
| TD-24 | NEW | Test debt | `tests/frontend-gallery/gallery.spec.ts` (3440 lines; 120 changes in six months) | Medium | M | One file holds every browser test. It is the most-changed file in the repository. Duplicated classic-only tests are reported at `:802-830` against `:832-855`, and `:1955-1994` against `:2020-2057`. *size and churn: run; duplicates: explorer.* | Split by view id (`files`, `profiles`, `execution`, …) into spec files that share fixtures; remove the duplicates while splitting. |
| TD-25 | NEW | Test debt | `.gitignore:4`; `tools/service-characterization/Run-Matrix.ps1:44-46`; `tools/service-characterization/tests/Test-*Contract.ps1`; `docs/mactray-service-characterization.md:204-209` | Medium | S | The rule `lib/` in `.gitignore` swallows `tools/service-characterization/lib/`, so the three modules the scripts import are not in the repository. `Test-MatrixPlanContract.ps1` fails at the import. No workflow runs these tests, which is why nobody noticed. *run.* | Add a `!tools/service-characterization/lib/` exception and commit the modules, or delete the tool and its document section. |
| TD-26 | NEW | Test debt | `control-center/src/app/runtimeAdapters/browserGalleryAdapter.ts:273-275`, `:285-299`; `control-center/src-tauri/src/diagnostics.rs:256-281`, `:292-309` | Medium | S | The gallery's fake backend has drifted from the Rust rules it imitates. Recent activity: the fake keeps `info`/`notice` outside `setup`; Rust keeps only Profile, Service, Tray and Preview areas, at most eight. Event summary: the fake counts all Events; Rust counts seven days. The gallery is the product's visual gate. *read.* | Fix both, then pin each rule family with shared vectors as `shared/service-capability-cases.json` already does. C16. |
| TD-45 | NEW | Test debt | `scripts/ci/Test-SettingsCoverage.mjs:31`, `:77-82` | Low | S | The gate hard-codes the count 42 and checks the renderer's hand-written settings parser by regular expression. *explorer; the gate itself was run and passes.* | Derive the count from the schema; C17 removes the hard-coded number. |
| TD-54 | NEW | Test debt | `tools/service-probe/tests/` (22 files define `Require`); `tools/service-probe/tests/bold_substitution_probe.cpp` (2133 lines) | Low | S | Each test file defines its own assertion helper; the bold probe re-implements helpers that `service-probe-common` already has. *count: run (grep); re-implementation: explorer.* | One test-support header. |

### Architectural decay, dead code and excess

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-11 | NEW | Dead code | `renderer/supinfo.h:47-266`; `renderer/expfunc.cpp:276-1662`; `renderer/hook.cpp:46`, `:706`; `.github/scripts/Build-OpenCore.ps1:17`, `:69`, `:144-148` | Medium | M | The legacy shellcode child-injection chain (`_CreateProcessAorW`, `GdippInjectDLL`, `GdippEnvironment`, `opcode_data`, `K32GetProcAddress*`) has no caller in source, and neither built DLL contains its `MACTYPE_X64ADDR` string, so the linker already discards it. It is about 1,600 lines that write code into another process, it is the only user of the wow64ext dependency apart from one `InitWow64ext()` call, and it is the only production caller of `PeExportView`. `CLAUDE.md` says obsolete first-party source is proved used or deleted. *run (grep and a string search of both DLLs).* | Delete the chain and `InitWow64ext()`, and drop wow64ext from the open-core build. What happens to `PeExportView` is an Open question. |
| TD-18 | NEW | Decay | `renderer/directwrite.cpp:1240-1476` (14 identical creation hooks); `:3874-4284` (draw hooks; the same matrix nudge 13 times); `:2439-2531` (two entry hooks); `:3221-3581` (seven system-font hooks); `:1803-2198` (slot registry unrolled four ways) | Medium | M | Five clone families in the most-changed renderer file. Every fix must be repeated by hand across interface versions. *read for the system-font hooks and the registry; the other counts are explorer.* | One function template per family, parameterised by the interface type; the system-font family and the registry as in C3. |
| TD-19 | NEW | Decay | `renderer/unity_font_catalog.cpp:37-148`, `:531-583`; `renderer/unity_font_hook_core.cpp:25-37`, `:821-990`; `renderer/sfnt_names.cpp:87-155`; `renderer/directwrite_virtual_font.cpp:544-620`, `:713-765` | Medium | M | Parsing of untrusted font files (collection header, table directory, `name`, `fvar`) is written three times with different limits (256 faces in one, 4096 in another). Two files also carry forwarders that only call `big_endian::Read16/32`. *read.* | One bounds-checked SFNT view. C4. |
| TD-20 | NEW | Decay | `tools/service-probe/CMakeLists.txt:333-357`, `:372`, `:375` | Medium | S | 38 targets are declared with no shared function; a new renderer test must be added to three hand-kept lists (unit tests, warnings-as-errors, manifest) or it silently misses ASan and CTest. The file changed 32 times in six months. *read.* | One CMake function that declares a renderer test and appends it to the lists. |
| TD-22 | NEW | Decay | `service-runtime/contract/src/paths.rs:38-54`; `service-runtime/setup/src/runtime_installer/uninstall.rs:95-106`; literal uses of `"mactype-service.exe"` (15), `"health.json"` (6), `"profile.ini"` (6) across `host/src` and `setup/src` | Medium | M | Fixed names of the protected layout are joined as string literals outside `MachinePaths`, and the uninstall allow-list re-lists the root by hand. A new root file that is not added to that list blocks uninstall. *run (grep) and read.* | `MachinePaths` owns every name and the root entry list. C10. |
| TD-27 | NEW | Decay | `control-center/src/skins/classic/ClassicExecution.tsx:31-56`; `control-center/src/features/execution/ExecutionParts.tsx:81-111`; `control-center/src/styles/skins/cupertino.css:194`; `control-center/src/skins/cupertino/CupertinoExecution.tsx:76`; `control-center/src/skins/console/ConsoleOverview.tsx:35-37` | Medium | S | Classic carries a verbatim copy of the shared summary notice. Cupertino hides the shared notice with CSS and renders its own without `data-kind` or the prominence attribute, so every notice there looks the same. Console has a third copy of the actions map without the migration trigger. *read.* | Render the shared body in all four shells and style it per Skin. C15. |
| TD-28 | NEW | Decay | `control-center/src/app/executionViewModel.ts:144-148`, `:205-209`, `:505-509`; `control-center/src/features/profiles/useProfileDocument.ts:310-314`, `:379-381` | Medium | S | The "profile differs from the running one" rule is written four times and "can the service start" twice, across the projection and one page model that reads raw service flags. *read.* | One function in ExecutionViewModel for each; the page model asks the projection. C14. |
| TD-29 | NEW | Decay | `renderer/ft.cpp:1734` (`ForEachGetGlyphFT`, complexity 113, 423 lines); `renderer/override.cpp:743` (`IMPL_ExtTextOutW`, 93, 356); `preview-helper/preview_runtime.cpp:633` (`apply_native_request`, 90, 295); `renderer/unity_font_hook_core.cpp:821` (`ParseSfntNamedInstanceIndex`, 73); `renderer/unity_font_hook.cpp:927` (`AttachUnityRenderer`, 71); `renderer/ft.cpp:2222` (`ForEachGetGlyphGGO`, 70) | Medium | M | 90 native functions exceed cyclomatic complexity 15 and 16 exceed 150 lines. The two glyph loops and the `ExtTextOutW` hook are the render hot path and sit in files with no focused test (TD-03). *run (lizard).* | No rewrite. Take the three with a candidate first: C4 for the SFNT parser, C7 for the attach function, C18 for the preview request. For the glyph loops, extract only pure sub-steps that can be tested without a device context. |
| TD-31 | NEW | Dead code | `renderer/easyhook.h`; `renderer/hook.cpp:309-409`, `:522-549`, `:596-628`; `renderer/expfunc.cpp:128-143`; `renderer/directwrite.cpp:119-123`; `renderer/unload_resources.cpp:12`, `:37`; `renderer/ft.cpp:3076` | Low | S | Branches under `EASYHOOK`, `INFINALITY` and the `#else` of `USE_DETOURS` cannot compile in: all four configurations in `gdipp.vcxproj:117-240` define `USE_DETOURS` and nothing defines the others. *run (grep).* | Delete the branches and `easyhook.h`. |
| TD-32 | NEW | Dead code | `renderer/directwrite.cpp:1478` (`hookD2D1`), `:2282` (`TriggerHook`); `renderer/hook.cpp:631` (`hDelayHook`); `renderer/expfunc.cpp:145` (`GetSelfModuleHandle`); `renderer/gdiPlusFlat2.cpp:15`; `renderer/hooklist.h:315-324` | Low | S | Symbols with no reference beyond their definition; the GDI+ loader's only hook entry is commented out, yet its header is still included by three files and pulls in a 746-line types header. *run (grep).* | Delete them. Whether `HookCapability::gdiPlus` stays as a reserved evidence slot is an Open question. |
| TD-33 | NEW | Dead code | `control-center/src-tauri/src/execution.rs:519` with `lib.rs:74` (`activate_system_injection`); `control-center/src/app/model.ts:17` (`DiagnosticEntry`); `control-center/src/features/events/useEventLog.ts:21` (`useRecentActivity`) | Low | S | A registered backend command, a type and a hook with no caller. *run (grep).* | Delete them. |
| TD-34 | NEW | Dead files | `Makefile`; `Makefile.vc2005`; `build.vc2005.bat`; `makelib.cmd`; `gdipp.icproj`; `optimize/` (17 files, including `Debug/BuildLog.htm`); `renderer/stdint.h`; `renderer/resource.h` (the resource script includes `renderer/resource` at `renderer/gdidll.rc:5`); `tools/unity-symbol-probe/` | Low | S | Build files for toolchains the project no longer uses, committed build logs, and headers nothing includes. *run (grep for references).* | Delete them. |
| TD-38 | NEW | Excess (speculative generality) | `renderer/unload_providers.cpp:9-21`, `:33-45`; `renderer/directwrite.h:44`; `renderer/unity_font_hook.h:8`; `renderer/unload_lifecycle.h:11` | Low | S | Three enums with the same three values, and two switch statements that map each value to itself. Deleting the two provider enums removes both switches and moves no complexity. *read.* | Both providers return `UnloadProviderPreparation`. C2. |
| TD-39 | NEW | Excess (speculative generality) | `service-runtime/host/src/injection_orchestrator.rs:81-194`, `:127`, `:157`; `service-runtime/host/src/orchestration_runtime.rs:70`, `:172`; `service-runtime/host/src/runtime.rs:65` with `runtime/lifecycle.rs:229` | Low | M | Constructors that only tests call (`InjectionOrchestrator::new`, `with_retry_policy`, `ProcessTargetValidator::new`) sit beside the one production uses; four `too_many_arguments` allowances mark where three policies travel separately. `RuntimeHealthReporter` has one implementation and no test double. *allowances and the trait: run (grep); constructor use counts: explorer.* | Pass `ProcessAdmissionPolicies` as one value and keep one constructor per type (C9). Replace `RuntimeHealthReporter` with its concrete type unless a second adapter is planned. |
| TD-40 | NEW | Decay | `renderer/dll.cpp:12-48` and `renderer/unity_font_hook_core.cpp:348-372` (`IsReadableProtection`, `CheckedAdd`); PE header readers at `run.cpp:89`, `preview-helper/installation_check.cpp:24-35`, `renderer/unity_font_hook_core.cpp:547`, `tools/service-probe/browser_launch_gate.cpp` | Low | M | Memory-protection predicates and checked addition are duplicated between two renderer files, and PE headers are read by hand in four more places with different care (see TD-08). The renderer and Rust `image_subsystem` pair is a documented two-trust-point contract and is not part of this finding. *read for the first pair and `run.cpp`; the rest explorer.* | Share the two predicates in one renderer header; fix `run.cpp` as in TD-08. |
| TD-56 | NEW | Decay | `renderer/unity_font_hook.cpp:70-126`, `:514-925`, `:927-1195`, `:1512-1536`; `:31` with `renderer/hook.cpp:418` | Low | M | Nine Unity targets are enumerated in four parallel places, and four hot paths read the process flag `g_bHookEnabled` as a second admission signal beside the provider's own state. *read for the structure; the per-site counts are explorer.* | One target table; replace the flag with provider state. C7. |

### Consistency

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-41 | NEW | Consistency | `service-injector/src/injector.cpp:82-120`; `renderer/child_process_relay.cpp:186-212`; `shared/hook_compatibility.h` | Low | S | The process-mitigation query is written twice and differs: the relay masks each flag with its `…Known` bit, the helper does not. Both feed the same shared classification. *read.* | Put the query beside the classification in the shared header, or write at each site why the masks differ. |
| TD-42 | NEW | Consistency | `renderer/hook.cpp:53`, `:417`, `:646-647`, `:34-35`; `renderer/common.h:84-85`; `renderer/settings.h:960`; `renderer/expfunc.cpp:174` | Low | S | Two globals (`g_dllInstance`, `g_hinstDLL`) hold the same module handle and are read through different routes; `hook.cpp` re-declares two functions that `directwrite.h` already declares; the demand-hook declaration carries a default argument in one header and not in another (last point explorer). | One global behind `GetDLLInstance()`; include the header instead of re-declaring. |
| TD-43 | NEW | Consistency | `scripts/generate-settings.mjs`; `scripts/generate-native-preview-contract.mjs`; `scripts/generate-renderer-activation-contract.mjs:10`, `:725` | Low | S | Two generators have a `--check` mode; two are checked by regenerating and diffing, and rewrite three generated files with line-ending-only changes that `CLAUDE.md` tells every session to revert by hand. *explorer for the missing `--check`; the line-ending chore is in `CLAUDE.md`.* | Give all four a `--check` mode and have the writers skip a file whose content is unchanged after normalising line endings. |
| TD-44 | NEW | Consistency | `service-runtime/host/src/file_health.rs:14`; `host/src/named_pipe.rs:13`, `:24`; `setup/src/runtime_installer/uninstall.rs:17`; `setup/src/windows/scm/lifecycle.rs:26`; `setup/src/windows/scm/health.rs:40` | Low | S | The health-v1 size bound is declared six times under four names and two bare literals. *run (grep).* | One constant in the contract health module. C11. |
| TD-55 | NEW | Consistency | `renderer/hook.cpp:91-103`, `:139-152`; `renderer/directwrite.cpp:74-114`; `renderer/unity_font_hook.cpp:195-207` | Low | S | Six private wrappers around HookCoordinator's begin/complete pair; two report a null target differently (`interfaceUnsupported` with `ERROR_PROC_NOT_FOUND` against `moduleMissing` with `ERROR_MOD_NOT_FOUND`), so the same condition produces different capability evidence. *read.* | One publish entry on HookCoordinator. C5. |

### Performance and resources

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-46 | NEW | Performance | `control-center/src/app/runtimeAdapter.ts` (static import of both adapters); `control-center/dist/assets/index-*.js` | Low | S | The frontend is one 1,062.65 kB chunk (Vite's limit warning is 500 kB), and it contains the gallery adapter with its fault fixtures (`profile-delete-fail` appears in the built file). *run (vite build and a string search).* | Load the gallery adapter with a dynamic `import()` when the Tauri bridge is absent. The gallery still tests the production build. |
| TD-47 | NEW | Performance | `service-runtime/host/src/profile_runtime.rs:67-69`; `service-runtime/host/src/windows_process.rs:124-359` | Low | S | The profile is parsed three times, once per policy, and the production inspector opens the process up to nine times per candidate. *read; not measured.* | Parse once into the policies value; open one identity-checked handle. C9. |
| TD-48 | NEW | Performance | `renderer/settings.cpp:240-268`; `renderer/override.cpp:133`, `:252`, `:292`, `:469`, `:763` | Low | S | Every outermost render hook takes the global settings lock to obtain an immutable snapshot. *read; contention not measured.* | Acquire the snapshot from ProfileRuntime directly. C6. |

### Documentation drift

| ID | Status | Category | File:Line | Severity | Effort | Description | Recommendation |
|---|---|---|---|---|---|---|---|
| TD-49 | NEW | Documentation drift | `README.md:9`, `:31`, `:71-74`; `doc/HOWTOBUILD.md:5`, `:12-14`, `:37-45` | Low | S | The README is the upstream project's: it links upstream releases, lists "Updates to EasyHook", and sends builders to a guide for the v142 toolset with EasyHook and wow64ext. This branch builds with v143 and Detours through `.github/scripts/Build-OpenCore.ps1`, and the README mentions neither the Control Center nor the 신식 서비스. *read.* | Add a short fork section (what this branch is, how it is built, where prereleases are). Whether the upstream text must stay untouched is an Open question. |
| TD-50 | NEW | Documentation drift (agent instructions) | `AGENT.md:10-14`; `CLAUDE.md` (section "Communication rules") | Low | S | `AGENT.md` exempts non-Claude agents from "the Korean writing-style rule in the Communication rules section of `CLAUDE.md`" and a named style skill. `CLAUDE.md` has no such rule. *run (grep).* | Reported, not settled: see Open questions. |
| TD-51 | NEW | Documentation drift (comments) | `renderer/override.cpp:237`, `:284`, `:575`, `:818-819`, `:1060-1063`; `renderer/fteng.cpp:206-213`; `renderer/hooklist.h:315-324`; `docs/source-comment-policy.md:53`; `scripts/ci/Test-SourceComments.ps1:22-23` | Low | S | About 60 lines of commented-out code remain in first-party renderer files. The policy bans it; the gate checks only task markers. *run (grep).* | Delete the lines; extend the gate if the ban is meant to be enforced. |

Dimension notes: **idioms older than the toolchain** has nothing material in first-party code (no `NULL`, few C casts, owning `new` rare). **Stale and narration comments**: nothing material; the task-marker gate is effective and a narration search found only present-tense invariants. **Hardcoded secrets, string-built shell or SQL**: none found.

## Top 5: if you fix nothing else, fix these

### 1. TD-01: wait for hook leases on every unload path

`renderer/expfunc.cpp`, inside `SafeUnload`, in the block that already holds the lock:

```cpp
 		if (!providerDrain.Commit())
 		{
 			unloadGate.EndForRetry();
 			return ERROR_BUSY;
 		}
+		// Every Detours hook body leases HCounter (REF_ wrapper in hook.cpp).
+		// The DirectWrite commit waits for it only when that provider started;
+		// a GDI-only process must be drained here before FreeType is released.
+		if (!HCounter::wait(3000))
+		{
+			unloadGate.EndForRetry();
+			return ERROR_BUSY;
+		}
 		if (hookCoordinator.phase() == renderer::RuntimePhase::stopping &&
 			!hookCoordinator.CompleteStop())
```

A retry is safe: the coordinator is still `stopping`, `g_bHookEnabled` is already false so the detach is skipped, both providers answer `alreadyStopped`, and the wait runs again. Fix TD-10 in the same change so `3000` means milliseconds. Then make it structural (C1): one lease type, one `hook_term`, and the wait inside the unload module where `unload-lifecycle-tests` can hold a lease and assert the drain blocks.

### 2. TD-02: report a failed restoration as exit 3

`service-runtime/setup/src/windows/broker/service.rs`:

```rust
 fn combine_operation_and_restore_error(
     operation: SetupError,
     restoration: SetupError,
 ) -> SetupError {
-    SetupError::Runtime(format!(
-        "{operation}; additionally failed to restore the caller's service state: {restoration}"
-    ))
+    SetupError::RollbackFailed {
+        operation: operation.to_string(),
+        restoration: format!(
+            "additionally failed to restore the caller's service state: {restoration}"
+        ),
+    }
 }
```

The two existing tests at `service.rs:355-377` still pass (they check the message parts). Add one in `setup/src/main.rs` asserting `exit_code_for(&combine…) == 3`, and one in `control-center/src-tauri/.../broker/setup.rs` using the real message. Check `setup/src/event_log.rs:32-35` at the same time (TD-35): the Event's stage is cut from this text.

### 3. TD-04 and TD-05: update the vulnerable crates and make CI look

```text
cargo update --manifest-path service-runtime/Cargo.toml -p serde_json
cargo update --manifest-path control-center/src-tauri/Cargo.toml -p serde_json -p url -p cookie
```

Then, in `.github/workflows/lint.yml` beside the existing `Test-RustAdvisoryScope.ps1` step, for both manifests:

```yaml
      - name: Scan Rust advisories
        run: cargo audit --deny warnings --ignore RUSTSEC-2024-0429
```

Warnings for crates that only non-Windows targets pull in (`rustix`, `event-listener`, `chrono`) will need either explicit ignores in `security/rust-advisory-exceptions.json` or a target filter; decide which when adding the step.

### 4. TD-06 and TD-07: keep development and CI paths out of the release Control Center

`control-center/src-tauri/src/preview/helper.rs`:

```rust
 fn helper_path() -> Result<PathBuf, String> {
+    #[cfg(debug_assertions)]
     if let Some(explicit) = env::var_os("MACTYPE_PREVIEW_HELPER") { … }
     let executable = env::current_exe().map_err(|error| error.to_string())?;
     if let Some(parent) = executable.parent() { … adjacent mactype-preview32.exe … }
+    #[cfg(debug_assertions)]
     for ancestor in executable.ancestors() { … build/preview-helper/Release … }
```

For the smoke paths, add a `ci-smoke` feature to `control-center/src-tauri/Cargo.toml`, gate the four `ci_*` commands and every `MACTYPE_CI_SMOKE_FILE` read behind it (one helper, `fn ci_smoke_marker() -> Option<OsString>`, that returns `None` without the feature), and build the bundle the smoke workflows use with the feature on. The CI gallery and smoke runs then test a build that differs from the shipped one only in that feature; say so in `docs/control-center-architecture.md`.

### 5. TD-09: read `AppInit_DLLs` the same way in the host and in setup

Move the normalisation into the contract so both callers get it:

```rust
 // service-runtime/contract/src/appinit.rs
-    let Some((&0, content)) = value.split_last() else {
-        return Err(AppInitValueError);
-    };
+    // A raw registry string may be stored without its terminator.
+    let content = match value.split_last() {
+        Some((&0, content)) => content,
+        _ => value,
+    };
```

Apply the 64 KiB cap there too, delete the append-and-cap block from `setup/src/windows/appinit.rs:59-66`, and add contract tests for a terminated value, an unterminated value and an oversized one.

## Quick wins

Low effort, Medium severity or higher.

- [ ] TD-01: wait for `HCounter` in `SafeUnload` on every path.
- [ ] TD-02: return `RollbackFailed` from `combine_operation_and_restore_error`.
- [ ] TD-04: `cargo update` for `serde_json`, `url`, `cookie`.
- [ ] TD-05: add an advisory scan step to the lint workflow.
- [ ] TD-06: release builds accept only the adjacent preview helper.
- [ ] TD-08: check read lengths and signatures in `isX64PE`.
- [ ] TD-09: one `AppInit_DLLs` normalisation in the contract crate.
- [ ] TD-10: `HCounter::wait` against a tick-count deadline.
- [ ] TD-12: policy rows and catalog keys for the three Event codes.
- [ ] TD-20: one CMake function for renderer test targets.
- [ ] TD-23: add a frontend unit-test script and move the pure tests.
- [ ] TD-25: un-ignore and commit `tools/service-characterization/lib/`, or delete the tool.
- [ ] TD-26: make the gallery adapter's recent-activity and summary rules match Rust.
- [ ] TD-27: render the shared summary notice in Classic and Cupertino.
- [ ] TD-28: one mismatch rule and one can-start rule in ExecutionViewModel.

## Looks bad but is fine

No baseline, so nothing is carried over. Each entry cites the evidence that makes it right.

- **The host and the fixed helper both re-validate the target's identity** (`service-runtime/host/src/windows_process.rs:124-231`, `service-injector/src/injector.cpp`). It looks like duplicated checking. `docs/alpha-audit-response-2026-10-17.md` records that safety re-validation is deliberately not collapsed: the two run at different trust points and close a time-of-check gap.
- **Helper wire text is matched as strings in the host** (`service-runtime/host/src/helper_broker.rs:349-357`, `:382-456`). It looks like stringly-typed policy. `docs/renderer-activation-architecture.md` keeps helper wire text inside its adapter and requires typed dispositions outside it, which is what the code does. TD-13 is about the missing shared fixture, not the matching.
- **The lint jobs are repeated as `release-*` jobs** (`.github/workflows/build.yml:416-582` against `.github/workflows/lint.yml`). It looks like copy-paste. `scripts/ci/Test-ReleaseGatePolicy.ps1`, run at `lint.yml:178` and `build.yml:541`, pins the duplication so a release cannot depend on a separate workflow having run.
- **Eight ignored Rust tests** (`control-center/src-tauri/src/machine_integration/live_teardown.rs:40`, `:56`, `:80`, `:134`, `:161`, `:184`, `:235`, `:369`). Each carries the reason "live proof; only meaningful inside the hosted-teardown-proof workflow", and `.github/workflows/hosted-teardown-proof.yml:140-505` runs them by exact name with `--ignored`.
- **Gallery tests skipped by project** (`tests/frontend-gallery/gallery.spec.ts:747`, `:785`, `:806`, `:833`, `:858`). Each `test.skip` states why the test is width-specific.
- **DllMain detach skips cleanup at process termination and leaves singletons allocated** (`renderer/hook.cpp:842-866`). It looks like a leak. The comments at `:844-846` and `:863-865` give the loader-lock reason, and `CLAUDE.md` records "process termination leaves cleanup to Windows".
- **Every `unsafe` block sits in one crate** (`service-runtime/platform/src/`, 253 blocks). It looks like a risk concentration. `#![forbid(unsafe_code)]` at `contract/src/lib.rs:1`, `host/src/lib.rs:1` and `setup/src/lib.rs:1`, with `#![deny(clippy::undocumented_unsafe_blocks)]` in the platform crate, make the concentration the design.
- **One advisory is knowingly unpatched** (`glib 0.18.5`, RUSTSEC-2024-0429). `docs/security-advisory-policy.md`, `security/rust-advisory-exceptions.json` and `scripts/ci/Test-RustAdvisoryScope.ps1` record the exception, its Windows-target reachability proof and its review date.
- **Case-insensitive family and path comparison is written in several renderer files** (for example `renderer/font_substitution.cpp:16`, `renderer/gdi_family_catalog.cpp:23`). `docs/alpha-audit-response-2026-10-17.md` records that these are not to be unified by name, because their folding rules differ.
- **Source maps are emitted by the production frontend build.** The same audit response records that source maps are not treated as a vulnerability without a concrete failure.
- **`ProfileStore` runs recovery at the top of every mutating method** (`service-runtime/setup/src/profile_store.rs:59`, `:97`, `:171`, `:233`). It looks like repetition; the `setup/tests` suites that interrupt an activation and then call an unrelated method depend on it.

## Open questions for the maintainer

1. **`PeExportView` after TD-11.** Its only production caller is the dead shellcode chain. `CLAUDE.md` and `CONTEXT.md` name it as the read-only PE export lookup. If the chain is deleted, should `renderer/dll.cpp` and its test go too, or is the module kept for a planned caller? The file name `dll.cpp` no longer describes its content either way.
2. **Exit code for a failed restoration (TD-02).** Is exit 1 for install, upgrade and repair intended, with the document wrong, or the reverse? The finding assumes the document is right because the Control Center depends on it.
3. **Bootstrap and uninstall skip profile-journal recovery** (`service-runtime/setup/src/windows/installer.rs:14-30`), while `docs/service-maintenance.md:63` says every mutating verb runs durable recovery first. Intent or omission? *Explorer-reported.*
4. **`AGENT.md:10-14` refers to a Korean writing-style rule that `CLAUDE.md` does not contain (TD-50).** Was the rule removed from `CLAUDE.md` on purpose, in which case the `AGENT.md` item is obsolete, or lost, in which case it should return? The audit does not settle this.
5. **README (TD-49).** Must the upstream README stay untouched on this branch, or may it gain a fork section?
6. **Helper envelope (TD-13, C12).** The recorded position is that contract duplication alone does not prove drift. The architecture document also requires golden frames that do not exist. Is a shared fixture acceptable within that position?
7. **`HookCapability::gdiPlus`** (`renderer/hook_lifecycle.h:25`). No adapter publishes it. Is it a reserved slot in the evidence contract, or removable with the dead GDI+ loader (TD-32)?
8. **Face caps in the SFNT parsers (TD-19).** 256 faces in the installed-face catalog and 4096 in the named-instance resolver: deliberate, or drift?
9. **Mitigation flags (TD-41).** Is the missing `…Known` mask in the fixed helper deliberate?
10. **Committed agent working records** (`.superloopy/evidence/**`, 43 tracked files; `doc/GEMINI_LOCALIZATION_PLAN.md`). None presents itself as current, so none is a finding. Is the archive meant to stay in the tree?
11. **`unity-font-catalog-probe`** is built and never invoked; the audit response says it needs explicit input. Keep building it in CI, or build it on demand?
12. **A second look at one "Fine as is" call.** The architecture review leaves the one-adapter host traits alone because their test fakes are the second adapter. `RuntimeHealthReporter` (`service-runtime/host/src/runtime.rs:65`) has one implementation and no fake at all; TD-39 treats it as outside that call. Say so if it was meant to be covered.
