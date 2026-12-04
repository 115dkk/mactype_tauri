# Dialog

A modal `profile-name-dialog` over a `confirmation-backdrop`: a title, one sentence of consequence, the field, a live validation line and the actions.

- The dialog is `role="dialog"` with `aria-modal`, traps Tab, closes on Escape and returns focus to its trigger. The field is focused and selected on open.
- The validation message is `aria-live="polite"` and names the problem ("A profile with that name already exists."); the submit button stays disabled while the name is invalid.
- Actions sit at the trailing edge: `button secondary` Cancel, then the one `button primary`.
- Only floating layers take `shadow-window`; the dialog is one of them.

## Delete confirmation

`profile-delete-dialog` shares the box and the action row, and asks one question.

- It is `role="alertdialog"` with only its title and the two actions: no consequence sentence, no aside. The title states what will happen, so the answer is a plain OK.
- Cancel takes the first focus, so Enter alone never deletes anything; Escape cancels.
- The confirming action is `button danger` with the `Trash2` icon, labelled OK ("확인"); the red and the icon carry the weight.
- Every skin restyles it exactly as it restyles the Save as dialog.
- In Korean the title is a statement of what happens ("Recent 프로필을 삭제합니다."), never a bare noun phrase that leaves the reader asking what to do, and never a question.
