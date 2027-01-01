# Control Center architecture

The Tauri process never loads a MacType core itself. It owns profile files, validation, the child-process lifecycle, and the WebView. Previews run in a second process of the same executable, started with `--preview-host`; this Helper is the only process allowed to load the selected installation's `MacType64.dll`.

## Machine integration terminology

`MachineIntegration` is the deep module behind the frontend system-integration seam. Its frontend adapter produces `ExecutionViewModel`; SCM flags, protected storage, migration receipts, helpers, and registry inspection remain implementation details. **신식 서비스** means the open-source `MacTypeControlCenter` runtime. **레거시 서비스** means the original `MacType` service hosted by `MacTray.exe`; it is a migration subject and fallback only.

`useExecutionOwner` shares one ExecutionStatus snapshot across the shell, coalescing concurrent reads and superseding pending reads after a mutation. `projectExecutionView` owns the running-profile comparison, start eligibility, service package notice, foreign and configuration-drift warnings, active profile display name and overview state.

## Preview boundary

The Helper is a separate process because a core hooks its whole process, cannot be unloaded, and holds one set of settings, and because a crash there must not take unsaved edits with it. Its code is C++ in `preview-helper/`, linked into the application by the `mactype-preview-host` crate; `preview/host.rs` starts it and recognizes the role before anything else runs. There is no second executable to find or to match by version. The parent uses `std::process::Command`, redirected stdin/stdout/stderr, and no shell. MTPC v1 frames have fixed little-endian headers and bounded JSON/PNG lengths. A reader thread consumes responses while stderr is retained in a 100-line diagnostic buffer. Requests time out after two seconds; the parent terminates and restarts the Helper once before returning an error.

The Helper validates an x64 PE image, `MacType.ini`, and `CreateControlCenter`. `EasyHK64.dll` is optional because the independent `Rel+Detours` package has no external EasyHook runtime dependency. Current public installers do not all export `DllGetVersion`, so that export is reported as an optional capability and `IControlCenter::GetVersion` is the authoritative core version. All `IControlCenter` mutation and GDI rendering remains in the Helper process.

The 신식 서비스 injects its own core into the Helper like into any other process, and a core hooks
the whole process, so two active cores would mix the applied profile into every preview. The parent
therefore starts the Helper with `MACTYPE_RENDERER_OWNER` set to the selected `MacType64.dll`: a core
loaded from any other path stays loaded but installs no hooks. The owner also hooks font creation
whatever `MacType.ini` selects, because the profile being previewed decides whether families are
substituted. For the owner `EnableRender(FALSE)` turns off both drawing and substitution, which is what
the native window's Windows half shows. Official cores ignore the variable.

Preview pixels are rendered into a top-down 32-bit DIB and encoded through WIC. PNG bytes cross only the binary frame section. Tauri writes them under app-local data and the WebView reads the narrowly scoped asset URL; no base64 image is retained in application state.

The plain preview engine never loads MacType or reads its DLL, INI, profile, or setting overrides,
and reports `coreVersion` 0. The parent keeps a second lazy Helper slot for this engine while
installation checks and reconnect remain bound to the MacType slot. Preview Studio uses the
`preview-studio` window label and loads `index.html?window=preview-studio`; closing the main window
destroys it. `write_preview_export` accepts a strictly padded standard-base64 PNG and writes it
atomically to a validated absolute `.png` path.

The native preview supports sample, ladder, compare, and listing modes. `set_native_preview`
accepts `visible` and an optional options object containing the profile path and overrides the
window renders with, text, listing text, font and style, colours, theme, inversion, zoom, sizes,
localised labels, and a skin-derived `chrome` object. The Helper keeps the window's sample and
settings apart from the strips it renders for `render_profile_preview`: a strip request never
changes what the window shows, and the window re-applies its own profile and overrides before it
paints, because the MacType core holds one set of settings per process. An open window takes new
options in place, without being shown or activated again.
`preview-helper/native_request.cpp` validates the message against a copy of the current options.
It returns a complete `NativeRequest` or an error. Only `PreviewRuntime` applies a successful
request to the renderer and window. Omitting `chrome` restores the default palette and metrics.
The Helper draws the supplied palette and metrics and echoes its skin id with the native window's
visibility, mode, colours, inversion, zoom, font, style, and topmost state. Older Helpers remain
compatible because they ignore unknown show options, while Rust accepts their three-field state.
Closing the native window or pressing Escape emits an unsolicited `native_preview_state` frame with request id 0; request-driven hides return only their normal response.
The Helper renders and PNG-encodes on its main thread, while a separate STA thread owns the save dialog and file write so IPC remains responsive.
The main thread invokes the state sink between request dispatches, so event frames and response frames cannot interleave; Rust emits valid state as `native-preview:state` and keeps every unsolicited frame out of the response channel.

Document errors and preview render errors have separate ownership: a good redraw does not recover a failed profile mutation. Native window lifecycle tests run in the Windows Tauri smoke gate in addition to the browser gallery.

## Profile boundary

Rust owns a line-preserving INI document. It retains BOM, encoding, line endings, blank lines, comments, unknown entries, and ordering. Only the value slice of a changed key is rewritten. Save compares the original SHA-256, flushes a same-directory temporary file, keeps one backup, and uses `ReplaceFileW` on Windows.

`src/features/profiles/useProfileDocument.ts` owns the open document, the profile list, guarded save/save-as and run-profile designation with its effect, and the separate start-now offer; Files and Tuner consume it, and `src/app/profilePreference.ts` holds the shared open-profile precedence including the managed legacy-profile fallback. File discovery presentation, thumbnails, import, export and reveal stay in `useFileSettingsModel`.

The editor keeps the selected source profile as the editing identity. A writable profile in the installation `ini` directory or the user-owned `%LOCALAPPDATA%\MacType\ControlCenter\profiles` directory is saved back to that same file. Installed read-only profiles and external files require an explicit Import or Save As operation; both create a user-owned copy without elevation. A profile selected by an existing installation's `MacType.ini` is opened directly when it already belongs to a known profile directory, so the UI does not ask the user to import a profile it can already edit.

User-facing and persisted source identities are portable (`ini\Default.ini` or `Profiles\Foo.ini`) for files in those profile directories. Absolute paths are retained only for actual file I/O and reveal-in-Explorer actions. Applying is allowed only from a saved document and publishes the exact saved bytes into the service's protected generation; the generated `profile.ini`, digest, and runtime path remain internal implementation details. Imports are strictly decoded as INI documents, copied byte-for-byte, and receive a collision-safe name.

When no profile has been applied, only a `start` or `publish-profile` action may
select the validated bundled `ini\Default.ini`; every other profile remains an
explicit user choice. The frontend announces that default before the action
and names it after success. A stopped service has no live generation, so its
summary does not invent a profile mismatch or repeat stale live-health text;
only a persisted degraded or failed record remains diagnostically relevant.

Scalar settings use the public core's `[General]` keys. Structured `[Individual]`, font include/exclude, and module include/exclude sections retain their surrounding comments while edited entries are validated and replaced. The legacy-codec gate vendors a pinned, licensed 70-profile community corpus and requires correct encoding detection, byte-identical no-edit round trips, edit/save/reopen behavior, and line-ending/BOM preservation without network access.

`shared/settings-schema.json` owns setting structure for the generated Rust, TypeScript, and C++ definitions, while the locale catalogs own display copy. CI regenerates and rejects drift.

## Localization boundary

The React frontend owns ten complete runtime catalogs: Korean, English, Simplified Chinese, Traditional Chinese, Japanese, French, German, Spanish, Portuguese, and Arabic. An explicit `?lang=` value takes precedence and is persisted per user; otherwise the stored preference or the browser language selects the initial locale. The locale, theme, event view options, and the remembered profile share one persisted-preference policy in `control-center/src/app/persistedPreference.ts`: a valid explicit query value wins and is persisted best-effort, then the stored value, then the owner's fallback; a failed write never changes the selection. Chinese script and regional subtags are normalized separately (`zh-Hant`, Taiwan, Hong Kong, and Macao select Traditional Chinese), while unsupported locales fall back to English.

Changing the language updates visible text, the document title, accessibility labels, the HTML language and direction, and the native Tauri tray menu without restarting. Arabic sets native right-to-left document direction and direction-aware navigation and editor borders. CI requires exact catalog key and placeholder parity, coverage for all generated settings, native tray-menu tests, and real browser rendering of every view, viewport, and locale.

## Skin boundary

`features/` holds shared behaviour and shared bodies, `skins/<id>/` holds one skin's arrangement, and there is no `pages/`; a shell receives already-bound operations; it never pairs a callback with a setter itself.

Runtime operations go through `runtime()` from `src/app/runtimeAdapter.ts`; there is no forwarding `app/tauri.ts`. Tuner modes are `guided` and `all`; guided setting keys and classes use `guided`, while `wizardGroup` names only the Wizard navigation area.

The React tree is split into headless page models and skin shells. `src/features/<page>/use<Page>Model.ts` owns a page's state, IPC calls, busy flags and messages; `src/features/execution/ExecutionParts.tsx` and `src/features/profiles/ProfileEditorParts.tsx` hold the bodies every skin shows the same way (the migration dialog, the manual launcher, the settings body, the docked preview). `src/app/App.tsx` owns navigation, preferences and the installation status and renders one shell per skin through `ShellProps` (`src/app/shell.ts`, which also fixes the six navigation entries and their groups). A shell (`src/skins/<id>/`) arranges the models in its own paradigm and never re-implements an action. `skinPreference.ts` resolves the skin like the locale (`?skin=` wins and is persisted, then the stored choice, then `classic`) and applies it as `html[data-skin]`; `themePreference.ts` accepts `?theme=` the same way. Each skin's stylesheet lives in `src/styles/skins/<id>.css`, scoped to its `data-skin` value. The `PreferenceMenu` component backs both the language and the skin pickers so a skin restyles one popup. The frontend gallery renders every skin in both themes at every viewport and asserts no horizontal overflow, that the pickers stay reachable, that a chosen skin survives a reload, and shared behaviour on every skin through the shared contract; only skin-specific interactions are asserted per skin.

The window is an application surface, not a page. `#root` is a flex column over a fixed-height body, the title bar and the shell grow from it, and the work area (or, in Console, the panel body) is the only element that scrolls; no shell restates the viewport height with `100vh`, and every scroll container is positioned so an absolutely placed descendant such as a screen-reader-only label cannot escape it and lengthen the document. Windows narrower than 768 px switch to document scrolling. The gallery asserts that no skin or view scrolls the document at tablet and desktop widths.

## Preview Studio

`index.html?window=preview-studio` boots the same bundle as the `preview-studio` Tauri window (`src/studio/`). The studio renders a sample through the helper for up to six fonts, any set of sizes, and four styles, and compares two sources: the Tuner's edits, the saved profile, any profile file (MacType engine), or Windows' own rendering (plain engine). Comparison is side by side, stacked, blinking, or a pixel difference computed on a canvas; zoom is integer nearest-neighbour on a canvas, never a CSS transform; a loupe magnifies eight times. The main window publishes the Tuner document over the `studio:document` event whenever it changes and answers `studio:request` from a studio that opened later; `src/studio/studioBridge.ts` is the only place either side names those channels. Export composes the visible boards on a canvas and hands the PNG to `write_preview_export`.

## Event log

The frontend reads the unified event log (`docs/event-log-policy.md`) through `list_events`, `event_log_summary` and `recent_activity`, refreshes on the `event-log:changed` event, and localises every code through `event.<code>` keys in `src/features/events/eventText.ts`. `EventTimeline` is the one timeline component; skins style it and decide where the filter chips sit.

Diagnostics always displays the common service/setup/Control Center event timeline with localized summaries and expandable technical detail. It also localizes the `panic` and `end-session-hook-failed` event codes. The log-file disclosure omits a source whose `present` field is false; a missing field from an older backend is treated as present. An existing unreadable file still appears with its status.

Three view options hide apply summaries (`injection-summary`), collapse repeated apply failures, or hide routine app and preview events (`app-started`, `preview-helper-connected`, `profile-verified`). All default to off and persist per user under `mactype-control-center.event-view`. They affect only the display and never change log files. Collapsing keeps the newest failure for each matching process name (case-insensitive) and reason, with a repeat-count badge. Counts include only events matching the severity, area, and search filters. Resetting those filters does not reset the view options.

Titles localize the `reason` of `injection-failed` and the `code` of `helper-broker-failed` through `event.reason.*` catalog keys. Unknown values retain the backend spelling, and raw parameters and detail remain in each row's disclosure.

## Execution boundary

The Windows packaging job builds two Release executables. Only the window and hidden-tray smoke tests use `artifacts/ci-smoke/mactype-control-center.exe`, built with the opt-in Cargo feature `ci-smoke`. It registers four `ci_*` commands and accepts `MACTYPE_CI_SMOKE_FILE` to run against a disposable installation, skip machine publication on profile designation and report frontend readiness before exiting. The subsequent ordinary build ignores that variable and omits the four commands. Single-instance testing, the installer and the integration/developer bundle use that ordinary build. Hosted teardown and window-move probes also use ordinary builds: `--ci-view` selects an initial page without enabling smoke behaviour.

The open Tauri executable owns the notification icon and close-to-tray lifecycle. Its optional login startup entry is user-scoped. The GUI remains `asInvoker`; machine mutation is isolated in a one-shot fixed-verb broker dispatched before Tauri starts. AppInit registry mode remains read-only in normal UI flows. Manual mode invokes the public `MacLoader.exe` directly with an executable path and argument vector; no shell string is accepted.

The 신식 서비스 is Tauri-free. Rust owns protected runtime/profile generations, SCM state, Ready health, WMI process observation, retry and deduplication policy, repair, and rollback. The Windows inspector collects typed per-process facts; `ProcessTargetValidator` alone classifies them and returns only a verified eligible identity or an explicit process-local skip. Unknown mitigation evidence never becomes an image-wide ban, and a known CIG/ACG refusal does not launch the helper or change global health. `InjectionOrchestrator` binds an eligible identity to one generation and owns deduplication, retry, cancellation, bounded result history, telemetry, and terminal health classification. Service stop cancels an in-flight helper through its private Job Object instead of waiting for the normal 20-second bound. A fixed x86/x64 helper receives one inherited process handle and loads only its adjacent public MacType DLL. Normal target skips, pre-injection rejection, and confirmed service-stop cancellation preserve global Ready. Unknown post-injection cleanup or an invalid helper response degrades the generation until a later verified success; observer or protected-runtime failures may fail it.

The 레거시 서비스 is detected through a strict official-layout adapter. Its configuration and profile can be backed up and restored only by the explicit migration flow. Normal startup, login startup, tray actions, profile application, and 신식 서비스 repair never execute or require MacTray. The normative safety contract is `docs/open-service-contract.md`.

The official single-instance plugin is registered before every other Tauri plugin. On Windows, a pre-Tauri per-session startup mutex serializes cold starts until the first process has created its IPC window and completed setup, closing the plugin's mutex-to-window race. Later launches send their arguments to the existing process, which shows, unminimizes, and focuses the main window. The privileged service broker exits before this gate and therefore never participates in GUI instance arbitration.

On `WM_ENDSESSION(TRUE)`, subclasses on the main, Preview Studio, and hidden tray windows synchronously record the Info event `control-center` / `session-ending` with `reason=wm-endsession`, then exit the process with code 0 before tao 0.35.3 can enter its `Destroyed` state and continue dispatching messages. The window subclass leaves `WM_QUERYENDSESSION` and canceled `WM_ENDSESSION(FALSE)` messages unchanged. This applies to Windows session shutdown and Restart Manager shutdown alike; remove or amend the application-side workaround once Tauri ships tao >= 0.37.

## Maintenance notes

Cross-module contracts belong in this architecture document, `docs/control-center-ci.md`, or `docs/legacy-behavior-notes.md` rather than being repeated beside each implementation. Source comments follow `docs/source-comment-policy.md`: local invariants and platform or compatibility traps remain beside the code, while routine control flow and temporary implementation history remain uncommented.
