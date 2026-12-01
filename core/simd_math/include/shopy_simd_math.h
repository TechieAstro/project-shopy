/**
 * @file shopy_simd_math.h
 * @brief Project SHOPY Cache-Aligned Zero-Allocation SIMD Spatial & Vector Math ABI (Phase 2B).
 *
 * Provides Haversine, Vincenty inverse geodesic, Zimmerman/Nairobi equirectangular
 * and UTM Zone 37S projections, planar Euclidean, pairwise matrix, and vector math kernels
 * with runtime CPU feature dispatch (x86_64 AVX2+FMA, ARM64 NEON, deterministic scalar).
 *
 * Zero heap allocations are performed by any function in this library.
 * Exposed as a clean extern "C" ABI for Rust FFI and Android JNI.
 */

#ifndef SHOPY_SIMD_MATH_H
#define SHOPY_SIMD_MATH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#  define SHOPY_ALIGN64 alignas(64)
extern "C" {
#else
#  define SHOPY_ALIGN64 _Alignas(64)
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
#  define SHOPY_SIMD_API __declspec(dllexport)
#elif defined(__GNUC__) && __GNUC__ >= 4
#  define SHOPY_SIMD_API __attribute__((visibility("default")))
#else
#  define SHOPY_SIMD_API
#endif

/** Canonical Zimmerman Ward, Nairobi anchor latitude & longitude (degrees). */
#define SHOPY_ZIMMERMAN_LAT0_DEG (-1.2135)
#define SHOPY_ZIMMERMAN_LON0_DEG (36.8935)

/** Runtime-dispatched SIMD instruction set backends. */
typedef enum shopy_simd_isa {
    SHOPY_SIMD_ISA_SCALAR     = 0,
    SHOPY_SIMD_ISA_AVX2_FMA   = 1,
    SHOPY_SIMD_ISA_ARM64_NEON = 2
} shopy_simd_isa_t;

/** Status codes returned by all simd_math kernels. */
typedef enum shopy_simd_status {
    SHOPY_SIMD_OK                  =  0,
    SHOPY_SIMD_ERR_INVALID_ARG     = -1,
    SHOPY_SIMD_ERR_ALIGNMENT       = -2,
    SHOPY_SIMD_ERR_UNSUPPORTED_ISA = -3,
    SHOPY_SIMD_ERR_CONVERGENCE     = -4
} shopy_simd_status_t;

/**
 * @brief Cache-aligned (64-byte) local tangent plane anchor for Zimmerman / Nairobi wards.
 */
typedef struct shopy_geo_origin {
    SHOPY_ALIGN64 double lat0_deg;
    double lon0_deg;
    double lat0_rad;
    double lon0_rad;
    double meridional_m_per_rad;
    double parallel_m_per_rad;
    double reserved_pad[2];
} shopy_geo_origin_t;

/**
 * @brief Cache-aligned (64-byte) Structure-of-Arrays (SoA) coordinate batch view.
 */
typedef struct shopy_geo_soa_view {
    SHOPY_ALIGN64 const double *lat_deg;
    const double *lon_deg;
    size_t count;
    uint8_t reserved_pad[64u - (2u * sizeof(const double *) + sizeof(size_t))];
} shopy_geo_soa_view_t;

/* --------------------------------------------------------------------------
 * Runtime CPU Feature Detection, Dispatch Selection, and Alignment Utilities
 * -------------------------------------------------------------------------- */

/**
 * @brief Detect the best SIMD ISA supported by both the current CPU and OS.
 */
SHOPY_SIMD_API shopy_simd_isa_t shopy_simd_detect_isa(void);

/**
 * @brief Return the currently active ISA backend used by dispatched kernels.
 */
SHOPY_SIMD_API shopy_simd_isa_t shopy_simd_active_isa(void);

/**
 * @brief Select a specific ISA backend at runtime (e.g., scalar vs AVX2 for parity tests).
 *        Returns SHOPY_SIMD_ERR_UNSUPPORTED_ISA if the host CPU/build lacks that ISA.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_select_isa(shopy_simd_isa_t isa);

/**
 * @brief Return human-readable static string for an ISA enum value.
 */
SHOPY_SIMD_API const char *shopy_simd_isa_name(shopy_simd_isa_t isa);

/**
 * @brief Check whether ptr is aligned to a 64-byte cache-line boundary.
 */
SHOPY_SIMD_API bool shopy_simd_is_aligned64(const void *ptr);

/* --------------------------------------------------------------------------
 * Ward Projection Origins (Zimmerman Ward & Nairobi Metropolitan)
 * -------------------------------------------------------------------------- */

/**
 * @brief Initialize a WGS84-scaled local equirectangular tangent origin.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_origin_init(
    double lat0_deg,
    double lon0_deg,
    shopy_geo_origin_t *origin_out);

/**
 * @brief Initialize the canonical Zimmerman Ward, Nairobi anchor origin.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_origin_zimmerman_ward(
    shopy_geo_origin_t *origin_out);

/* --------------------------------------------------------------------------
 * Geodesic, Planar Projection, and Vector Math Kernels (Zero Heap Allocation)
 * -------------------------------------------------------------------------- */

/**
 * @brief Compute batch Haversine great-circle distances in meters (R_earth = 6371008.8 m).
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_haversine_batch(
    const double *lat1_deg,
    const double *lon1_deg,
    const double *lat2_deg,
    const double *lon2_deg,
    double *dist_m_out,
    size_t count);

/**
 * @brief Compute batch WGS84 Vincenty inverse geodesic distances in meters.
 *        Returns SHOPY_SIMD_ERR_CONVERGENCE if any pair fails to converge (nearly antipodal).
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_vincenty_batch(
    const double *lat1_deg,
    const double *lon1_deg,
    const double *lat2_deg,
    const double *lon2_deg,
    double *dist_m_out,
    size_t count);

/**
 * @brief Project batch WGS84 (lat, lon) coordinates to local ward planar (x_m, y_m).
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_project_equirect_batch(
    const shopy_geo_origin_t *origin,
    const double *lat_deg,
    const double *lon_deg,
    double *x_m_out,
    double *y_m_out,
    size_t count);

/**
 * @brief Project batch WGS84 (lat, lon) coordinates to UTM Zone 37S (EPSG:32737, meters)
 *        using 4th-order Kruger Transverse Mercator series (sub-millimeter precision).
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_project_utm37s_batch(
    const double *lat_deg,
    const double *lon_deg,
    double *easting_m_out,
    double *northing_m_out,
    size_t count);

/**
 * @brief Compute batch 2D planar Euclidean distances in meters.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_planar_dist_batch(
    const double *x1_m,
    const double *y1_m,
    const double *x2_m,
    const double *y2_m,
    double *dist_m_out,
    size_t count);

/**
 * @brief Fill a row-major (count_a x count_b) planar Euclidean distance matrix in meters.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_pairwise_planar_matrix(
    const double *x_a_m,
    const double *y_a_m,
    size_t count_a,
    const double *x_b_m,
    const double *y_b_m,
    size_t count_b,
    double *dist_matrix_out);

/**
 * @brief Fill a row-major (count_a x count_b) Haversine distance matrix in meters.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_pairwise_haversine_matrix(
    const double *lat_a_deg,
    const double *lon_a_deg,
    size_t count_a,
    const double *lat_b_deg,
    const double *lon_b_deg,
    size_t count_b,
    double *dist_matrix_out);

/**
 * @brief Compute double-precision dot product a . b over count elements.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_vec_dot_f64(
    const double *a,
    const double *b,
    size_t count,
    double *dot_out);

/**
 * @brief Compute squared L2 Euclidean distance ||a - b||_2^2 over count elements.
 */
SHOPY_SIMD_API shopy_simd_status_t shopy_simd_vec_l2_sq_f64(
    const double *a,
    const double *b,
    size_t count,
    double *l2_sq_out);

#ifdef __cplusplus
}
#endif

#endif /* SHOPY_SIMD_MATH_H */
