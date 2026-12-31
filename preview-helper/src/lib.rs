//! Renders previews for the Control Center that started this process. Requests
//! arrive on standard input and answers leave on standard output, as described by
//! `include/protocol.h`.
#![cfg(windows)]

use std::{ffi::OsStr, os::windows::ffi::OsStrExt};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Engine {
    /// Loads the MacType core of the selected installation.
    Mactype,
    /// Renders with Windows alone.
    Plain,
}

unsafe extern "C" {
    fn mactype_run_preview_host(install_root: *const u16, plain: bool) -> i32;
}

/// Serves requests until the parent asks for a shutdown or closes standard input,
/// and returns the process exit code. A MacType core stays loaded afterwards, so
/// the process must exit.
pub fn run(install_root: &OsStr, engine: Engine) -> i32 {
    let install_root = install_root.encode_wide().chain([0]).collect::<Vec<_>>();
    // SAFETY: the pointer refers to a NUL-terminated buffer that outlives the call.
    unsafe { mactype_run_preview_host(install_root.as_ptr(), engine == Engine::Plain) }
}
