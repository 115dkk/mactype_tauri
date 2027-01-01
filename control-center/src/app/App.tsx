import { useCallback, useEffect, useReducer, useRef, useState, type ReactElement } from "react";
import { useI18n } from "../i18n/i18n";
import { fallbackStatus, type InstallationStatus, type ViewId } from "./model";
import { navEntries, type ProfileMode, type ShellProps } from "./shell";
import { runtime } from "./runtimeAdapter";
import { ExecutionContext, useExecutionOwner } from "./useExecutionStatus";
import { applySkinPreference, loadSkinPreference, type SkinPreference } from "./skinPreference";
import { applyThemePreference, loadThemePreference, type ThemePreference } from "./themePreference";
import { ClassicShell } from "../skins/classic/ClassicShell";
import { ConsoleShell } from "../skins/console/ConsoleShell";
import { CupertinoShell } from "../skins/cupertino/CupertinoShell";
import { FluentShell } from "../skins/fluent/FluentShell";

interface State {
  view: ViewId;
  profileMode: ProfileMode;
  theme: ThemePreference;
  skin: SkinPreference;
  status: InstallationStatus;
  ready: boolean;
  ciSmoke: boolean;
  trayStart: boolean;
  previewStudioSmoke: boolean;
}

type Action =
  | { type: "navigate"; view: ViewId; profileMode?: ProfileMode }
  | { type: "toggle-theme" }
  | { type: "skin"; skin: SkinPreference }
  | { type: "launched"; view: ViewId; ciSmoke: boolean; trayStart: boolean; previewStudioSmoke: boolean }
  | { type: "status"; status: InstallationStatus };

function reducer(state: State, action: Action): State {
  switch (action.type) {
    case "navigate":
      return {
        ...state,
        view: action.view,
        profileMode: action.profileMode ?? state.profileMode,
      };
    case "toggle-theme":
      return { ...state, theme: state.theme === "light" ? "dark" : "light" };
    case "skin":
      return { ...state, skin: action.skin };
    case "launched":
      return { ...state, view: action.view, ciSmoke: action.ciSmoke, trayStart: action.trayStart, previewStudioSmoke: action.previewStudioSmoke, ready: true };
    case "status":
      return { ...state, status: action.status };
  }
}

interface AppProps {
  initialTheme?: ThemePreference;
  initialSkin?: SkinPreference;
}

const shells: Record<SkinPreference, (props: ShellProps) => ReactElement> = {
  classic: ClassicShell,
  fluent: FluentShell,
  console: ConsoleShell,
  cupertino: CupertinoShell,
};

/* The application owns navigation, preferences and the installation status;
   the active skin's shell owns how they are arranged. Switching skins swaps
   the shell and keeps every piece of state. */
export function App({ initialTheme = loadThemePreference(), initialSkin = loadSkinPreference() }: AppProps) {
  const { t } = useI18n();
  const [studioError, setStudioError] = useState<string | null>(null);
  const [launchError, setLaunchError] = useState<Error | null>(null);
  const studioOpening = useRef(false);
  const [state, dispatch] = useReducer(reducer, {
    view: "overview",
    profileMode: "all",
    theme: initialTheme,
    skin: initialSkin,
    status: fallbackStatus,
    ready: false,
    ciSmoke: false,
    trayStart: false,
    previewStudioSmoke: false,
  });

  useEffect(() => {
    let active = true;
    void Promise.all([runtime().loadLaunchContext(), runtime().scanInstallation()]).then(([context, status]) => {
      if (!active) return;
      dispatch({ type: "launched", view: context.view, ciSmoke: context.ciSmoke, trayStart: context.trayStart, previewStudioSmoke: context.previewStudioSmoke ?? false });
      if (context.ciSmoke && context.previewStudioSmoke) void runtime().openPreviewStudio()
        .catch((error: unknown) => runtime().reportFrontendFailure("overview", String(error)).catch(() => undefined));
      if (status) dispatch({ type: "status", status });
    }).catch((error: unknown) => {
      if (active) setLaunchError(error instanceof Error ? error : new Error(String(error)));
    });
    return () => {
      active = false;
    };
  }, []);

  useEffect(() => {
    applyThemePreference(state.theme);
  }, [state.theme]);

  useEffect(() => {
    applySkinPreference(state.skin);
  }, [state.skin]);

  useEffect(() => {
    if (!state.ready || state.previewStudioSmoke) return;
    document.body.dataset.view = state.view;
    document.body.dataset.profileMode = state.profileMode;
    document.body.dataset.rendered = "true";
    if (state.ciSmoke && state.trayStart) {
      void runtime().verifyTrayModeForCi()
        .then(() => runtime().reportFrontendReady(state.view).catch(() => undefined))
        .catch((error: unknown) => runtime().reportFrontendFailure(state.view, error instanceof Error ? error.message : String(error)).catch(() => undefined));
    } else if (!state.ciSmoke || (state.view !== "profiles" && state.view !== "execution")) {
      void runtime().reportFrontendReady(state.view).catch(() => undefined);
    }
  }, [state.ciSmoke, state.previewStudioSmoke, state.profileMode, state.ready, state.trayStart, state.view]);

  const navigate = useCallback((view: ViewId, profileMode?: ProfileMode) => dispatch({ type: "navigate", view, profileMode }), []);
  const reconnect = useCallback(async () => {
    dispatch({ type: "status", status: await runtime().reconnectPreview() });
  }, []);
  const rediscover = useCallback(async () => {
    dispatch({ type: "status", status: await runtime().rediscoverInstallation() });
  }, []);
  const editInTuner = useCallback(() => navigate("profiles", "all"), [navigate]);
  const reportReady = useCallback((view: ViewId) => { void runtime().reportFrontendReady(view).catch(() => undefined); }, []);
  const setSkin = useCallback((skin: SkinPreference) => dispatch({ type: "skin", skin }), []);
  const toggleTheme = useCallback(() => dispatch({ type: "toggle-theme" }), []);
  const studio = useCallback(() => {
    if (studioOpening.current) return;
    studioOpening.current = true;
    setStudioError(null);
    void runtime().openPreviewStudio().catch((error: unknown) => setStudioError(error instanceof Error ? error.message : String(error))).finally(() => { studioOpening.current = false; });
  }, []);

  const execution = useExecutionOwner();
  if (launchError) throw launchError;

  const Shell = shells[state.skin];
  return (
    <ExecutionContext value={execution}>
    <Shell
      navigation={{ view: state.view, profileMode: state.profileMode, navigate, entries: navEntries }}
      preferences={{ theme: state.theme, toggleTheme, skin: state.skin, setSkin }}
      installation={{ status: state.status, reconnectPreview: reconnect, rediscoverInstallation: rediscover }}
      operations={{ editInTuner, reportReady, openPreviewStudio: studio, ciSmoke: state.ciSmoke }}
    />
    {studioError && <div className="studio-open-error" role="alert">
      <span>{studioError}</span>
      <button className="button secondary" onClick={studio} type="button">{t("profiles.openStudio")}</button>
      <button aria-label={t("app.windowClose")} className="icon-button" onClick={() => setStudioError(null)} type="button">×</button>
    </div>}
    </ExecutionContext>
  );
}
