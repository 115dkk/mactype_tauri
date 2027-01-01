# Settings reference

The machine-readable reference is [`shared/settings-schema.json`](../shared/settings-schema.json). It currently exposes the Phase 2 preview-safe FreeType controls: hinting, anti-aliasing mode, normal and bold weight, italic slant, kerning, gamma, contrast, and render weight.

Every entry records its INI section/key, value type, validated range, default, preview behavior, apply mode, and legacy `IControlCenter` ordinal. New settings must be added to the JSON first and regenerated with `pnpm --dir control-center generate:settings`; hand-written ordinal copies are not accepted by CI.

The C++ generator includes only entries marked `previewable` with a non-negative ordinal. Settings that require a pointer through the legacy 32-bit ABI, such as custom LCD weights and pixel geometry, are not emitted as scalar calls. Profile-only settings remain editable and are applied after the relevant MacType execution mode is restarted.

`General/SkipPrivateFreeType` is an opt-in restart-required compatibility
setting. When enabled, the open service and pre-entry child relay inspect the
exact executable with a bounded streaming reader. An explicit Qt
`windows:fontengine=freetype` selection becomes a quiet process-local skip.
Ambiguous evidence remains eligible, and an enabled Unity font-hook target is
not skipped.

## Environment variables

These variables change the behaviour of a shipped build without a profile. A
present but empty variable counts as set for the first three.

| Variable | Read by | Effect | Meant for |
| --- | --- | --- | --- |
| `MACTYPE_FORCE_LOAD` | renderer | Ignores the profile's `UnloadDll`, `ExcludeModule` and `IncludeModule` lists, so the process renders. | The preview host |
| `MACTYPE_FORCE_EXCLUDE` | renderer | The process is a quiet skip, and it wins over `MACTYPE_FORCE_LOAD`. A profile in include mode (`General/UseInclude`) does not consult it. | The stock side of a preview |
| `MACTYPE_FONTSUBSTITUTES_ENV` | renderer | Turns font substitution off for GDI and DirectWrite. | Probes that compare with and without substitution |
| `MACTYPE_RENDERER_OWNER` | renderer | Full path of the one core that renders here. Any other core skips, and the two `FORCE` variables are not consulted. | The preview host |
| `MACTYPE_DIRECTWRITE_DIAGNOSTICS` | renderer | Names the `Local\MacType.<name>.*` events that mark each DirectWrite stage, up to 79 characters. | Probes and field diagnosis |
| `MACTYPE_HOME` | Control Center | Replaces the folder that holds the core, the loaders and the profiles. It does not select the service package, which has its own validation. | Window tests and a Control Center kept apart from its core |

The renderer reads them from its own process, so a parent passes them to its
children. None of them is a security boundary: a program that can set them
already controls the process they affect.
