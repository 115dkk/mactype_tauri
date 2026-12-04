import { Trash2 } from "lucide-react";
import { useEffect, useRef, type KeyboardEvent as ReactKeyboardEvent } from "react";
import { useI18n } from "../i18n/i18n";

interface ProfileDeleteDialogProps {
  busy: boolean;
  name: string;
  /* The profile is the document open in the editor, which the run profile
     replaces once the file goes. */
  open: boolean;
  /* The open document carries edits that were never saved. */
  unsaved: boolean;
  onCancel: () => void;
  onConfirm: () => void;
}

export function ProfileDeleteDialog({ busy, name, open, unsaved, onCancel, onConfirm }: ProfileDeleteDialogProps) {
  const { t } = useI18n();
  const cancelRef = useRef<HTMLButtonElement>(null);

  // Cancel takes the first focus so Enter alone never deletes anything.
  useEffect(() => {
    const trigger = document.activeElement;
    cancelRef.current?.focus();
    return () => {
      if (trigger instanceof HTMLElement && trigger.isConnected) trigger.focus();
    };
  }, []);

  const handleKeyDown = (event: ReactKeyboardEvent<HTMLElement>) => {
    if (event.key === "Escape") {
      event.preventDefault();
      if (!busy) onCancel();
      return;
    }
    if (event.key !== "Tab") return;
    const focusable = [...event.currentTarget.querySelectorAll<HTMLButtonElement>("button:not(:disabled)")];
    const first = focusable[0];
    const last = focusable.at(-1);
    if (!first || !last) return;
    if (event.shiftKey && document.activeElement === first) {
      event.preventDefault();
      last.focus();
    } else if (!event.shiftKey && document.activeElement === last) {
      event.preventDefault();
      first.focus();
    }
  };

  return (
    <div className="confirmation-backdrop">
      <section
        aria-describedby="profile-delete-dialog-description"
        aria-labelledby="profile-delete-dialog-title"
        aria-modal="true"
        className="profile-delete-dialog"
        onKeyDown={handleKeyDown}
        role="alertdialog"
      >
        <h2 id="profile-delete-dialog-title">{t("files.deleteConfirmTitle", { name })}</h2>
        <p id="profile-delete-dialog-description">{t("files.deleteConfirmDescription")}</p>
        {/* Separate elements, not a joining space: CJK sentences end in a full-width stop and take no space after it. */}
        {open && (
          <div className="profile-delete-dialog-note">
            <p>{t("files.deleteConfirmOpen")}</p>
            {unsaved && <p>{t("files.deleteConfirmUnsaved")}</p>}
          </div>
        )}
        <div className="profile-delete-dialog-actions">
          <button className="button secondary" disabled={busy} onClick={onCancel} ref={cancelRef} type="button">{t("common.cancel")}</button>
          <button className="button danger" disabled={busy} onClick={onConfirm} type="button"><Trash2 aria-hidden="true" size={16} /> {busy ? t("files.deleting") : t("files.deleteConfirm")}</button>
        </div>
      </section>
    </div>
  );
}
