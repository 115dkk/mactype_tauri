import { useI18n } from "../../i18n/i18n";
import { AlertTriangle, Check, FileClock, FileCode2, FolderOpen, LogOut, Play, PowerOff, RefreshCw, ShieldAlert, Trash2, Upload, UserPlus, Wrench } from "lucide-react";
import { isLegacyMigration, type ExecutionModel } from "./useExecutionModel";
import type { ServiceSummaryNoticeKind } from "../../app/executionViewModel";

interface PartProps {
  model: ExecutionModel;
}

/* Bodies that every skin shows the same way: the migration dialog, the legacy
   tray conflict, the package notice, the service controls, the registered
   launcher list and the manual launcher. Skins style them; they do not
   re-implement them, so the behaviour proven by the gallery states holds
   under every skin. */

export function MigrationConfirmation({ model }: PartProps) {
  const { t } = useI18n();
  if (!model.migration.migrationConfirmationOpen) return null;
  const { canMigrateLegacy, legacyMigrationMode } = model.service.executionView;
  return (
    <div className="confirmation-backdrop">
      <section
        aria-labelledby="migration-confirmation-title"
        aria-modal="true"
        className="migration-confirmation"
        onKeyDown={model.migration.handleMigrationDialogKeyDown}
        role="dialog"
      >
        <div className="migration-confirmation-heading">
          <ShieldAlert aria-hidden="true" size={22} />
          <div>
            <h2 id="migration-confirmation-title">{t("execution.migrationConfirmTitle")}</h2>
            <p>{t("execution.migrationConfirmDescription")}</p>
          </div>
        </div>
        <ol>
          <li>{t("execution.migrationConfirmStrictCheck")}</li>
          <li>{t("execution.migrationConfirmBackup")}</li>
          <li>{t(legacyMigrationMode === "restart-or-immediate" ? "execution.migrationConfirmSwitchOnRestart" : "execution.migrationConfirmSwitch")}</li>
          <li>{t("execution.migrationConfirmRollback")}</li>
        </ol>
        {legacyMigrationMode !== "immediate" && (
          <p className="migration-confirmation-note" id="migration-switch-now-consequence">{t("execution.migrationSwitchNowConsequence")}</p>
        )}
        <div className="migration-confirmation-actions">
          <button className="button secondary" onClick={model.migration.closeMigrationConfirmation} ref={model.migration.migrationCancelRef} type="button">{t("execution.migrationCancel")}</button>
          <button
            aria-describedby={legacyMigrationMode === "immediate" ? undefined : "migration-switch-now-consequence"}
            className={legacyMigrationMode === "restart-or-immediate" ? "button secondary" : "button primary"}
            disabled={!canMigrateLegacy}
            onClick={() => void model.migration.confirmMigration("migrate-from-legacy")}
            type="button"
          >
            {t(legacyMigrationMode === "immediate" ? "execution.migrationContinue" : "execution.migrationSwitchNow")}
          </button>
          {legacyMigrationMode === "restart-or-immediate" && (
            <button className="button primary" disabled={!canMigrateLegacy} onClick={() => void model.migration.confirmMigration("migrate-from-legacy-on-restart")} type="button">{t("execution.migrationSwitchOnRestart")}</button>
          )}
        </div>
      </section>
    </div>
  );
}

export function LegacyTrayConflict({ model }: PartProps) {
  const { t } = useI18n();
  const { legacyTrayResolution } = model.legacy;
  if (!legacyTrayResolution) return null;
  return (
    <div className="legacy-tray-conflict" data-kind={legacyTrayResolution.kind} data-legacy-tray-conflict data-prominent-exception>
      <div className="legacy-tray-conflict-copy">
        <span className="legacy-tray-conflict-icon"><ShieldAlert aria-hidden="true" size={20} /></span>
        <div>
          <strong>{t(legacyTrayResolution.titleKey)}</strong>
          <p>{t(legacyTrayResolution.descriptionKey)}</p>
        </div>
      </div>
      <div className="legacy-tray-conflict-actions">
        <button className="button secondary" disabled={model.legacy.legacyTrayBusy !== null} onClick={() => void model.service.refresh()} type="button">
          <RefreshCw aria-hidden="true" size={16} /> {t("execution.legacyTrayCheckAgain")}
        </button>
        {legacyTrayResolution.canRequestExit && (
          <button className="button primary" disabled={model.legacy.legacyTrayBusy !== null} onClick={() => void model.legacy.exitLegacyTray()} type="button">
            <LogOut aria-hidden="true" size={16} /> {t("execution.legacyTrayExit")}
          </button>
        )}
        {legacyTrayResolution.canDisableStartup && (
          <button className="button primary" disabled={model.legacy.legacyTrayBusy !== null} onClick={() => void model.legacy.disableLegacyTrayStartup()} type="button">
            <PowerOff aria-hidden="true" size={16} /> {t("execution.legacyTrayDisableAutostart")}
          </button>
        )}
      </div>
    </div>
  );
}

const noticeIcons = {
  "appinit-conflict": ShieldAlert,
  "configuration-drift": Wrench,
  "foreign-service": ShieldAlert,
  "legacy-service": AlertTriangle,
  "legacy-service-foreign": ShieldAlert,
  "legacy-service-uncertain": AlertTriangle,
  migration: Upload,
  "profile-mismatch": FileClock,
  repair: Wrench,
  "removal-pending": Trash2,
  "restart-pending": RefreshCw,
  upgrade: Upload,
} satisfies Record<ServiceSummaryNoticeKind, typeof ShieldAlert>;

export function ServiceSummaryNotice({ model }: PartProps) {
  const { t } = useI18n();
  const { notice } = model.service.serviceSummary;
  if (!notice || model.legacy.legacyTrayResolution) return null;
  const Icon = noticeIcons[notice.kind];
  return (
    <div className="service-summary-notice" data-kind={notice.kind} data-prominent-exception>
      <Icon aria-hidden="true" size={19} />
      <div className="service-summary-notice-copy">
        <strong>{t(notice.titleKey)}</strong>
        {notice.descriptionKey && <p>{t(notice.descriptionKey)}</p>}
      </div>
    </div>
  );
}

export function ServiceSummaryNoticeAndActions({ model }: PartProps) {
  return (
    <>
      <ServiceSummaryNotice model={model} />
      <ServiceSummaryActions model={model} />
    </>
  );
}

export function ServiceSummaryActions({ model }: PartProps) {
  return <div className="service-summary-actions"><ServiceSummaryButtons model={model} /></div>;
}

export function ServiceSummaryButtons({ model }: PartProps) {
  const { t } = useI18n();
  return model.service.serviceSummary.actions.map((action) => (
    <button
      className={`button ${action.tone === "primary" ? "primary" : "secondary"}${action.tone === "danger" ? " danger" : ""}`}
      disabled={!action.enabled}
      key={action.command}
      onClick={() => model.service.runSummaryAction(action.command)}
      ref={action.command === "migrate-from-legacy" ? model.migration.migrationTriggerRef : undefined}
      type="button"
    >
      {model.service.serviceBusy === action.command ? t("execution.serviceWorking") : t(action.labelKey)}
    </button>
  ));
}

export function ServicePackageNotice({ model }: PartProps) {
  const { t } = useI18n();
  const { servicePackageNotice } = model.service;
  if (!servicePackageNotice) return null;
  return (
    <div className="service-package-notice" role="status" data-service-package={servicePackageNotice.kind} data-prominent-exception>
      <span className="service-package-notice-icon"><ShieldAlert aria-hidden="true" size={20} /></span>
      <div>
        <strong>{t(servicePackageNotice.titleKey)}</strong>
        <p>{t(servicePackageNotice.descriptionKey)}</p>
      </div>
    </div>
  );
}

export function SystemInjectionButton({ model, inline = false }: PartProps & { inline?: boolean }) {
  const { t } = useI18n();
  const { systemInjectionAction, runSystemInjectionAction } = model.service;
  return (
    <button
      className={`button ${systemInjectionAction.intent === "stop" ? "secondary" : "primary"}${inline ? "" : " system-injection-action"}`}
      disabled={!systemInjectionAction.enabled}
      onClick={runSystemInjectionAction}
      type="button"
    >
      {t(systemInjectionAction.labelKey)}
    </button>
  );
}

export function SystemServiceDetails({ model }: PartProps) {
  const { t } = useI18n();
  const { status, systemInjectionAction, profileIndicator, serviceStateText } = model.service;
  return (
    <dl className="detail-list">
      <div><dt>{t("execution.openServiceStatus")}</dt><dd>{systemInjectionAction.state === "active" ? <Check className="success" size={17} /> : systemInjectionAction.state === "inactive" ? <PowerOff className="neutral-status" size={17} /> : <AlertTriangle className="warning" size={17} />}<span>{serviceStateText}</span></dd></div>
      <div><dt>{t("execution.profileGeneration")}</dt><dd>{profileIndicator.kind === "matched" ? <Check className="success" size={17} /> : profileIndicator.kind === "service-off" ? <PowerOff className="neutral-status" size={17} /> : <AlertTriangle className="warning" size={17} />}<span>{t(profileIndicator.labelKey)}</span></dd></div>
      <div><dt>{t("execution.appInit")}</dt><dd>{status?.registryModeDetected ? <ShieldAlert className="warning" size={17} /> : <Check className="success" size={17} />}<span>{status?.registryModeDetected ? t("execution.entryDetected") : t("profiles.disabled")}</span></dd></div>
    </dl>
  );
}

export function SystemServiceControls({ model }: PartProps) {
  const { t } = useI18n();
  const { executionView, serviceBusy } = model.service;
  return (
    <div className="service-controls">
      <div>
        <strong>{t("execution.openServiceControlTitle")}</strong>
        <p>{t("execution.openServiceControlDescription")}</p>
        {executionView.serviceBinaryPath && (
          <div className="service-path">
            <code title={executionView.serviceBinaryPath}>{executionView.serviceBinaryPath}</code>
            <button className="button secondary" onClick={() => void model.service.revealServiceLocation()} type="button">
              <FolderOpen aria-hidden="true" size={16} /> {t("execution.revealSystemService")}
            </button>
          </div>
        )}
        {executionView.serviceWarnings.map((warning) => <p className="warning-text" key={warning.kind}>{t(warning.titleKey)}</p>)}
      </div>
      <div className="service-actions">
        <button className="button secondary" disabled={!executionView.canInstall} onClick={() => void model.service.manageService("install")} type="button">{serviceBusy === "install" ? t("execution.serviceWorking") : t("execution.serviceInstall")}</button>
        <button className="button secondary" disabled={!executionView.canStart} onClick={() => void model.service.manageService("start")} type="button">{serviceBusy === "start" ? t("execution.serviceWorking") : t("execution.serviceStart")}</button>
        {executionView.serviceNeedsUpgrade && <button className="button secondary" disabled={!executionView.canUpgrade} onClick={() => void model.service.manageService("upgrade")} type="button">{serviceBusy === "upgrade" ? t("execution.serviceWorking") : t("execution.serviceUpgrade")}</button>}
        {executionView.serviceNeedsRepair && <button className="button secondary" disabled={!executionView.canRepair} onClick={() => void model.service.manageService("repair")} type="button">{serviceBusy === "repair" ? t("execution.serviceWorking") : t("execution.serviceRepair")}</button>}
        <button className="button secondary danger" disabled={!executionView.canRemove} onClick={() => void model.service.manageService("remove")} type="button">{serviceBusy === "remove" ? t("execution.serviceWorking") : t("execution.serviceRemove")}</button>
      </div>
    </div>
  );
}

export function LegacyServiceControls({ model }: PartProps) {
  const { t } = useI18n();
  const { legacyService } = model.legacy;
  const { executionView, serviceBusy } = model.service;
  if (!legacyService) return null;
  return (
    <div className="service-controls legacy-service-controls" data-service-backend="legacy-mactray">
      <div>
        <strong>{t("execution.legacyServiceTitle")}</strong>
        <p>{t("execution.legacyServiceDescription")}</p>
        <span>{`${t(`execution.servicePresence.${legacyService.presence}`)} · ${t(`execution.serviceState.${legacyService.state}`)}`}</span>
        {legacyService.registryConflict && <p className="warning-text">{t("execution.serviceRegistryConflict")}</p>}
        {legacyService.presence === "foreign" && <p className="warning-text">{t("execution.legacyServiceForeignDescription")}</p>}
        {legacyService.presence === "inaccessible" && <p className="warning-text">{t("execution.legacyServiceUncertainDescription")}</p>}
      </div>
      <div className="service-actions">
        <button className="button secondary" disabled={!executionView.canMigrateLegacy} onClick={() => model.migration.openMigrationConfirmation(model.migration.migrationDetailTriggerRef)} ref={model.migration.migrationDetailTriggerRef} type="button">{isLegacyMigration(serviceBusy) ? t("execution.serviceWorking") : t(executionView.legacyMigrationMode === "restart-pending" ? "execution.migrationSwitchNow" : "execution.migrateLegacy")}</button>
        <button className="button secondary danger" disabled={!executionView.canRemoveLegacy} onClick={() => void model.service.manageService("remove-legacy")} type="button">{serviceBusy === "remove-legacy" ? t("execution.serviceWorking") : t("execution.removeLegacy")}</button>
      </div>
    </div>
  );
}

export function RegisteredTargetsBody({ model }: PartProps) {
  const { t } = useI18n();
  const { status } = model.service;
  return (
    <div className="registered-launchers">
      <div className="registered-heading"><button className="button secondary" disabled={!status?.injectionReady || !status.sessionTargets.length} onClick={() => void model.targets.launchAll()} type="button"><Play aria-hidden="true" size={16} /> {t("execution.launchRegistered")}</button></div>
      {status?.sessionTargets.length ? <ul>{status.sessionTargets.map((entry) => <li key={entry.target}><code>{entry.target}</code><button aria-label={t("execution.removeTarget", { name: entry.target })} className="icon-button" onClick={() => void model.targets.remove(entry.target)} type="button"><Trash2 aria-hidden="true" size={16} /></button></li>)}</ul> : <p className="empty-state">{t("execution.noRegistered")}</p>}
    </div>
  );
}

export function ManualLaunchBody({ model }: PartProps) {
  const { t } = useI18n();
  const { status } = model.service;
  const { target, visibleCandidates } = model.targets;
  return (
    <>
      <div className="process-picker">
        <div className="process-picker-heading">
          <strong>{t("execution.processListTitle")}</strong>
          <div className="process-picker-tools">
            <input aria-label={t("execution.processListFilter")} className="process-picker-filter" onChange={(event) => model.targets.setCandidateFilter(event.target.value)} placeholder={t("execution.processListFilter")} type="search" value={model.targets.candidateFilter} />
            <button className="button secondary" onClick={() => void model.targets.loadCandidates()} type="button"><RefreshCw aria-hidden="true" size={16} /> {t("execution.processListRefresh")}</button>
          </div>
        </div>
        {visibleCandidates.length ? (
          <ul className="process-picker-list">
            {visibleCandidates.map((candidate) => (
              <li key={candidate.pid}>
                <label className="process-picker-row">
                  <input checked={target === candidate.path} name="manual-launch-candidate" onChange={() => model.targets.setTarget(candidate.path)} type="radio" value={candidate.path} />
                  <strong>{candidate.name}</strong>
                  {candidate.windowTitle && <span className="process-picker-window">{candidate.windowTitle}</span>}
                  <span className="process-picker-pid">{t("execution.processPid", { pid: candidate.pid })}</span>
                </label>
              </li>
            ))}
          </ul>
        ) : (
          <p className="empty-state">{t("execution.processListEmpty")}</p>
        )}
      </div>
      <div className="manual-launcher">
        <div className="target-picker">
          <span>{t("execution.browseFallback")}</span>
          <div className="target-selection" data-empty={!target}>
            <FileCode2 aria-hidden="true" size={22} />
            <div>
              <strong>{model.targets.targetName || t("execution.noExecutableSelected")}</strong>
              {target && <code title={target}>{target}</code>}
            </div>
            <button className="button secondary" onClick={() => void model.targets.chooseTarget()} type="button"><FolderOpen aria-hidden="true" size={17} /> {target ? t("execution.changeExecutable") : t("execution.chooseExecutable")}</button>
          </div>
        </div>
        <label><span>{t("execution.arguments")}</span><textarea onChange={(event) => model.targets.setArgumentsText(event.target.value)} placeholder={t("execution.argumentsPlaceholder")} rows={3} value={model.targets.argumentsText} /></label>
        <div className="manual-actions"><button className="button secondary" disabled={!status?.injectionReady || !target.trim()} onClick={() => void model.targets.register()} type="button"><UserPlus aria-hidden="true" size={17} /> {t("execution.register")}</button><button className="button primary" disabled={!status?.manualLauncherAvailable || !target.trim()} onClick={() => void model.targets.launch()} type="button"><Play aria-hidden="true" size={17} /> {t("execution.launch")}</button></div>
      </div>
    </>
  );
}

export function ExecutionMessages({ model }: PartProps) {
  return (
    <>
      {model.messages.message && <p className="success-message">{model.messages.message}</p>}
      {model.messages.error && <p className="inline-error"><AlertTriangle aria-hidden="true" size={15} /> {model.messages.error}</p>}
    </>
  );
}

export function RunProfilePendingNotice({ model }: PartProps) {
  const { t } = useI18n();
  const { status, systemInjectionAction, serviceBusy } = model.service;
  if (status?.runProfilePublication !== "pending") return null;
  const running = systemInjectionAction.intent === "stop";
  return (
    <div className="run-profile-pending" role="status" data-run-profile-pending>
      <span className="run-profile-pending-icon"><FileClock aria-hidden="true" size={20} /></span>
      <div>
        <strong>{t(running ? "execution.runProfilePendingRunningTitle" : "execution.runProfilePendingStoppedTitle")}</strong>
        <p>{t(running ? "execution.runProfilePendingRunningDescription" : "execution.runProfilePendingStoppedDescription")}</p>
      </div>
      <button className="button designate" disabled={serviceBusy !== null} onClick={() => void model.service.republishRunProfile()} type="button">
        <Upload aria-hidden="true" size={16} /> {t(serviceBusy === "republish-profile" ? "profiles.applyingToService" : "profiles.applyToService")}
      </button>
    </div>
  );
}
