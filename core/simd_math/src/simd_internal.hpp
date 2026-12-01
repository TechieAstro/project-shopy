/**
 * @file simd_internal.hpp
 * @brief Internal kernel table, WGS84/UTM constants, and architecture backends.
 */

#ifndef SHOPY_SIMD_INTERNAL_HPP
#define SHOPY_SIMD_INTERNAL_HPP

#include "shopy_simd_math.h"

namespace shopy::simd {

inline constexpr double kPi = 3.141592653589793238462643383279502884;
inline constexpr double kHalfPi = 1.570796326794896619231321691639751442;
inline constexpr double kTwoOverPi = 0.636619772367581343075535053490057448;
inline constexpr double kDegToRad = kPi / 180.0;

/** IUGG mean Earth radius (meters) used consistently across Haversine backends. */
inline constexpr double kEarthMeanRadiusM = 6371008.8;

/** WGS84 Ellipsoid parameters. */
inline constexpr double kWgs84A = 6378137.0;
inline constexpr double kWgs84F = 1.0 / 298.257223563;
inline constexpr double kWgs84B = kWgs84A * (1.0 - kWgs84F);
inline constexpr double kWgs84E2 = kWgs84F * (2.0 - kWgs84F);

/** UTM Zone 37S (EPSG:32737) constants. */
inline constexpr double kUtm37Lon0Rad = 39.0 * kDegToRad;
inline constexpr double kUtmK0 = 0.9996;
inline constexpr double kUtmFalseEastingM = 500000.0;
inline constexpr double kUtmFalseNorthingSouthM = 10000000.0;

/**
 * @brief Function table for a single ISA backend.
 *        Every kernel is strictly noexcept and zero-heap-allocation.
 */
struct KernelTable {
    shopy_simd_status_t (*haversine_batch)(
        const double *lat1, const double *lon1,
        const double *lat2, const double *lon2,
        double *out, size_t count) noexcept;

    shopy_simd_status_t (*vincenty_batch)(
        const double *lat1, const double *lon1,
        const double *lat2, const double *lon2,
        double *out, size_t count) noexcept;

    shopy_simd_status_t (*project_equirect_batch)(
        const shopy_geo_origin_t *origin,
        const double *lat, const double *lon,
        double *x_out, double *y_out, size_t count) noexcept;

    shopy_simd_status_t (*project_utm37s_batch)(
        const double *lat, const double *lon,
        double *easting_out, double *northing_out, size_t count) noexcept;

    shopy_simd_status_t (*planar_dist_batch)(
        const double *x1, const double *y1,
        const double *x2, const double *y2,
        double *out, size_t count) noexcept;

    shopy_simd_status_t (*pairwise_planar_matrix)(
        const double *xa, const double *ya, size_t na,
        const double *xb, const double *yb, size_t nb,
        double *matrix_out) noexcept;

    shopy_simd_status_t (*pairwise_haversine_matrix)(
        const double *lata, const double *lona, size_t na,
        const double *latb, const double *lonb, size_t nb,
        double *matrix_out) noexcept;

    shopy_simd_status_t (*vec_dot_f64)(
        const double *a, const double *b, size_t count, double *dot_out) noexcept;

    shopy_simd_status_t (*vec_l2_sq_f64)(
        const double *a, const double *b, size_t count, double *l2_sq_out) noexcept;
};

const KernelTable &scalar_kernels() noexcept;

#if defined(__x86_64__) || defined(_M_X64)
const KernelTable &avx2_kernels() noexcept;
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
const KernelTable &neon_kernels() noexcept;
#endif

} /* namespace shopy::simd */

#endif /* SHOPY_SIMD_INTERNAL_HPP */
