import { useI18n } from "../../i18n/i18n";
import { FileInput, FileOutput, FolderOpen, Save, SaveAll, SlidersHorizontal } from "lucide-react";
import { runtime } from "../../app/runtimeAdapter";
import { CurrentFileSummary, FileDeleteDialog, FileNameDialog, DesignateAction, FileMessages, ProfileDeleteAction, RunProfileBadge } from "../../features/files/FileParts";
import { THUMBNAIL_SAMPLE_TEXT, useFileSettingsModel } from "../../features/files/useFileSettingsModel";

interface ClassicFilesProps {
  onEditInTuner?: () => void;
}

export function ClassicFiles({ onEditInTuner }: ClassicFilesProps) {
  const model = useFileSettingsModel({ onEditInTuner });
  const { t } = useI18n();
  const { profile } = model.document;
  const { profiles, thumbnails } = model.profiles;
  const { legacy } = model.legacy;
  const { busy } = model.files;

  return (
    <section className="page view-enter" aria-labelledby="files-title">
      <header className="page-header">
        <div><h1 id="files-title">{t("nav.profiles")}</h1><p>{t("files.subtitle")}</p></div>
        <div className="header-actions">
          <button className="button" disabled={busy !== null} onClick={() => void model.files.chooseImport()} type="button"><FileInput aria-hidden="true" size={17} /> {busy === "import" ? t("files.importing") : t("files.chooseImport")}</button>
        </div>
      </header>

      {legacy && (
        <section className="legacy-import-banner" aria-labelledby="legacy-import-title">
          <FileInput aria-hidden="true" size={22} />
          <div>
            <h2 id="legacy-import-title">{t("files.detectedTitle")}</h2>
            <p>{t("files.detectedDescription", { name: legacy.name })}</p>
            <code title={legacy.path}>{legacy.path}</code>
          </div>
          <button className="button primary" disabled={busy !== null} onClick={() => void model.legacy.importFrom(legacy.path)} type="button">
            {busy === "import" ? t("files.importing") : t("files.importDetected")}
          </button>
        </section>
      )}

      <section className="section-block" aria-labelledby="profile-select-title">
        <div className="section-heading"><div><h2 id="profile-select-title">{t("profiles.select")}</h2><p>{t("files.selectDescription")}</p></div></div>
        <ul className="profile-grid">
          {profiles.map((entry) => {
            const selected = profile?.path === entry.path;
            const thumbnail = thumbnails.get(entry.path) ?? null;
            return (
              <li className="profile-card" {...model.profiles.runProfileAttributes(entry)} data-selected={selected} key={entry.path}>
                <button aria-pressed={selected} className="profile-card-select" disabled={busy !== null} onClick={() => void model.profiles.chooseProfile(entry.path)} type="button">
                  <span className="profile-card-thumb">
                    {thumbnail
                      ? <img alt={t("files.thumbnailAlt", { name: entry.name })} loading="lazy" src={runtime().previewImageUrl(thumbnail.imagePath)} />
                      : <span aria-hidden="true" className="profile-card-thumb-fallback">{THUMBNAIL_SAMPLE_TEXT}</span>}
                  </span>
                  <span className="profile-card-title">
                    <strong>{entry.name}</strong>
                    <RunProfileBadge entry={entry} model={model} />
                  </span>
                  <code title={entry.path}>{entry.displayPath}</code>
                </button>
                <div className="profile-card-actions">
                  <ProfileDeleteAction entry={entry} model={model} />
                  <button className="text-action" disabled={busy !== null} onClick={() => void model.profiles.editInTuner(entry.path)} type="button"><SlidersHorizontal aria-hidden="true" size={14} /> {t("files.editInTuner")}</button>
                </div>
              </li>
            );
          })}
        </ul>
      </section>

      <section className="section-block" aria-labelledby="current-file-title">
        <div className="section-heading"><div><h2 id="current-file-title">{t("files.currentTitle")}</h2><p>{t("files.currentDescription")}</p></div></div>
        <div className="selected-file-area">
          <div className="selected-file-summary" data-empty={!profile}>
            <FolderOpen aria-hidden="true" size={22} />
            <div><strong><CurrentFileSummary model={model} variant="editing" /></strong>{profile && <div className="selected-file-path"><CurrentFileSummary model={model} /><button aria-label={t("files.reveal")} className="icon-button" disabled={busy !== null} onClick={() => void model.files.revealCurrentProfile()} title={t("files.reveal")} type="button"><FolderOpen aria-hidden="true" size={15} /></button></div>}</div>
          </div>
        </div>
        {profile && !profile.canSave && <p className="file-save-warning">{t("files.readOnly")}</p>}
        <details className="file-details">
          <summary>{model.document.detailsSummary}</summary>
          <dl className="detail-list compact-details">
            <div><dt>{t("files.encoding")}</dt><dd><CurrentFileSummary model={model} variant="raw-encoding" /></dd></div>
            <div><dt>{t("files.lineEnding")}</dt><dd><CurrentFileSummary model={model} variant="line-ending" /></dd></div>
            <div><dt>{t("files.unsaved")}</dt><dd><CurrentFileSummary model={model} variant="unsaved" /></dd></div>
          </dl>
        </details>
        <div className="file-primary-actions">
          <button className="button secondary" disabled={!model.document.canSave} onClick={() => void model.document.save()} type="button"><Save aria-hidden="true" size={17} /> {busy === "save" ? t("profiles.saving") : t("profiles.save")}</button>
          <div className="file-save-as"><button className="button secondary" disabled={!model.files.canDuplicate} onClick={() => model.files.setNameDialogOpen(true)} type="button"><SaveAll aria-hidden="true" size={16} /> {t("files.saveAs")}</button></div>
          <button className="button secondary" disabled={!profile || busy !== null} onClick={() => void model.files.exportIni()} type="button"><FileOutput aria-hidden="true" size={17} /> {busy === "export" ? t("files.exporting") : t("files.chooseExport")}</button>
          <DesignateAction model={model} />
        </div>
      </section>

      <FileNameDialog model={model} />
      <FileDeleteDialog model={model} />
      <FileMessages model={model} />
    </section>
  );
}
