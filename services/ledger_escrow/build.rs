use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(
        std::env::var("CARGO_MANIFEST_DIR").expect("CARGO_MANIFEST_DIR must be set"),
    );
    let crypto_dir = manifest_dir.join("../../core/crypto_vault");
    let include_dir = crypto_dir.join("include");
    let src_dir = crypto_dir.join("src");

    println!(
        "cargo:rerun-if-changed={}",
        include_dir.join("shopy_crypto_vault.h").display()
    );

    let sources = [
        "vault_init.c",
        "vault_ed25519.c",
        "vault_aead.c",
        "vault_kdf.c",
        "vault_merkle.c",
    ];

    let mut build = cc::Build::new();
    build
        .include(&include_dir)
        .std("c17")
        .flag("-Wall")
        .flag("-Wextra")
        .flag("-Wpedantic")
        .flag("-Werror")
        .pic(true);

    for src in &sources {
        let p = src_dir.join(src);
        println!("cargo:rerun-if-changed={}", p.display());
        build.file(p);
    }

    build.compile("shopy_crypto_vault");

    println!("cargo:rustc-link-lib=sodium");
    println!("cargo:rustc-link-lib=crypto");
}
