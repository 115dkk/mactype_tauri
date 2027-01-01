import type * as Model from "../src/app/model";
import type { CommandError } from "../src/app/operationError";

type Variants<T extends { state: string }> = {
  [V in T as V["state"]]: V;
};

interface Payloads {
  error: CommandError;
  launch: Model.LaunchContext;
  installation: Model.InstallationStatus;
  republish: Model.RepublishOutcome;
  processStates: Omit<Variants<Model.LegacyTrayProcessState>, "trusted-current-session">;
  startupStates: Omit<Variants<Model.LegacyTrayStartupState>, "detected">;
  expectedIdentity: Model.ExpectedLegacyTrayIdentity;
  actions: Model.SystemServiceAction[];
  candidate: Model.ManualLaunchCandidate;
  applied: Model.AppliedProfile;
  entry: Model.ProfileEntry;
  legacy: Model.LegacyProfileCandidate;
  profile: Model.ProfileSnapshot;
  event: Model.EventRecord;
  filter: Model.EventFilter;
  summary: Model.EventLogSummary;
  sample: Model.PreviewSample;
  result: Model.PreviewResult;
  options: Model.NativePreviewOptions;
  state: Model.NativePreviewState;
}

// Rust round-trips the JSON literal between the declaration and `satisfies`.
export const payloads = {
  "error": { "code": "installation-not-found", "detail": "MacType installation was not found" },
  "launch": { "view": "execution", "ciSmoke": false, "trayStart": false, "previewStudioSmoke": false },
  "installation": {
    "state": "ready", "root": "MacType", "coreVersion": "1",
    "findings": [{ "label": "Core", "value": "1", "ok": true }]
  },
  "republish": {
    "effect": "live",
    "status": {
      "trayAvailable": true, "autoStart": false, "manualLauncherAvailable": true, "serviceManagementPackage": "ready",
      "systemService": {
        "backend": "open-source", "installation": "current", "configurationDrift": false, "runtime": "running",
        "health": "ready", "binaryPath": "service.exe", "win32Error": 0, "activeProfileDigest": "digest",
        "canInstall": false, "canRemove": true, "canStart": false, "canStop": true, "canRepair": false, "canUpgrade": false
      },
      "legacyMacTray": {
        "presence": "owned", "state": "stopped", "binaryPath": "MacTray.exe", "win32Error": 0,
        "trustedBinaryAvailable": true, "registryConflict": false, "canRemove": true, "canStop": false,
        "migrationAvailable": false, "migrationBackupAvailable": true, "blocksActivation": false, "restartPending": false
      },
      "legacyTray": {
        "process": { "state": "trusted-current-session", "pid": 1, "creationTime": "133700000000000001", "path": "MacTray.exe" },
        "startup": { "state": "detected", "entries": [{ "sourceKind": "current-user-run64", "displayName": "Tray", "targetPath": "MacTray.exe" }] },
        "conflict": "detected", "canRequestExit": true, "canDisableStartup": true
      },
      "registryModeDetected": false, "systemModesSupported": true, "systemInjectionActive": true, "injectionReady": true,
      "activeProfile": "Default.ini", "expectedProfileDigest": "digest", "runProfilePublication": "published",
      "sessionTargets": [{ "target": "app.exe", "arguments": ["file"] }]
    }
  },
  "processStates": {
    "absent": { "state": "absent" },
    "trusted-other-session": { "state": "trusted-other-session", "sessionId": 2, "path": "MacTray.exe" },
    "untrusted-same-name": { "state": "untrusted-same-name", "sessionId": 3, "path": "Other/MacTray.exe" },
    "unknown": { "state": "unknown", "error": { "code": "unknown", "message": "Denied", "win32_error": 5 } }
  },
  "startupStates": {
    "absent": { "state": "absent" },
    "untrusted": { "state": "untrusted", "entries": [{ "sourceKind": "local-machine-run32", "displayName": "Tray", "targetPath": "Other/MacTray.exe" }] },
    "unknown": { "state": "unknown", "error": { "code": "unknown", "message": "Denied", "win32_error": 5 } }
  },
  "expectedIdentity": { "pid": 1, "creationTime": "133700000000000001", "path": "MacTray.exe" },
  "actions": ["install","upgrade","repair","remove","start","stop","publish-profile","migrate-from-legacy","migrate-from-legacy-on-restart","remove-legacy"],
  "candidate": { "pid": 2, "name": "app", "path": "app.exe", "windowTitle": "File" },
  "applied": { "sourceProfile": "Default.ini", "runtimeRoot": "runtime", "effect": "next-start" },
  "entry": { "name": "Default", "path": "Default.ini", "displayPath": "ini\\Default.ini" },
  "legacy": { "name": "Old", "path": "Old.ini", "source": "alternative-file" },
  "profile": {
    "path": "Default.ini", "displayPath": "ini\\Default.ini", "location": "installation", "canSave": true,
    "encoding": "utf8", "bom": "none", "lineEnding": "crlf", "originalHash": "hash",
    "values": { "gamma_value": 1.25 }, "savedValues": { "gamma_value": 1.5 }, "dirtyKeys": ["gamma_value"],
    "canUndo": true, "canRedo": false, "individuals": [{ "fontFace": "Arial", "values": [0,1,null,2,3,0] }],
    "lists": {
      "excludeFonts": ["Arial"], "includeFonts": [], "excludeModules": [], "includeModules": [], "unloadDlls": [],
      "excludeSubstitutionModules": [], "unityIncludeGames": [], "unityExcludeGames": []
    },
    "advanced": {
      "shadow": { "offsetX": -1, "offsetY": 1, "darkAlpha": 4, "darkColor": 0, "lightAlpha": 4, "lightColor": 0 },
      "lcdFilterWeight": [8,77,86,77,8], "pixelLayout": [-21,0,0,0,21,0],
      "fontSubstitutes": ["Arial=Inter"], "fontSubstituteBoldPairs": ["Inter=Inter Bold"]
    }
  },
  "event": { "v": 1, "ts": 10, "severity": "error", "area": "profile", "code": "failed", "params": { "action": "save" }, "detail": "error", "source": "control-center" },
  "filter": { "severities": ["error"], "areas": ["profile"], "sinceUnixMs": 1 },
  "summary": { "total": 1, "warnings": 0, "errors": 1, "newestTs": 10, "sources": [{ "source": "control-center", "path": "log", "present": true, "readable": true, "bytes": 256 }] },
  "sample": { "text": "Test", "fontFace": "Arial", "fontSizePt": 12.5, "widthPx": 240, "heightPx": 64, "dpi": 96, "foreground": "#000000", "background": "#ffffff", "bold": true, "italic": false },
  "result": { "requestId": 1, "imagePath": "preview.png", "width": 240, "height": 64, "dpi": 96, "elapsedMs": 3, "coreVersion": 1, "engine": "mactype" },
  "options": {
    "profilePath": "Default.ini", "overrides": { "gamma_value": 1.25 }, "displayMode": "listing", "text": "Sample",
    "listingText": "List", "fontFace": "Arial", "fontSizePt": 12, "bold": true, "italic": false, "foreground": "#000000",
    "background": "#ffffff", "theme": "light", "inverted": false, "zoom": 1, "sizes": [12], "labels": { "title": "Preview" },
    "chrome": {
      "skin": "classic", "canvas": "#ffffff", "surface": "#ffffff", "surfaceSubtle": "#eeeeee", "border": "#aaaaaa",
      "text": "#111111", "muted": "#777777", "accent": "#0088ff", "onAccent": "#ffffff", "radius": 8,
      "controlHeight": 32, "toolbarHeight": 44, "statusHeight": 24, "canvasRadius": 6, "canvasInset": 8, "monoStatus": true
    }
  },
  "state": { "visible": true, "displayMode": "sample", "background": "#ffffff", "foreground": "#000000", "inverted": false, "zoom": 1, "fontFace": "Arial", "fontSizePt": 12, "bold": false, "italic": false, "topmost": false, "skin": "classic" }
} satisfies Payloads;
