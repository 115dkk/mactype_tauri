//! The Control Center's second role: a child process that renders previews. A
//! MacType core hooks its whole process, cannot be unloaded, and holds one set of
//! settings, so it never loads into the process that keeps unsaved edits.

use super::PreviewEngine;
use std::{
    env,
    ffi::{OsStr, OsString},
    path::Path,
    process::Command,
};

const HOST_ARGUMENT: &str = "--preview-host";
const PREVIEW_CORE: &str = "MacType64.dll";
const INVALID_REQUEST: i32 = 2;

pub(super) fn command(install_root: &Path, engine: PreviewEngine) -> Result<Command, String> {
    let mut command = Command::new(env::current_exe().map_err(|error| error.to_string())?);
    command
        .arg(HOST_ARGUMENT)
        .arg(engine.as_str())
        .arg(install_root);
    // The service injects its core into the host as well, possibly before main
    // runs, so the renderer opt-outs are set at process creation.
    match engine {
        PreviewEngine::Mactype => {
            command.env("MACTYPE_RENDERER_OWNER", install_root.join(PREVIEW_CORE));
        }
        PreviewEngine::Plain => {
            command.env_remove("MACTYPE_FORCE_LOAD");
            command.env("MACTYPE_FORCE_EXCLUDE", "1");
        }
    }
    Ok(command)
}

#[derive(Debug, PartialEq, Eq)]
enum Role {
    Application,
    Host(PreviewEngine, OsString),
    Invalid,
}

fn role(arguments: impl IntoIterator<Item = OsString>) -> Role {
    let mut arguments = arguments.into_iter().skip(1);
    if arguments.next().as_deref() != Some(OsStr::new(HOST_ARGUMENT)) {
        return Role::Application;
    }
    let engine = arguments.next().and_then(|name| {
        [PreviewEngine::Mactype, PreviewEngine::Plain]
            .into_iter()
            .find(|engine| name == engine.as_str())
    });
    match (engine, arguments.next(), arguments.next()) {
        (Some(engine), Some(install_root), None) => Role::Host(engine, install_root),
        _ => Role::Invalid,
    }
}

/// Serves previews and returns the exit code when this process was started as the
/// host; `None` leaves the process to be the application.
pub(crate) fn dispatch() -> Option<i32> {
    match role(env::args_os()) {
        Role::Application => None,
        Role::Invalid => Some(INVALID_REQUEST),
        Role::Host(engine, install_root) => Some(run(engine, &install_root)),
    }
}

#[cfg(windows)]
fn run(engine: PreviewEngine, install_root: &OsStr) -> i32 {
    mactype_preview_host::run(
        install_root,
        match engine {
            PreviewEngine::Mactype => mactype_preview_host::Engine::Mactype,
            PreviewEngine::Plain => mactype_preview_host::Engine::Plain,
        },
    )
}

#[cfg(not(windows))]
fn run(_engine: PreviewEngine, _install_root: &OsStr) -> i32 {
    INVALID_REQUEST
}

#[cfg(test)]
mod tests {
    use super::*;

    fn started_with(arguments: &[&str]) -> Role {
        role(arguments.iter().map(OsString::from))
    }

    #[test]
    fn the_child_reads_back_the_role_its_parent_asked_for() {
        let install_root = Path::new(r"C:\Program Files\MacType Control Center");
        for engine in [PreviewEngine::Mactype, PreviewEngine::Plain] {
            let command = command(install_root, engine).unwrap();
            let arguments = std::iter::once(command.get_program()).chain(command.get_args());
            assert_eq!(
                role(arguments.map(OsStr::to_os_string)),
                Role::Host(engine, install_root.into())
            );
        }
    }

    #[test]
    fn only_the_mactype_host_names_the_core_that_renders() {
        let variable = |engine, name: &str| {
            command(Path::new(r"C:\MacType"), engine)
                .unwrap()
                .get_envs()
                .find(|(key, _)| *key == name)
                .and_then(|(_, value)| value.map(OsStr::to_os_string))
        };
        assert_eq!(
            variable(PreviewEngine::Mactype, "MACTYPE_RENDERER_OWNER"),
            Some(OsString::from(r"C:\MacType\MacType64.dll"))
        );
        assert_eq!(
            variable(PreviewEngine::Plain, "MACTYPE_RENDERER_OWNER"),
            None
        );
        assert_eq!(
            variable(PreviewEngine::Plain, "MACTYPE_FORCE_EXCLUDE"),
            Some(OsString::from("1"))
        );
    }

    #[test]
    fn an_ordinary_launch_stays_the_application() {
        assert_eq!(started_with(&["app.exe"]), Role::Application);
        assert_eq!(
            started_with(&["app.exe", "--ci-view", "overview"]),
            Role::Application
        );
        assert_eq!(
            started_with(&["app.exe", "--other", HOST_ARGUMENT]),
            Role::Application
        );
    }

    #[test]
    fn a_malformed_host_request_never_becomes_the_application() {
        assert_eq!(started_with(&["app.exe", HOST_ARGUMENT]), Role::Invalid);
        assert_eq!(
            started_with(&["app.exe", HOST_ARGUMENT, "other", r"C:\MacType"]),
            Role::Invalid
        );
        assert_eq!(
            started_with(&["app.exe", HOST_ARGUMENT, "plain", r"C:\MacType", "extra"]),
            Role::Invalid
        );
    }
}
