import type { AdvancedProfile } from "../../app/model";
import { Hint } from "../../components/Hint";
import { structuredSettings, type SettingDefinition } from "../../generated/settings";
import type { I18nValue } from "../../i18n/i18n";
import { BoldSubstitutionPairEditor } from "./BoldSubstitutionPairEditor";
import { boldPairsRequired } from "./boldSubstitution";
import { FontSubstitutionEditor } from "./FontSubstitutionEditor";
import type { ListKind } from "./ListsEditor";
import { SchemaSettings } from "./SchemaSettings";
import { UnityGamePicker } from "./UnityGamePicker";

interface AdvancedSettingsProps {
  settings: ReadonlyArray<SettingDefinition>;
  values: Readonly<Record<string, number>>;
  savedValues?: Readonly<Record<string, number>>;
  dirtyKeys: ReadonlyArray<string>;
  advanced: AdvancedProfile;
  fontFamilies: ReadonlyArray<string>;
  fontOptionLabel: (font: string) => string;
  onSettingChange: (settingId: string, value: number) => void;
  onSettingPreview: (settingId: string, value: number) => void;
  onAdvancedChange: (profile: AdvancedProfile) => void;
  onAdvancedCommit: (profile: AdvancedProfile) => void;
  /* The games "selected games only" applies to, and the way to the
     exclusion list "all games" consults; both live in the profile's lists. */
  unityGames: ReadonlyArray<string>;
  onUnityGamesChange: (games: ReadonlyArray<string>) => void;
  onOpenList: (kind: ListKind) => void;
  t: I18nValue["t"];
}

interface AdvancedSectionProps {
  advanced: AdvancedProfile;
  onChange: (profile: AdvancedProfile) => void;
  onCommit: (profile: AdvancedProfile) => void;
  t: I18nValue["t"];
}

const updateVector = (values: ReadonlyArray<number>, index: number, value: number) =>
  values.map((current, currentIndex) => currentIndex === index ? value : current);

const colorValue = (value: number) => `#${value.toString(16).padStart(6, "0")}`;

function ShadowSettings({ advanced, onChange, onCommit, t }: AdvancedSectionProps) {
  const shadow = advanced.shadow;
  const { offset, alpha, color } = structuredSettings.shadow;

  return (
    <fieldset>
      <legend><Hint content={t("advanced.shadowHelp")}>{t("advanced.shadow")}</Hint></legend>
      <label className="checkbox-row">
        <input
          checked={shadow !== null}
          onChange={(event) => onCommit({
            ...advanced,
            shadow: event.target.checked
              ? { offsetX: 1, offsetY: 1, darkAlpha: 4, darkColor: 0, lightAlpha: 4, lightColor: 0 }
              : null,
          })}
          type="checkbox"
        /> {t("advanced.enableCustom")}
      </label>
      {shadow && (
        <div className="advanced-grid">
          {[offset, alpha].flatMap(({ min, max, fields }) => fields.map((key) => (
            <label key={key}>
              <span>{t(`advanced.${key}`)}</span>
              <input
                max={max}
                min={min}
                onBlur={() => onCommit(advanced)}
                onChange={({ target }) => target.validity.valid && onChange({ ...advanced, shadow: { ...shadow, [key]: Number(target.value) } })}
                type="number"
                value={shadow[key]}
              />
            </label>
          )))}
          {color.fields.map((key) => (
            <label key={key}>
              <span>{t(`advanced.${key}`)}</span>
              <input
                onChange={(event) => onCommit({ ...advanced, shadow: { ...shadow, [key]: Number.parseInt(event.target.value.slice(1), 16) } })}
                type="color"
                value={colorValue(shadow[key])}
              />
            </label>
          ))}
        </div>
      )}
    </fieldset>
  );
}

function LcdFilterSettings({ advanced, onChange, onCommit, t }: AdvancedSectionProps) {
  const weights = advanced.lcdFilterWeight;
  return (
    <fieldset>
      <legend><Hint content={t("advanced.lcdWeightHelp")}>{t("advanced.lcdWeight")}</Hint></legend>
      <label className="checkbox-row">
        <input
          checked={weights !== null}
          onChange={(event) => onCommit({ ...advanced, lcdFilterWeight: event.target.checked ? [...structuredSettings.lcdFilterWeight.default] : null })}
          type="checkbox"
        /> {t("advanced.enableCustom")}
      </label>
      {weights && (
        <div className="vector-grid">
          {weights.map((value, index) => (
            <label key={index}>
              <span>{index + 1}</span>
              <input
                max={structuredSettings.lcdFilterWeight.max}
                min={structuredSettings.lcdFilterWeight.min}
                onBlur={() => onCommit(advanced)}
                onChange={({ target }) => target.validity.valid && onChange({ ...advanced, lcdFilterWeight: updateVector(weights, index, Number(target.value)) })}
                type="number"
                value={value}
              />
            </label>
          ))}
        </div>
      )}
    </fieldset>
  );
}

function PixelLayoutSettings({ advanced, onChange, onCommit, t }: AdvancedSectionProps) {
  const pixelLayout = advanced.pixelLayout;
  const labels = structuredSettings.pixelLayout.fields;
  return (
    <fieldset>
      <legend><Hint content={t("advanced.pixelLayoutHelp")}>{t("advanced.pixelLayout")}</Hint></legend>
      <label className="checkbox-row">
        <input
          checked={pixelLayout !== null}
          onChange={(event) => onCommit({ ...advanced, pixelLayout: event.target.checked ? [...structuredSettings.pixelLayout.default] : null })}
          type="checkbox"
        /> {t("advanced.enableCustom")}
      </label>
      {pixelLayout && (
        <div className="vector-grid">
          {pixelLayout.map((value, index) => (
            <label key={labels[index]}>
              <span>{labels[index]}</span>
              <input
                max={structuredSettings.pixelLayout.max}
                min={structuredSettings.pixelLayout.min}
                onBlur={() => onCommit(advanced)}
                onChange={({ target }) => target.validity.valid && onChange({ ...advanced, pixelLayout: updateVector(pixelLayout, index, Number(target.value)) })}
                type="number"
                value={value}
              />
            </label>
          ))}
        </div>
      )}
    </fieldset>
  );
}

function RoutingSettings({
  advanced,
  fontFamilies,
  fontOptionLabel,
  onCommit,
  t,
  values,
}: AdvancedSectionProps & Pick<AdvancedSettingsProps, "fontFamilies" | "fontOptionLabel" | "values">) {
  return (
    <>
      <fieldset className="advanced-text-fields">
        <legend><Hint content={t("advanced.fontSubstitutesHelp")}>{t("advanced.fontSubstitutes")}</Hint></legend>
        <FontSubstitutionEditor advanced={advanced} fontFamilies={fontFamilies} fontOptionLabel={fontOptionLabel} onCommit={onCommit} t={t} />
      </fieldset>
      {boldPairsRequired(values) && (
        <fieldset className="advanced-text-fields">
          <legend><Hint content={t("advanced.boldSubstitutionPairsHelp")}>{t("advanced.boldSubstitutionPairs")}</Hint></legend>
          <BoldSubstitutionPairEditor advanced={advanced} fontFamilies={fontFamilies} fontOptionLabel={fontOptionLabel} onCommit={onCommit} t={t} />
        </fieldset>
      )}
    </>
  );
}

export function AdvancedSettings({
  settings,
  values,
  savedValues,
  dirtyKeys,
  advanced,
  fontFamilies,
  fontOptionLabel,
  onSettingChange,
  onSettingPreview,
  onAdvancedChange,
  onAdvancedCommit,
  unityGames,
  onUnityGamesChange,
  onOpenList,
  t,
}: AdvancedSettingsProps) {
  const sectionProps = { advanced, onChange: onAdvancedChange, onCommit: onAdvancedCommit, t };
  const unityMode = values.unity_font_hook ?? 0;
  return (
    <>
      <SchemaSettings dirtyKeys={dirtyKeys} onChange={onSettingChange} onPreviewChange={onSettingPreview} savedValues={savedValues} settings={settings} t={t} values={values} />
      {unityMode === 1 && <UnityGamePicker games={unityGames} onChange={onUnityGamesChange} t={t} />}
      {unityMode === 2 && (
        <p className="unity-hook-notice" role="note">{t("advanced.unityHookMostNotice")}</p>
      )}
      {unityMode === 3 && (
        <div className="unity-hook-notice warning-text" role="note">
          <p>{t("advanced.unityHookAllWarning")}</p>
          <p className="unity-hook-actions">
            <span>{t("advanced.unityExcludeHint", { group: t("group.lists.label"), list: t("list.unityExcludeGames.label") })}</span>
            <button className="button secondary" onClick={() => onOpenList("unityExcludeGames")} type="button">{t("advanced.unityOpenExcludeList")}</button>
          </p>
        </div>
      )}
      <div className="advanced-editor">
        <ShadowSettings {...sectionProps} />
        <LcdFilterSettings {...sectionProps} />
        <PixelLayoutSettings {...sectionProps} />
        <RoutingSettings {...sectionProps} fontFamilies={fontFamilies} fontOptionLabel={fontOptionLabel} values={values} />
      </div>
    </>
  );
}
