import assert from "node:assert/strict";
import { test } from "node:test";
import { commandDetail, operationErrorMessage } from "../src/app/operationError.ts";

test("command codes select messages without interpreting the detail", () => {
  const t = key => key;
  const detail = "control-center-installation-required: raw detail";
  for (const [code, expected] of Object.entries({
    "installation-required": "execution.servicePackageNotInstalledDescription",
    "installation-incomplete": "execution.servicePackageIncompleteDescription",
    "installation-untrusted": "execution.servicePackageUntrustedDescription",
    "default-profile-missing": "execution.defaultProfileMissing",
    "default-profile-invalid": "execution.defaultProfileInvalid",
    "run-profile-protected": "files.deleteRunProfile",
    "run-profile-unknown": "files.deleteRunProfileUnknown",
    "internal-operation-failed": "fallback",
    "installation-not-found": detail,
    "other": detail,
  })) {
    assert.equal(operationErrorMessage({ code, detail }, t, "fallback"), expected);
  }
  assert.equal(operationErrorMessage(new Error(detail), t), detail);
  assert.throws(() => commandDetail({ code: "installation-not-found", detail }), {
    code: "installation-not-found", detail, message: detail,
  });
});
