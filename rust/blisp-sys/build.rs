// SPDX-License-Identifier: MIT
use std::path::PathBuf;
use std::{env, fs};

fn main() {
    let target_os = env::var("CARGO_CFG_TARGET_OS").expect("cargo sets CARGO_CFG_TARGET_OS");
    let target_env = env::var("CARGO_CFG_TARGET_ENV").expect("cargo sets CARGO_CFG_TARGET_ENV");
    let is_msvc = target_env == "msvc";

    println!("cargo:rerun-if-changed=build.rs");
    let root = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..");
    let include = root.join("include");
    let serial = root.join("vendor/libserialport");
    if !serial.join("serialport.c").is_file() {
        panic!(
            "Missing libserialport in {}. Run `git submodule update --init vendor/libserialport` at the repository root",
            serial.display()
        );
    }
    for path in [
        "CMakeLists.txt",
        "cmake",
        "data",
        "include",
        "lib",
        "vendor/libserialport",
    ] {
        println!("cargo:rerun-if-changed={}", root.join(path).display());
    }
    // DEP_BLISP_INCLUDE and DEP_BLISP_LIBSERIALPORT_INCLUDE for C adapters.
    println!("cargo::metadata=include={}", include.display());
    println!("cargo::metadata=libserialport_include={}", serial.display());
    println!("cargo:rerun-if-changed=src/abi_check.c");
    cc::Build::new()
        .file("src/abi_check.c")
        .include(include)
        .include(serial)
        .define("LIBSERIALPORT_MSBUILD", None)
        .compile("blisp_abi_check");

    let archive_dir = build_blisp(root, is_msvc);
    println!("cargo:rustc-link-search=native={}", archive_dir.display());
    println!("cargo:rustc-link-lib=static=blisp");
    link_os_libraries(&target_os);
}

fn build_blisp(root: PathBuf, is_msvc: bool) -> PathBuf {
    // An interrupted build can leave empty objects that look up to date, so
    // always start again. It takes about a second.
    let out_dir = PathBuf::from(env::var_os("OUT_DIR").expect("cargo sets OUT_DIR"));
    let build_dir = out_dir.join("build");
    if build_dir.exists() {
        fs::remove_dir_all(&build_dir)
            .unwrap_or_else(|e| panic!("Unable to remove {}: {e}", build_dir.display()));
    }

    let mut config = cmake::Config::new(root);
    config
        .define("BLISP_BUILD_CLI", "OFF")
        .define("COMPILE_TESTS", "OFF")
        .define("BLISP_USE_SYSTEM_LIBRARIES", "OFF")
        .build_target("libblisp_static");
    if is_msvc {
        config.define("CMAKE_MSVC_RUNTIME_LIBRARY", msvc_runtime_library());
        // blisp checks for WIN32. CMake defines it for MSVC by default, but the
        // cmake crate replaces those default flags.
        config.cflag("-DWIN32");
    }
    let profile = config.get_profile().to_owned();
    config.build();
    let static_dir = build_dir.join("static");

    let archive_name = if is_msvc { "blisp.lib" } else { "libblisp.a" };
    // Multi-config generators such as Visual Studio add a folder per profile.
    [static_dir.join(&profile), static_dir.clone()]
        .into_iter()
        .find(|dir| dir.join(archive_name).is_file())
        .unwrap_or_else(|| {
            panic!(
                "CMake did not create {archive_name} in {} or its {profile} folder",
                static_dir.display()
            )
        })
}

/// Rust links the release runtime in every profile, so C must match it.
fn msvc_runtime_library() -> &'static str {
    let features = env::var("CARGO_CFG_TARGET_FEATURE").unwrap_or_default();
    if features.split(',').any(|feature| feature == "crt-static") {
        "MultiThreaded"
    } else {
        "MultiThreadedDLL"
    }
}

/// These come after blisp because linkers resolve symbols in order.
fn link_os_libraries(target_os: &str) {
    match target_os {
        "windows" => {
            println!("cargo:rustc-link-lib=setupapi");
            // Registry functions used to list ports.
            println!("cargo:rustc-link-lib=advapi32");
        }
        "freebsd" => println!("cargo:rustc-link-lib=serialport"),
        "macos" => {
            println!("cargo:rustc-link-lib=framework=IOKit");
            println!("cargo:rustc-link-lib=framework=CoreFoundation");
        }
        _ => {}
    }
}
