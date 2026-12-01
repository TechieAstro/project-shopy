/**
 * @file kernel_neon.cpp
 * @brief ARM64 NEON 2-wide double-precision spatial & vector math kernels (Android SmartPOS).
 *
 * Compiled on AArch64 targets with <arm_neon.h> intrinsics. Zero heap allocation.
 */

#include "simd_internal.hpp"

#if defined(__aarch64__) || defined(_M_ARM64)

#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstdint>

namespace shopy::simd {
namespace {

inline float64x2_t neon_abs_f64(float64x2_t x) noexcept
{
    return vabsq_f64(x);
}

inline void neon_sincos_f64(float64x2_t x, float64x2_t &sin_out, float64x2_t &cos_out) noexcept
{
    const float64x2_t inv_half_pi = vdupq_n_f64(kTwoOverPi);
    const float64x2_t p1 = vdupq_n_f64(1.57079632673412561417);
    const float64x2_t p2 = vdupq_n_f64(6.0771005063039660e-11);
    const float64x2_t p3 = vdupq_n_f64(2.0222662487959506e-21);

    const float64x2_t kd = vrndnq_f64(vmulq_f64(x, inv_half_pi));
    float64x2_t r = vfmsq_f64(x, kd, p1);
    r = vfmsq_f64(r, kd, p2);
    r = vfmsq_f64(r, kd, p3);

    const float64x2_t r2 = vmulq_f64(r, r);
    const float64x2_t r3 = vmulq_f64(r2, r);
    const float64x2_t r4 = vmulq_f64(r2, r2);

    float64x2_t ps = vdupq_n_f64(-1.0 / 1307674368000.0);
    ps = vfmaq_f64(vdupq_n_f64( 1.0 / 6227020800.0), ps, r2);
    ps = vfmaq_f64(vdupq_n_f64(-1.0 / 39916800.0),   ps, r2);
    ps = vfmaq_f64(vdupq_n_f64( 1.0 / 362880.0),     ps, r2);
    ps = vfmaq_f64(vdupq_n_f64(-1.0 / 5040.0),       ps, r2);
    ps = vfmaq_f64(vdupq_n_f64( 1.0 / 120.0),        ps, r2);
    ps = vfmaq_f64(vdupq_n_f64(-1.0 / 6.0),          ps, r2);
    const float64x2_t s_r = vfmaq_f64(r, ps, r3);

    float64x2_t pc = vdupq_n_f64( 1.0 / 20922789888000.0);
    pc = vfmaq_f64(vdupq_n_f64(-1.0 / 87178291200.0), pc, r2);
    pc = vfmaq_f64(vdupq_n_f64( 1.0 / 479001600.0),   pc, r2);
    pc = vfmaq_f64(vdupq_n_f64(-1.0 / 3628800.0),     pc, r2);
    pc = vfmaq_f64(vdupq_n_f64( 1.0 / 40320.0),       pc, r2);
    pc = vfmaq_f64(vdupq_n_f64(-1.0 / 720.0),         pc, r2);
    pc = vfmaq_f64(vdupq_n_f64( 1.0 / 24.0),          pc, r2);
    const float64x2_t c_base = vfmsq_f64(vdupq_n_f64(1.0), vdupq_n_f64(0.5), r2);
    const float64x2_t c_r = vfmaq_f64(c_base, pc, r4);

    const int64x2_t q = vcvtq_s64_f64(kd);
    const uint64x2_t one = vdupq_n_u64(1u);
    const uint64x2_t two = vdupq_n_u64(2u);
    const uint64x2_t qu = vreinterpretq_u64_s64(q);

    const uint64x2_t swap_mask = vtstq_u64(qu, one);
    const uint64x2_t sin_neg_mask = vtstq_u64(qu, two);
    const uint64x2_t cos_neg_mask = vtstq_u64(vaddq_u64(qu, one), two);

    const float64x2_t s_sw = vbslq_f64(swap_mask, c_r, s_r);
    const float64x2_t c_sw = vbslq_f64(swap_mask, s_r, c_r);

    const uint64x2_t sign_bit = vdupq_n_u64(0x8000000000000000ULL);
    sin_out = vreinterpretq_f64_u64(
        veorq_u64(vreinterpretq_u64_f64(s_sw), vandq_u64(sin_neg_mask, sign_bit)));
    cos_out = vreinterpretq_f64_u64(
        veorq_u64(vreinterpretq_u64_f64(c_sw), vandq_u64(cos_neg_mask, sign_bit)));
}

inline float64x2_t neon_atan_pos_f64(float64x2_t u) noexcept
{
    const float64x2_t one = vdupq_n_f64(1.0);
    const float64x2_t tan_pi12 = vdupq_n_f64(0.2679491924311227);
    const float64x2_t sqrt3 = vdupq_n_f64(1.7320508075688772);
    const float64x2_t pi_6 = vdupq_n_f64(kPi / 6.0);
    const float64x2_t pi_2 = vdupq_n_f64(kHalfPi);

    const uint64x2_t inv_mask = vcgtq_f64(u, one);
    u = vbslq_f64(inv_mask, vdivq_f64(one, u), u);

    const uint64x2_t shift_mask = vcgtq_f64(u, tan_pi12);
    const float64x2_t num = vfmsq_f64(vnegq_f64(one), sqrt3, u); /* sqrt3*u - 1 */
    const float64x2_t num_fix = vsubq_f64(vmulq_f64(sqrt3, u), one);
    (void)num;
    const float64x2_t u_sh = vdivq_f64(num_fix, vaddq_f64(u, sqrt3));
    u = vbslq_f64(shift_mask, u_sh, u);

    const float64x2_t u2 = vmulq_f64(u, u);
    const float64x2_t u3 = vmulq_f64(u2, u);

    float64x2_t p = vdupq_n_f64(1.0 / 21.0);
    p = vfmaq_f64(vdupq_n_f64(-1.0 / 19.0), p, u2);
    p = vfmaq_f64(vdupq_n_f64( 1.0 / 17.0), p, u2);
    p = vfmaq_f64(vdupq_n_f64(-1.0 / 15.0), p, u2);
    p = vfmaq_f64(vdupq_n_f64( 1.0 / 13.0), p, u2);
    p = vfmaq_f64(vdupq_n_f64(-1.0 / 11.0), p, u2);
    p = vfmaq_f64(vdupq_n_f64( 1.0 / 9.0),  p, u2);
    p = vfmaq_f64(vdupq_n_f64(-1.0 / 7.0),  p, u2);
    p = vfmaq_f64(vdupq_n_f64( 1.0 / 5.0),  p, u2);
    p = vfmaq_f64(vdupq_n_f64(-1.0 / 3.0),  p, u2);

    float64x2_t res = vfmaq_f64(u, p, u3);
    res = vaddq_f64(res, vbslq_f64(shift_mask, pi_6, vdupq_n_f64(0.0)));
    res = vbslq_f64(inv_mask, vsubq_f64(pi_2, res), res);
    return res;
}

inline float64x2_t neon_atan2_f64(float64x2_t y, float64x2_t x) noexcept
{
    const float64x2_t zero = vdupq_n_f64(0.0);
    const float64x2_t pi = vdupq_n_f64(kPi);
    const float64x2_t half_pi = vdupq_n_f64(kHalfPi);

    const float64x2_t ax = neon_abs_f64(x);
    const float64x2_t ay = neon_abs_f64(y);
    const uint64x2_t x_zero = vceqq_f64(ax, zero);
    const uint64x2_t y_zero = vceqq_f64(ay, zero);

    const float64x2_t safe_ax = vbslq_f64(x_zero, vdupq_n_f64(1.0), ax);
    float64x2_t angle = neon_atan_pos_f64(vdivq_f64(ay, safe_ax));
    angle = vbslq_f64(x_zero, half_pi, angle);

    const uint64x2_t x_neg = vcltq_f64(x, zero);
    angle = vbslq_f64(x_neg, vsubq_f64(pi, angle), angle);

    const uint64x2_t both_zero = vandq_u64(x_zero, y_zero);
    angle = vbslq_f64(both_zero, zero, angle);

    const uint64x2_t sign_bit = vdupq_n_u64(0x8000000000000000ULL);
    const uint64x2_t y_sign = vandq_u64(vreinterpretq_u64_f64(y), sign_bit);
    return vreinterpretq_f64_u64(veorq_u64(vreinterpretq_u64_f64(angle), y_sign));
}

shopy_simd_status_t neon_haversine_batch(
    const double *lat1, const double *lon1,
    const double *lat2, const double *lon2,
    double *out, size_t count) noexcept
{
    if (count == 0u) {
        return SHOPY_SIMD_OK;
    }
    if (!lat1 || !lon1 || !lat2 || !lon2 || !out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    const float64x2_t deg2rad = vdupq_n_f64(kDegToRad);
    const float64x2_t half_deg2rad = vdupq_n_f64(0.5 * kDegToRad);
    const float64x2_t one = vdupq_n_f64(1.0);
    const float64x2_t zero = vdupq_n_f64(0.0);
    const float64x2_t two_r = vdupq_n_f64(2.0 * kEarthMeanRadiusM);

    size_t i = 0u;
    for (; i + 2u <= count; i += 2u) {
        const float64x2_t v_lat1_d = vld1q_f64(lat1 + i);
        const float64x2_t v_lon1_d = vld1q_f64(lon1 + i);
        const float64x2_t v_lat2_d = vld1q_f64(lat2 + i);
        const float64x2_t v_lon2_d = vld1q_f64(lon2 + i);
        const float64x2_t v_lat1 = vmulq_f64(v_lat1_d, deg2rad);
        const float64x2_t v_lat2 = vmulq_f64(v_lat2_d, deg2rad);

        float64x2_t s_dlat, s_dlon, s_lat1, c_lat1, s_lat2, c_lat2, c_unused;
        neon_sincos_f64(vmulq_f64(vsubq_f64(v_lat2_d, v_lat1_d), half_deg2rad), s_dlat, c_unused);
        neon_sincos_f64(vmulq_f64(vsubq_f64(v_lon2_d, v_lon1_d), half_deg2rad), s_dlon, c_unused);
        neon_sincos_f64(v_lat1, s_lat1, c_lat1);
        neon_sincos_f64(v_lat2, s_lat2, c_lat2);
        (void)s_lat1;
        (void)s_lat2;

        float64x2_t a = vfmaq_f64(
            vmulq_f64(s_dlat, s_dlat),
            vmulq_f64(c_lat1, c_lat2),
            vmulq_f64(s_dlon, s_dlon));
        a = vminq_f64(one, vmaxq_f64(zero, a));

        const float64x2_t angle = neon_atan2_f64(
            vsqrtq_f64(a), vsqrtq_f64(vsubq_f64(one, a)));
        vst1q_f64(out + i, vmulq_f64(two_r, angle));
    }

    if (i < count) {
        return scalar_kernels().haversine_batch(
            lat1 + i, lon1 + i, lat2 + i, lon2 + i, out + i, count - i);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t neon_vincenty_batch(
    const double *lat1, const double *lon1,
    const double *lat2, const double *lon2,
    double *out, size_t count) noexcept
{
    return scalar_kernels().vincenty_batch(lat1, lon1, lat2, lon2, out, count);
}

shopy_simd_status_t neon_project_equirect_batch(
    const shopy_geo_origin_t *origin,
    const double *lat, const double *lon,
    double *x_out, double *y_out, size_t count) noexcept
{
    if (count == 0u) {
        return origin ? SHOPY_SIMD_OK : SHOPY_SIMD_ERR_INVALID_ARG;
    }
    if (!origin || !lat || !lon || !x_out || !y_out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    const float64x2_t lat0 = vdupq_n_f64(origin->lat0_deg);
    const float64x2_t lon0 = vdupq_n_f64(origin->lon0_deg);
    const float64x2_t mx = vdupq_n_f64(origin->parallel_m_per_rad * kDegToRad);
    const float64x2_t my = vdupq_n_f64(origin->meridional_m_per_rad * kDegToRad);

    size_t i = 0u;
    for (; i + 2u <= count; i += 2u) {
        vst1q_f64(x_out + i, vmulq_f64(vsubq_f64(vld1q_f64(lon + i), lon0), mx));
        vst1q_f64(y_out + i, vmulq_f64(vsubq_f64(vld1q_f64(lat + i), lat0), my));
    }

    if (i < count) {
        return scalar_kernels().project_equirect_batch(
            origin, lat + i, lon + i, x_out + i, y_out + i, count - i);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t neon_project_utm37s_batch(
    const double *lat, const double *lon,
    double *easting_out, double *northing_out, size_t count) noexcept
{
    return scalar_kernels().project_utm37s_batch(lat, lon, easting_out, northing_out, count);
}

shopy_simd_status_t neon_planar_dist_batch(
    const double *x1, const double *y1,
    const double *x2, const double *y2,
    double *out, size_t count) noexcept
{
    if (count == 0u) {
        return SHOPY_SIMD_OK;
    }
    if (!x1 || !y1 || !x2 || !y2 || !out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    size_t i = 0u;
    for (; i + 2u <= count; i += 2u) {
        const float64x2_t dx = vsubq_f64(vld1q_f64(x2 + i), vld1q_f64(x1 + i));
        const float64x2_t dy = vsubq_f64(vld1q_f64(y2 + i), vld1q_f64(y1 + i));
        const float64x2_t d2 = vfmaq_f64(vmulq_f64(dy, dy), dx, dx);
        vst1q_f64(out + i, vsqrtq_f64(d2));
    }

    if (i < count) {
        return scalar_kernels().planar_dist_batch(
            x1 + i, y1 + i, x2 + i, y2 + i, out + i, count - i);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t neon_pairwise_planar_matrix(
    const double *xa, const double *ya, size_t na,
    const double *xb, const double *yb, size_t nb,
    double *matrix_out) noexcept
{
    if (na == 0u || nb == 0u) {
        return SHOPY_SIMD_OK;
    }
    if (!xa || !ya || !xb || !yb || !matrix_out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    for (size_t i = 0u; i < na; ++i) {
        const float64x2_t xi = vdupq_n_f64(xa[i]);
        const float64x2_t yi = vdupq_n_f64(ya[i]);
        double *row = matrix_out + i * nb;

        size_t j = 0u;
        for (; j + 2u <= nb; j += 2u) {
            const float64x2_t dx = vsubq_f64(vld1q_f64(xb + j), xi);
            const float64x2_t dy = vsubq_f64(vld1q_f64(yb + j), yi);
            const float64x2_t d2 = vfmaq_f64(vmulq_f64(dy, dy), dx, dx);
            vst1q_f64(row + j, vsqrtq_f64(d2));
        }
        for (; j < nb; ++j) {
            const double dx = xb[j] - xa[i];
            const double dy = yb[j] - ya[i];
            row[j] = std::sqrt(dx * dx + dy * dy);
        }
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t neon_pairwise_haversine_matrix(
    const double *lata, const double *lona, size_t na,
    const double *latb, const double *lonb, size_t nb,
    double *matrix_out) noexcept
{
    if (na == 0u || nb == 0u) {
        return SHOPY_SIMD_OK;
    }
    if (!lata || !lona || !latb || !lonb || !matrix_out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    const float64x2_t deg2rad = vdupq_n_f64(kDegToRad);
    const float64x2_t half = vdupq_n_f64(0.5);
    const float64x2_t one = vdupq_n_f64(1.0);
    const float64x2_t zero = vdupq_n_f64(0.0);
    const float64x2_t two_r = vdupq_n_f64(2.0 * kEarthMeanRadiusM);

    for (size_t i = 0u; i < na; ++i) {
        const double lat1_rad = lata[i] * kDegToRad;
        const double lon1_rad = lona[i] * kDegToRad;
        const double cos_lat1 = std::cos(lat1_rad);
        const float64x2_t v_lat1 = vdupq_n_f64(lat1_rad);
        const float64x2_t v_lon1 = vdupq_n_f64(lon1_rad);
        const float64x2_t v_clat1 = vdupq_n_f64(cos_lat1);
        double *row = matrix_out + i * nb;

        size_t j = 0u;
        for (; j + 2u <= nb; j += 2u) {
            const float64x2_t v_lat2 = vmulq_f64(vld1q_f64(latb + j), deg2rad);
            const float64x2_t v_lon2 = vmulq_f64(vld1q_f64(lonb + j), deg2rad);

            float64x2_t s_dlat, s_dlon, s_lat2, c_lat2, c_unused;
            neon_sincos_f64(vmulq_f64(vsubq_f64(v_lat2, v_lat1), half), s_dlat, c_unused);
            neon_sincos_f64(vmulq_f64(vsubq_f64(v_lon2, v_lon1), half), s_dlon, c_unused);
            neon_sincos_f64(v_lat2, s_lat2, c_lat2);
            (void)s_lat2;

            float64x2_t a = vfmaq_f64(
                vmulq_f64(s_dlat, s_dlat),
                vmulq_f64(v_clat1, c_lat2),
                vmulq_f64(s_dlon, s_dlon));
            a = vminq_f64(one, vmaxq_f64(zero, a));
            const float64x2_t angle = neon_atan2_f64(
                vsqrtq_f64(a), vsqrtq_f64(vsubq_f64(one, a)));
            vst1q_f64(row + j, vmulq_f64(two_r, angle));
        }

        for (; j < nb; ++j) {
            const double lat2 = latb[j] * kDegToRad;
            const double lon2 = lonb[j] * kDegToRad;
            const double s_dlat = std::sin(0.5 * (lat2 - lat1_rad));
            const double s_dlon = std::sin(0.5 * (lon2 - lon1_rad));
            double a = s_dlat * s_dlat + cos_lat1 * std::cos(lat2) * s_dlon * s_dlon;
            a = std::clamp(a, 0.0, 1.0);
            row[j] = kEarthMeanRadiusM * 2.0 * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
        }
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t neon_vec_dot_f64(
    const double *a, const double *b, size_t count, double *dot_out) noexcept
{
    if (!dot_out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }
    if (count == 0u) {
        *dot_out = 0.0;
        return SHOPY_SIMD_OK;
    }
    if (!a || !b) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    float64x2_t acc0 = vdupq_n_f64(0.0);
    float64x2_t acc1 = vdupq_n_f64(0.0);
    size_t i = 0u;
    for (; i + 4u <= count; i += 4u) {
        acc0 = vfmaq_f64(acc0, vld1q_f64(a + i), vld1q_f64(b + i));
        acc1 = vfmaq_f64(acc1, vld1q_f64(a + i + 2u), vld1q_f64(b + i + 2u));
    }
    float64x2_t acc = vaddq_f64(acc0, acc1);
    for (; i + 2u <= count; i += 2u) {
        acc = vfmaq_f64(acc, vld1q_f64(a + i), vld1q_f64(b + i));
    }
    double total = vaddvq_f64(acc);
    for (; i < count; ++i) {
        total += a[i] * b[i];
    }
    *dot_out = total;
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t neon_vec_l2_sq_f64(
    const double *a, const double *b, size_t count, double *l2_sq_out) noexcept
{
    if (!l2_sq_out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }
    if (count == 0u) {
        *l2_sq_out = 0.0;
        return SHOPY_SIMD_OK;
    }
    if (!a || !b) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    float64x2_t acc0 = vdupq_n_f64(0.0);
    float64x2_t acc1 = vdupq_n_f64(0.0);
    size_t i = 0u;
    for (; i + 4u <= count; i += 4u) {
        const float64x2_t d0 = vsubq_f64(vld1q_f64(a + i), vld1q_f64(b + i));
        const float64x2_t d1 = vsubq_f64(vld1q_f64(a + i + 2u), vld1q_f64(b + i + 2u));
        acc0 = vfmaq_f64(acc0, d0, d0);
        acc1 = vfmaq_f64(acc1, d1, d1);
    }
    float64x2_t acc = vaddq_f64(acc0, acc1);
    for (; i + 2u <= count; i += 2u) {
        const float64x2_t d = vsubq_f64(vld1q_f64(a + i), vld1q_f64(b + i));
        acc = vfmaq_f64(acc, d, d);
    }
    double total = vaddvq_f64(acc);
    for (; i < count; ++i) {
        const double d = a[i] - b[i];
        total += d * d;
    }
    *l2_sq_out = total;
    return SHOPY_SIMD_OK;
}

const KernelTable kNeonTable = {
    &neon_haversine_batch,
    &neon_vincenty_batch,
    &neon_project_equirect_batch,
    &neon_project_utm37s_batch,
    &neon_planar_dist_batch,
    &neon_pairwise_planar_matrix,
    &neon_pairwise_haversine_matrix,
    &neon_vec_dot_f64,
    &neon_vec_l2_sq_f64,
};

} /* namespace */

const KernelTable &neon_kernels() noexcept
{
    return kNeonTable;
}

} /* namespace shopy::simd */

#endif /* __aarch64__ || _M_ARM64 */
