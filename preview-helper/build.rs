use std::env;

const SOURCES: &[&str] = &[
    "installation_check.cpp",
    "json_document.cpp",
    "native_request.cpp",
    "png_encoder.cpp",
    "preview_host.cpp",
    "preview_runtime.cpp",
    "protocol.cpp",
];

const LIBRARIES: &[&str] = &[
    "comctl32",
    "comdlg32",
    "gdi32",
    "ole32",
    "shlwapi",
    "user32",
    "uxtheme",
    "windowscodecs",
];

fn main() {
    println!("cargo:rerun-if-changed=include");
    println!("cargo:rerun-if-env-changed=STATIC_VCRUNTIME");
    for source in SOURCES {
        println!("cargo:rerun-if-changed={source}");
    }
    if env::var("CARGO_CFG_TARGET_ENV").as_deref() != Ok("msvc") {
        return;
    }

    // `tauri build` sets this variable to link the application's C runtime
    // statically. The C++ objects have to pick the same runtime.
    let static_runtime = env::var_os("STATIC_VCRUNTIME").is_some_and(|value| value == "true");
    cc::Build::new()
        .cpp(true)
        .std("c++20")
        .static_crt(static_runtime)
        .include("include")
        .files(SOURCES)
        .define("UNICODE", None)
        .define("_UNICODE", None)
        .define("WIN32_LEAN_AND_MEAN", None)
        .define("NOMINMAX", None)
        .warnings(true)
        .flag("/WX")
        .flag("/permissive-")
        .flag("/utf-8")
        .flag("/EHsc")
        .compile("mactype_preview_host");
    for library in LIBRARIES {
        println!("cargo:rustc-link-lib={library}");
    }
}
