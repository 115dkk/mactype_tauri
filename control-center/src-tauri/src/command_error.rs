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
        if self != Code::Other {
            let code = serde_json::json!(self);
            write!(
                f,
                "control-center-{}:",
                code.as_str().ok_or(std::fmt::Error)?
            )?;
            if self != Code::InternalOperationFailed {
                f.write_str(" ")?;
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
