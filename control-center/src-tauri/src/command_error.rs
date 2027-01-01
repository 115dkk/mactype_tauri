use serde::Serialize;

#[derive(Clone, Copy, Debug, Eq, PartialEq, Serialize)]
#[serde(rename_all = "kebab-case")]
pub(crate) enum Code {
    InstallationRequired,
    InstallationIncomplete,
    InstallationUntrusted,
    InstallationNotFound,
    DefaultProfileMissing,
    DefaultProfileInvalid,
    RunProfileProtected,
    RunProfileUnknown,
    InternalOperationFailed,
    Other,
}

#[derive(Debug, Serialize)]
pub(crate) struct CommandError {
    pub code: Code,
    pub detail: String,
}

impl CommandError {
    pub fn new(code: Code, detail: impl Into<String>) -> Self {
        Self {
            code,
            detail: detail.into(),
        }
    }

    pub fn installation_not_found() -> Self {
        Self::new(
            Code::InstallationNotFound,
            "MacType installation was not found",
        )
    }
}

impl From<String> for CommandError {
    fn from(detail: String) -> Self {
        Self::new(Code::Other, detail)
    }
}

impl Code {
    pub(crate) fn fmt_detail(
        self,
        detail: &str,
        f: &mut std::fmt::Formatter<'_>,
    ) -> std::fmt::Result {
        if !matches!(self, Code::Other | Code::InstallationNotFound) {
            let code = serde_json::json!(self);
            let prefix = format!("control-center-{}:", code.as_str().ok_or(std::fmt::Error)?);
            // An elevated broker from an earlier version puts the code in its detail.
            if !detail.starts_with(&prefix) {
                f.write_str(&prefix)?;
                if self != Code::InternalOperationFailed {
                    f.write_str(" ")?;
                }
            }
        }
        f.write_str(detail)
    }
}

impl std::fmt::Display for CommandError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        self.code.fmt_detail(&self.detail, f)
    }
}

#[cfg(test)]
mod tests {
    use super::{Code, CommandError};

    #[test]
    fn plain_text_names_each_code_once() {
        for (error, expected) in [
            (
                CommandError::new(Code::InstallationUntrusted, "package check"),
                "control-center-installation-untrusted: package check",
            ),
            (
                CommandError::new(
                    Code::InstallationUntrusted,
                    "control-center-installation-untrusted: package check",
                ),
                "control-center-installation-untrusted: package check",
            ),
            (
                CommandError::new(Code::InternalOperationFailed, "read-status"),
                "control-center-internal-operation-failed:read-status",
            ),
            (
                CommandError::installation_not_found(),
                "MacType installation was not found",
            ),
        ] {
            assert_eq!(error.to_string(), expected);
        }
    }
}
