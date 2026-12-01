/**
 * @file simd_dispatch.cpp
 * @brief Runtime CPU feature detection, atomic dispatch, and C ABI entrypoints.
 */

#include "simd_internal.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>

#if defined(__x86_64__) || defined(_M_X64)
#  include <cpuid.h>
#endif

namespace shopy::simd {
namespace {

bool host_supports_avx2_fma() noexcept
{
#if defined(__x86_64__) || defined(_M_X64)
    unsigned int eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
    if (__get_cpuid_max(0u, nullptr) < 7u) {
        return false;
    }
    if (__get_cpuid(1u, &eax, &ebx, &ecx, &edx) == 0) {
        return false;
    }
    const bool has_osxsave = (ecx & (1u << 27u)) != 0u;
    const bool has_avx = (ecx & (1u << 28u)) != 0u;
    const bool has_fma = (ecx & (1u << 12u)) != 0u;
    if (!has_osxsave || !has_avx || !has_fma) {
        return false;
    }

    uint32_t xcr0_lo = 0u;
    uint32_t xcr0_hi = 0u;
    __asm__ volatile("xgetbv" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0u));
    (void)xcr0_hi;
    if ((xcr0_lo & 0x06u) != 0x06u) {
        return false;
    }

    __cpuid_count(7u, 0u, eax, ebx, ecx, edx);
    return (ebx & (1u << 5u)) != 0u; /* AVX2 */
#else
    return false;
#endif
}

bool host_supports_neon() noexcept
{
#if defined(__aarch64__) || defined(_M_ARM64)
    return true;
#else
    return false;
#endif
}

bool isa_is_supported(shopy_simd_isa_t isa) noexcept
{
    switch (isa) {
        case SHOPY_SIMD_ISA_SCALAR:
            return true;
        case SHOPY_SIMD_ISA_AVX2_FMA:
            return host_supports_avx2_fma();
        case SHOPY_SIMD_ISA_ARM64_NEON:
            return host_supports_neon();
        default:
            return false;
    }
}

shopy_simd_isa_t detect_best_isa() noexcept
{
    if (host_supports_avx2_fma()) {
        return SHOPY_SIMD_ISA_AVX2_FMA;
    }
    if (host_supports_neon()) {
        return SHOPY_SIMD_ISA_ARM64_NEON;
    }
    return SHOPY_SIMD_ISA_SCALAR;
}

/* Lazy, lock-free atomic ISA state: -1 indicates uninitialized. */
std::atomic<int> g_active_isa{ -1 };

shopy_simd_isa_t ensure_active_isa() noexcept
{
    int val = g_active_isa.load(std::memory_order_acquire);
    if (val < 0) {
        const shopy_simd_isa_t detected = detect_best_isa();
        int expected = -1;
        if (g_active_isa.compare_exchange_strong(
                expected, static_cast<int>(detected), std::memory_order_acq_rel)) {
            return detected;
        }
        val = g_active_isa.load(std::memory_order_acquire);
    }
    return static_cast<shopy_simd_isa_t>(val);
}

const KernelTable &active_table() noexcept
{
    switch (ensure_active_isa()) {
#if defined(__x86_64__) || defined(_M_X64)
        case SHOPY_SIMD_ISA_AVX2_FMA:
            return avx2_kernels();
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        case SHOPY_SIMD_ISA_ARM64_NEON:
            return neon_kernels();
#endif
        case SHOPY_SIMD_ISA_SCALAR:
        default:
            return scalar_kernels();
    }
}

} /* namespace */
} /* namespace shopy::simd */

extern "C" {

shopy_simd_isa_t shopy_simd_detect_isa(void)
{
    return shopy::simd::detect_best_isa();
}

shopy_simd_isa_t shopy_simd_active_isa(void)
{
    return shopy::simd::ensure_active_isa();
}

shopy_simd_status_t shopy_simd_select_isa(shopy_simd_isa_t isa)
{
    if (!shopy::simd::isa_is_supported(isa)) {
        return SHOPY_SIMD_ERR_UNSUPPORTED_ISA;
    }
    shopy::simd::g_active_isa.store(static_cast<int>(isa), std::memory_order_release);
    return SHOPY_SIMD_OK;
}

const char *shopy_simd_isa_name(shopy_simd_isa_t isa)
{
    switch (isa) {
        case SHOPY_SIMD_ISA_SCALAR:
            return "SCALAR_IEEE754";
        case SHOPY_SIMD_ISA_AVX2_FMA:
            return "X86_64_AVX2_FMA";
        case SHOPY_SIMD_ISA_ARM64_NEON:
            return "ARM64_NEON";
        default:
            return "UNKNOWN";
    }
}

bool shopy_simd_is_aligned64(const void *ptr)
{
    return ptr != nullptr && (reinterpret_cast<uintptr_t>(ptr) % 64u) == 0u;
}

shopy_simd_status_t shopy_simd_origin_init(
    double lat0_deg,
    double lon0_deg,
    shopy_geo_origin_t *origin_out)
{
    if (!origin_out || !std::isfinite(lat0_deg) || !std::isfinite(lon0_deg)) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }
    if (lat0_deg < -90.0 || lat0_deg > 90.0 || lon0_deg < -180.0 || lon0_deg > 180.0) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    const double lat0_rad = lat0_deg * shopy::simd::kDegToRad;
    const double lon0_rad = lon0_deg * shopy::simd::kDegToRad;
    const double sin_phi = std::sin(lat0_rad);
    const double cos_phi = std::cos(lat0_rad);
    const double denom = 1.0 - shopy::simd::kWgs84E2 * sin_phi * sin_phi;
    const double sqrt_denom = std::sqrt(denom);

    /* WGS84 prime vertical N(phi0) and meridional M(phi0) radii of curvature */
    const double N = shopy::simd::kWgs84A / sqrt_denom;
    const double M = shopy::simd::kWgs84A * (1.0 - shopy::simd::kWgs84E2) / (denom * sqrt_denom);

    origin_out->lat0_deg = lat0_deg;
    origin_out->lon0_deg = lon0_deg;
    origin_out->lat0_rad = lat0_rad;
    origin_out->lon0_rad = lon0_rad;
    origin_out->meridional_m_per_rad = M;
    origin_out->parallel_m_per_rad = N * cos_phi;
    origin_out->reserved_pad[0] = 0.0;
    origin_out->reserved_pad[1] = 0.0;
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t shopy_simd_origin_zimmerman_ward(shopy_geo_origin_t *origin_out)
{
    return shopy_simd_origin_init(SHOPY_ZIMMERMAN_LAT0_DEG, SHOPY_ZIMMERMAN_LON0_DEG, origin_out);
}

shopy_simd_status_t shopy_simd_haversine_batch(
    const double *lat1_deg,
    const double *lon1_deg,
    const double *lat2_deg,
    const double *lon2_deg,
    double *dist_m_out,
    size_t count)
{
    return shopy::simd::active_table().haversine_batch(
        lat1_deg, lon1_deg, lat2_deg, lon2_deg, dist_m_out, count);
}

shopy_simd_status_t shopy_simd_vincenty_batch(
    const double *lat1_deg,
    const double *lon1_deg,
    const double *lat2_deg,
    const double *lon2_deg,
    double *dist_m_out,
    size_t count)
{
    return shopy::simd::active_table().vincenty_batch(
        lat1_deg, lon1_deg, lat2_deg, lon2_deg, dist_m_out, count);
}

shopy_simd_status_t shopy_simd_project_equirect_batch(
    const shopy_geo_origin_t *origin,
    const double *lat_deg,
    const double *lon_deg,
    double *x_m_out,
    double *y_m_out,
    size_t count)
{
    return shopy::simd::active_table().project_equirect_batch(
        origin, lat_deg, lon_deg, x_m_out, y_m_out, count);
}

shopy_simd_status_t shopy_simd_project_utm37s_batch(
    const double *lat_deg,
    const double *lon_deg,
    double *easting_m_out,
    double *northing_m_out,
    size_t count)
{
    return shopy::simd::active_table().project_utm37s_batch(
        lat_deg, lon_deg, easting_m_out, northing_m_out, count);
}

shopy_simd_status_t shopy_simd_planar_dist_batch(
    const double *x1_m,
    const double *y1_m,
    const double *x2_m,
    const double *y2_m,
    double *dist_m_out,
    size_t count)
{
    return shopy::simd::active_table().planar_dist_batch(
        x1_m, y1_m, x2_m, y2_m, dist_m_out, count);
}

shopy_simd_status_t shopy_simd_pairwise_planar_matrix(
    const double *x_a_m,
    const double *y_a_m,
    size_t count_a,
    const double *x_b_m,
    const double *y_b_m,
    size_t count_b,
    double *dist_matrix_out)
{
    return shopy::simd::active_table().pairwise_planar_matrix(
        x_a_m, y_a_m, count_a, x_b_m, y_b_m, count_b, dist_matrix_out);
}

shopy_simd_status_t shopy_simd_pairwise_haversine_matrix(
    const double *lat_a_deg,
    const double *lon_a_deg,
    size_t count_a,
    const double *lat_b_deg,
    const double *lon_b_deg,
    size_t count_b,
    double *dist_matrix_out)
{
    return shopy::simd::active_table().pairwise_haversine_matrix(
        lat_a_deg, lon_a_deg, count_a, lat_b_deg, lon_b_deg, count_b, dist_matrix_out);
}

shopy_simd_status_t shopy_simd_vec_dot_f64(
    const double *a,
    const double *b,
    size_t count,
    double *dot_out)
{
    return shopy::simd::active_table().vec_dot_f64(a, b, count, dot_out);
}

shopy_simd_status_t shopy_simd_vec_l2_sq_f64(
    const double *a,
    const double *b,
    size_t count,
    double *l2_sq_out)
{
    return shopy::simd::active_table().vec_l2_sq_f64(a, b, count, l2_sq_out);
}

} /* extern "C" */
