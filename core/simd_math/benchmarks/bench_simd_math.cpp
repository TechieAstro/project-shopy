/**
 * @file bench_simd_math.cpp
 * @brief Nanosecond micro-benchmarks comparing SIMD vs. scalar throughput.
 */

#include "shopy_simd_math.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>

namespace {

volatile double g_sink = 0.0;

template <typename Fn>
double measure_ns_per_elem(Fn &&fn, size_t elems_per_call, int iters)
{
    /* Warmup */
    for (int w = 0; w < 5; ++w) {
        fn();
    }
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < iters; ++i) {
        fn();
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double total_ns = static_cast<double>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    return total_ns / (static_cast<double>(iters) * static_cast<double>(elems_per_call));
}

} /* namespace */

int main()
{
    const shopy_simd_isa_t simd_isa = shopy_simd_detect_isa();
    std::printf("Project SHOPY simd_math Nanosecond Micro-Benchmarks\n");
    std::printf("Active Host SIMD ISA: %s\n\n", shopy_simd_isa_name(simd_isa));

    constexpr size_t kN = 4096u;
    alignas(64) static std::array<double, kN> lat1{}, lon1{}, lat2{}, lon2{}, out{};
    alignas(64) static std::array<double, kN> x1{}, y1{}, x2{}, y2{};
    for (size_t i = 0u; i < kN; ++i) {
        const double d = static_cast<double>(i % 150u) * 0.0001;
        lat1[i] = -1.2135 + d;
        lon1[i] = 36.8935 + d;
        lat2[i] = -1.2190 + d * 0.5;
        lon2[i] = 36.8890 + d * 0.5;
    }

    shopy_geo_origin_t origin{};
    shopy_simd_origin_zimmerman_ward(&origin);
    shopy_simd_project_equirect_batch(&origin, lat1.data(), lon1.data(), x1.data(), y1.data(), kN);
    shopy_simd_project_equirect_batch(&origin, lat2.data(), lon2.data(), x2.data(), y2.data(), kN);

    /* 1. Haversine batch */
    shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR);
    const double hav_sc = measure_ns_per_elem([&]() {
        shopy_simd_haversine_batch(lat1.data(), lon1.data(), lat2.data(), lon2.data(), out.data(), kN);
        g_sink = out[0];
    }, kN, 400);
    shopy_simd_select_isa(simd_isa);
    const double hav_sm = measure_ns_per_elem([&]() {
        shopy_simd_haversine_batch(lat1.data(), lon1.data(), lat2.data(), lon2.data(), out.data(), kN);
        g_sink = out[0];
    }, kN, 400);

    /* 2. Vincenty batch */
    shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR);
    const double vin_sc = measure_ns_per_elem([&]() {
        shopy_simd_vincenty_batch(lat1.data(), lon1.data(), lat2.data(), lon2.data(), out.data(), kN);
        g_sink = out[0];
    }, kN, 100);
    shopy_simd_select_isa(simd_isa);
    const double vin_sm = measure_ns_per_elem([&]() {
        shopy_simd_vincenty_batch(lat1.data(), lon1.data(), lat2.data(), lon2.data(), out.data(), kN);
        g_sink = out[0];
    }, kN, 100);

    /* 3. Equirectangular Ward projection */
    shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR);
    const double eq_sc = measure_ns_per_elem([&]() {
        shopy_simd_project_equirect_batch(&origin, lat1.data(), lon1.data(), x1.data(), y1.data(), kN);
        g_sink = x1[0];
    }, kN, 2000);
    shopy_simd_select_isa(simd_isa);
    const double eq_sm = measure_ns_per_elem([&]() {
        shopy_simd_project_equirect_batch(&origin, lat1.data(), lon1.data(), x1.data(), y1.data(), kN);
        g_sink = x1[0];
    }, kN, 2000);

    /* 4. UTM Zone 37S projection */
    shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR);
    const double utm_sc = measure_ns_per_elem([&]() {
        shopy_simd_project_utm37s_batch(lat1.data(), lon1.data(), x2.data(), y2.data(), kN);
        g_sink = x2[0];
    }, kN, 200);
    shopy_simd_select_isa(simd_isa);
    const double utm_sm = measure_ns_per_elem([&]() {
        shopy_simd_project_utm37s_batch(lat1.data(), lon1.data(), x2.data(), y2.data(), kN);
        g_sink = x2[0];
    }, kN, 200);

    /* 5. Zimmerman Ward 150-duka x 150-duka pairwise planar matrix (22,500 pairs) */
    constexpr size_t kDukas = 150u;
    alignas(64) static std::array<double, kDukas * kDukas> mat{};
    shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR);
    const double mat_sc = measure_ns_per_elem([&]() {
        shopy_simd_pairwise_planar_matrix(x1.data(), y1.data(), kDukas, x2.data(), y2.data(), kDukas, mat.data());
        g_sink = mat[0];
    }, kDukas * kDukas, 300);
    shopy_simd_select_isa(simd_isa);
    const double mat_sm = measure_ns_per_elem([&]() {
        shopy_simd_pairwise_planar_matrix(x1.data(), y1.data(), kDukas, x2.data(), y2.data(), kDukas, mat.data());
        g_sink = mat[0];
    }, kDukas * kDukas, 300);

    std::printf("%-34s | %10s | %10s | %8s\n", "Kernel", "Scalar(ns)", "SIMD(ns)", "Speedup");
    std::printf("----------------------------------------------------------------------\n");
    std::printf("%-34s | %10.2f | %10.2f | %7.2fx\n", "Haversine batch (4096)", hav_sc, hav_sm, hav_sc / hav_sm);
    std::printf("%-34s | %10.2f | %10.2f | %7.2fx\n", "Vincenty inverse batch (4096)", vin_sc, vin_sm, vin_sc / vin_sm);
    std::printf("%-34s | %10.2f | %10.2f | %7.2fx\n", "Ward equirect projection (4096)", eq_sc, eq_sm, eq_sc / eq_sm);
    std::printf("%-34s | %10.2f | %10.2f | %7.2fx\n", "UTM Zone 37S projection (4096)", utm_sc, utm_sm, utm_sc / utm_sm);
    std::printf("%-34s | %10.2f | %10.2f | %7.2fx\n", "Pairwise planar 150x150 (ns/pair)", mat_sc, mat_sm, mat_sc / mat_sm);
    return 0;
}
