# Dialog

A modal `profile-name-dialog` over a `confirmation-backdrop`: a title, one sentence of consequence, the field, a live validation line and the actions.

- The dialog is `role="dialog"` with `aria-modal`, traps Tab, closes on Escape and returns focus to its trigger. The field is focused and selected on open.
- The validation message is `aria-live="polite"` and names the problem ("A profile with that name already exists."); the submit button stays disabled while the name is invalid.
- Actions sit at the trailing edge: `button secondary` Cancel, then the one `button primary`.
- Only floating layers take `shadow-window`; the dialog is one of them.

## Delete confirmation

`profile-delete-dialog` shares the box and the action row, and confirms a destructive step.

- It is `role="alertdialog"`, described by its consequence sentence. Cancel takes the first focus, so Enter alone never deletes anything; Escape cancels.
- The confirming action is `button danger` with the `Trash2` icon and names the outcome ("Move to Recycle Bin"), not a bare "OK".
- `profile-delete-dialog-note` carries the warning-bordered aside that only some targets need, such as the open document losing its unsaved changes.
- Every skin restyles it exactly as it restyles the Save as dialog; Console fills the note with `color-surface` because its dialog already sits on `color-surface-subtle`.
- In Korean the title is the action name ("Recent 프로필 삭제"), never a question.
