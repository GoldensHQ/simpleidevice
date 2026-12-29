use std::env;
use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .expect("rust/ must live in the repository root")
        .to_path_buf();

    // Prefer a vendored copy (for crates.io packages), then an explicit env
    // var, then the in-tree include directory.
    let include_dir = if manifest_dir.join("include").exists() {
        manifest_dir.join("include")
    } else if let Ok(dir) = env::var("SIMPLEIDEVICE_INCLUDE_DIR") {
        PathBuf::from(dir)
    } else {
        repo_root.join("include")
    };

    // Link against the simpleidevice build FIRST so the linker does not pick
    // up an unrelated upstream libimobiledevice from the system search path.
    if let Ok(dir) = env::var("SIMPLEIDEVICE_LIBRARY_DIR") {
        println!("cargo:rustc-link-search=native={dir}");
    }
    let in_tree = repo_root.join("src").join(".libs");
    if in_tree.exists() {
        println!("cargo:rustc-link-search=native={}", in_tree.display());
    }

    // Resolve include paths and link information for the C dependencies.
    let dep_names = [
        "libplist-2.0",
        "libimobiledevice-glue-1.0",
        "libusbmuxd-2.0",
        "libtatsu-1.0",
        "libcurl",
        "openssl",
    ];
    let mut include_paths = vec![include_dir.clone()];
    for name in dep_names {
        match pkg_config::probe_library(name) {
            Ok(lib) => {
                for path in lib.include_paths {
                    if !include_paths.contains(&path) {
                        include_paths.push(path);
                    }
                }
            }
            Err(err) => {
                panic!("required dependency {name} not found via pkg-config: {err}");
            }
        }
    }

    println!("cargo:rustc-link-lib=dylib=simpleidevice-1.0");

    // Generate raw bindings from the umbrella header.
    let header = include_dir.join("simpleidevice").join("simpleidevice.h");
    let mut builder = bindgen::Builder::default()
        .header(header.to_str().expect("header path is not valid UTF-8"))
        .clang_arg("-DSIMPLEIDEVICE_STATIC");
    for path in &include_paths {
        builder = builder.clang_arg(format!("-I{}", path.display()));
    }
    let bindings = builder
        .parse_callbacks(Box::new(bindgen::CargoCallbacks::new()))
        .allowlist_function("sid_.*")
        .allowlist_type("sid_.*")
        .allowlist_var("SID_.*|SIMPLEIDEVICE_.*")
        .generate()
        .expect("failed to generate bindings");
    let out_path = PathBuf::from(env::var("OUT_DIR").unwrap());
    bindings
        .write_to_file(out_path.join("bindings.rs"))
        .expect("failed to write bindings");

    println!("cargo:rerun-if-changed={}", header.display());
    println!("cargo:rerun-if-env-changed=SIMPLEIDEVICE_LIBRARY_DIR");
}
