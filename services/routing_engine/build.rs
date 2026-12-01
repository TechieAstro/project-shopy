use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(
        std::env::var("CARGO_MANIFEST_DIR").expect("CARGO_MANIFEST_DIR must be set"),
    );
    let simd_dir = manifest_dir.join("../../core/simd_math");
    let include_dir = simd_dir.join("include");
    let src_dir = simd_dir.join("src");

    println!(
        "cargo:rerun-if-changed={}",
        include_dir.join("shopy_simd_math.h").display()
    );
    println!(
        "cargo:rerun-if-changed={}",
        src_dir.join("simd_internal.hpp").display()
    );

    let arch = std::env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();

    // Base C++23 sources (compiled WITHOUT -mavx2 so runtime CPUID dispatch is safe on all hosts)
    let mut base_build = cc::Build::new();
    base_build
        .cpp(true)
        .include(&include_dir)
        .std("c++23")
        .flag("-Wall")
        .flag("-Wextra")
        .flag("-Wpedantic")
        .flag("-Werror")
        .flag("-fno-exceptions")
        .flag("-fno-rtti")
        .pic(true);

    for src in &["simd_dispatch.cpp", "kernel_scalar.cpp", "kernel_neon.cpp"] {
        let p = src_dir.join(src);
        println!("cargo:rerun-if-changed={}", p.display());
        base_build.file(p);
    }
    base_build.compile("shopy_simd_math_base");

    // Dedicated x86_64 AVX2+FMA kernel compilation unit
    let avx2_src = src_dir.join("kernel_avx2.cpp");
    println!("cargo:rerun-if-changed={}", avx2_src.display());
    let mut avx2_build = cc::Build::new();
    avx2_build
        .cpp(true)
        .include(&include_dir)
        .file(avx2_src)
        .std("c++23")
        .flag("-Wall")
        .flag("-Wextra")
        .flag("-Wpedantic")
        .flag("-Werror")
        .flag("-fno-exceptions")
        .flag("-fno-rtti")
        .pic(true);
    if arch == "x86_64" {
        avx2_build.flag("-mavx2").flag("-mfma");
    }
    avx2_build.compile("shopy_simd_math_avx2");

    println!("cargo:rustc-link-lib=m");
}
