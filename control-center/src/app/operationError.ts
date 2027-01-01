import type { I18nValue, MessageKey } from "../i18n/i18n";

const messages = {
  "installation-required": "execution.servicePackageNotInstalledDescription",
  "installation-incomplete": "execution.servicePackageIncompleteDescription",
  "installation-untrusted": "execution.servicePackageUntrustedDescription",
  "default-profile-missing": "execution.defaultProfileMissing",
  "default-profile-invalid": "execution.defaultProfileInvalid",
  "run-profile-protected": "files.deleteRunProfile",
  "run-profile-unknown": "files.deleteRunProfileUnknown",
} satisfies Record<string, MessageKey>;

export interface CommandError {
  code: keyof typeof messages | "internal-operation-failed" | "installation-not-found" | "other";
  detail: string;
}

export function commandError(code: CommandError["code"], detail: string) {
  return Object.assign(new Error(detail), { code, detail });
}

function knownCode(code: unknown): code is keyof typeof messages {
  return typeof code === "string" && Object.hasOwn(messages, code);
}

export function commandDetail(caught: unknown): never {
  if (caught && typeof caught === "object" && "detail" in caught && typeof caught.detail === "string") {
    throw Object.assign(new Error(caught.detail), caught);
  }
  throw caught;
}

export function operationErrorMessage(
  caught: unknown,
  t: I18nValue["t"],
  internalMessage: MessageKey = "execution.operationFailed",
): string {
  if (caught && typeof caught === "object" && "code" in caught && "detail" in caught && typeof caught.detail === "string") {
    if (caught.code === "internal-operation-failed") return t(internalMessage);
    return knownCode(caught.code) ? t(messages[caught.code]) : caught.detail;
  }
  return caught instanceof Error ? caught.message : String(caught);
}
