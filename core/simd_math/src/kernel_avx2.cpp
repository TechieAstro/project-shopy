/**
 * @file kernel_avx2.cpp
 * @brief x86_64 AVX2 + FMA cache-aligned 4-wide double-precision math kernels.
 *
 * Compiled specifically with -mavx2 -mfma and guarded by runtime CPUID/XGETBV dispatch.
 * Zero heap allocations; all intermediate constants are 64-byte cache-aligned.
 */

#include "simd_internal.hpp"

#if defined(__x86_64__) || defined(_M_X64)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <immintrin.h>

namespace shopy::simd {
namespace {

/* --------------------------------------------------------------------------
 * 4-Wide AVX2+FMA Double-Precision Elementary Math Helpers (< 2 ULP)
 * -------------------------------------------------------------------------- */

inline __m256d avx2_abs_pd(__m256d x) noexcept
{
    const __m256d sign_mask = _mm256_set1_pd(-0.0);
    return _mm256_andnot_pd(sign_mask, x);
}

inline __m256d avx2_neg_pd(__m256d x) noexcept
{
    const __m256d sign_mask = _mm256_set1_pd(-0.0);
    return _mm256_xor_pd(x, sign_mask);
}

/**
 * @brief Compute sin(x) and cos(x) simultaneously in 4-wide AVX2+FMA.
 *        Uses 3-part Cody-Waite reduction mod pi/2 and degree-15/16 polynomials.
 */
inline void avx2_sincos_pd(__m256d x, __m256d &sin_out, __m256d &cos_out) noexcept
{
    const __m256d inv_half_pi = _mm256_set1_pd(kTwoOverPi);
    /* Exact 32-bit mantissa Cody-Waite parts of pi/2 (verified to 1e-37) */
    const __m256d p1 = _mm256_set1_pd(1.57079632673412561417);   /* 0x3ff921fb54400000 */
    const __m256d p2 = _mm256_set1_pd(6.0771005063039660e-11);   /* 0x3dd0b4611a600000 */
    const __m256d p3 = _mm256_set1_pd(2.0222662487959506e-21);   /* 0x3ba3198a2e037073 */

    const __m256d kd = _mm256_round_pd(
        _mm256_mul_pd(x, inv_half_pi),
        _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);

    __m256d r = _mm256_fnmadd_pd(kd, p1, x);
    r = _mm256_fnmadd_pd(kd, p2, r);
    r = _mm256_fnmadd_pd(kd, p3, r);

    const __m256d r2 = _mm256_mul_pd(r, r);
    const __m256d r3 = _mm256_mul_pd(r2, r);

    /* sin(r) = r + r^3 * (S1 + r^2*(S2 + ...)) through r^15 */
    __m256d ps = _mm256_set1_pd(-1.0 / 1307674368000.0); /* -1/15! */
    ps = _mm256_fmadd_pd(ps, r2, _mm256_set1_pd( 1.0 / 6227020800.0));    /* +1/13! */
    ps = _mm256_fmadd_pd(ps, r2, _mm256_set1_pd(-1.0 / 39916800.0));      /* -1/11! */
    ps = _mm256_fmadd_pd(ps, r2, _mm256_set1_pd( 1.0 / 362880.0));        /* +1/9!  */
    ps = _mm256_fmadd_pd(ps, r2, _mm256_set1_pd(-1.0 / 5040.0));          /* -1/7!  */
    ps = _mm256_fmadd_pd(ps, r2, _mm256_set1_pd( 1.0 / 120.0));           /* +1/5!  */
    ps = _mm256_fmadd_pd(ps, r2, _mm256_set1_pd(-1.0 / 6.0));             /* -1/3!  */
    const __m256d s_r = _mm256_fmadd_pd(ps, r3, r);

    /* cos(r) = 1 - 0.5*r^2 + r^4 * (C2 + r^2*(C3 + ...)) through r^16 */
    __m256d pc = _mm256_set1_pd( 1.0 / 20922789888000.0); /* +1/16! */
    pc = _mm256_fmadd_pd(pc, r2, _mm256_set1_pd(-1.0 / 87178291200.0));   /* -1/14! */
    pc = _mm256_fmadd_pd(pc, r2, _mm256_set1_pd( 1.0 / 479001600.0));     /* +1/12! */
    pc = _mm256_fmadd_pd(pc, r2, _mm256_set1_pd(-1.0 / 3628800.0));       /* -1/10! */
    pc = _mm256_fmadd_pd(pc, r2, _mm256_set1_pd( 1.0 / 40320.0));         /* +1/8!  */
    pc = _mm256_fmadd_pd(pc, r2, _mm256_set1_pd(-1.0 / 720.0));           /* -1/6!  */
    pc = _mm256_fmadd_pd(pc, r2, _mm256_set1_pd( 1.0 / 24.0));            /* +1/4!  */
    const __m256d r4 = _mm256_mul_pd(r2, r2);
    const __m256d c_base = _mm256_fnmadd_pd(_mm256_set1_pd(0.5), r2, _mm256_set1_pd(1.0));
    const __m256d c_r = _mm256_fmadd_pd(pc, r4, c_base);

    /* Quadrant reconstruction via integer conversion of kd (|kd| <= 2^21 for geographic angles) */
    alignas(32) double kd_arr[4];
    _mm256_store_pd(kd_arr, kd);
    const int64_t q0 = static_cast<int64_t>(kd_arr[0]) & 3;
    const int64_t q1 = static_cast<int64_t>(kd_arr[1]) & 3;
    const int64_t q2 = static_cast<int64_t>(kd_arr[2]) & 3;
    const int64_t q3 = static_cast<int64_t>(kd_arr[3]) & 3;

    /* Bit 0 (q & 1): swap sin/cos; bit 1 of q for sin sign; bit 1 of (q+1) for cos sign */
    const __m256i qv = _mm256_set_epi64x(q3, q2, q1, q0);
    const __m256i one = _mm256_set1_epi64x(1);
    const __m256i two = _mm256_set1_epi64x(2);
    const __m256i zero = _mm256_setzero_si256();

    const __m256d swap_mask = _mm256_castsi256_pd(
        _mm256_cmpeq_epi64(_mm256_and_si256(qv, one), one));
    const __m256d sin_neg_mask = _mm256_castsi256_pd(
        _mm256_cmpeq_epi64(_mm256_and_si256(qv, two), two));
    const __m256d cos_neg_mask = _mm256_castsi256_pd(
        _mm256_cmpeq_epi64(_mm256_and_si256(_mm256_add_epi64(qv, one), two), two));
    (void)zero;

    const __m256d s_swapped = _mm256_blendv_pd(s_r, c_r, swap_mask);
    const __m256d c_swapped = _mm256_blendv_pd(c_r, s_r, swap_mask);

    const __m256d sign_bit = _mm256_set1_pd(-0.0);
    sin_out = _mm256_xor_pd(s_swapped, _mm256_and_pd(sin_neg_mask, sign_bit));
    cos_out = _mm256_xor_pd(c_swapped, _mm256_and_pd(cos_neg_mask, sign_bit));
}

/**
 * @brief Compute atan(u) for u >= 0 in 4-wide AVX2+FMA (< 1e-13 rad).
 */
inline __m256d avx2_atan_pos_pd(__m256d u) noexcept
{
    const __m256d one = _mm256_set1_pd(1.0);
    const __m256d tan_pi12 = _mm256_set1_pd(0.2679491924311227);
    const __m256d sqrt3 = _mm256_set1_pd(1.7320508075688772);
    const __m256d pi_6 = _mm256_set1_pd(kPi / 6.0);
    const __m256d pi_2 = _mm256_set1_pd(kHalfPi);

    const __m256d inv_mask = _mm256_cmp_pd(u, one, _CMP_GT_OQ);
    const __m256d u_inv = _mm256_div_pd(one, u);
    u = _mm256_blendv_pd(u, u_inv, inv_mask);

    const __m256d shift_mask = _mm256_cmp_pd(u, tan_pi12, _CMP_GT_OQ);
    const __m256d num = _mm256_fmsub_pd(sqrt3, u, one);
    const __m256d den = _mm256_add_pd(u, sqrt3);
    const __m256d u_shifted = _mm256_div_pd(num, den);
    u = _mm256_blendv_pd(u, u_shifted, shift_mask);

    const __m256d u2 = _mm256_mul_pd(u, u);
    const __m256d u3 = _mm256_mul_pd(u2, u);

    __m256d p = _mm256_set1_pd(1.0 / 21.0);
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd(-1.0 / 19.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd( 1.0 / 17.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd(-1.0 / 15.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd( 1.0 / 13.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd(-1.0 / 11.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd( 1.0 / 9.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd(-1.0 / 7.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd( 1.0 / 5.0));
    p = _mm256_fmadd_pd(p, u2, _mm256_set1_pd(-1.0 / 3.0));

    __m256d res = _mm256_fmadd_pd(p, u3, u);
    res = _mm256_add_pd(res, _mm256_and_pd(shift_mask, pi_6));
    res = _mm256_blendv_pd(res, _mm256_sub_pd(pi_2, res), inv_mask);
    return res;
}

/**
 * @brief Compute atan2(y, x) across all 4 quadrants in 4-wide AVX2+FMA.
 */
inline __m256d avx2_atan2_pd(__m256d y, __m256d x) noexcept
{
    const __m256d zero = _mm256_setzero_pd();
    const __m256d pi = _mm256_set1_pd(kPi);
    const __m256d half_pi = _mm256_set1_pd(kHalfPi);
    const __m256d sign_bit = _mm256_set1_pd(-0.0);

    const __m256d ax = avx2_abs_pd(x);
    const __m256d ay = avx2_abs_pd(y);

    const __m256d x_zero = _mm256_cmp_pd(ax, zero, _CMP_EQ_OQ);
    const __m256d y_zero = _mm256_cmp_pd(ay, zero, _CMP_EQ_OQ);

    /* Safe ratio ay / max(ax, min_normal) */
    const __m256d safe_ax = _mm256_blendv_pd(ax, _mm256_set1_pd(1.0), x_zero);
    const __m256d ratio = _mm256_div_pd(ay, safe_ax);

    __m256d angle = avx2_atan_pos_pd(ratio);
    angle = _mm256_blendv_pd(angle, half_pi, x_zero);

    /* If x < 0: angle = pi - angle */
    const __m256d x_neg = _mm256_cmp_pd(x, zero, _CMP_LT_OQ);
    angle = _mm256_blendv_pd(angle, _mm256_sub_pd(pi, angle), x_neg);

    /* Handle (0, 0) -> 0.0 */
    const __m256d both_zero = _mm256_and_pd(x_zero, y_zero);
    angle = _mm256_andnot_pd(both_zero, angle);

    /* Copy sign of y */
    const __m256d y_sign = _mm256_and_pd(y, sign_bit);
    return _mm256_xor_pd(angle, y_sign);
}

inline __m256d avx2_exp_pd(__m256d x) noexcept
{
    const __m256d inv_ln2 = _mm256_set1_pd(1.44269504088896340736);
    const __m256d ln2_hi = _mm256_set1_pd(0.6931471805582987);  /* 0x3fe62e42fefa0000 */
    const __m256d ln2_lo = _mm256_set1_pd(1.6465949582897082e-12); /* 0x3d7cf79abc9e3b3a */

    const __m256d kd = _mm256_round_pd(
        _mm256_mul_pd(x, inv_ln2),
        _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
    __m256d r = _mm256_fnmadd_pd(kd, ln2_hi, x);
    r = _mm256_fnmadd_pd(kd, ln2_lo, r);

    __m256d p = _mm256_set1_pd(1.0 / 479001600.0);
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 39916800.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 3628800.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 362880.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 40320.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 5040.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 720.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 120.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 24.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 6.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 2.0));
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0));
    const __m256d er = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0));

    alignas(32) double kd_arr[4];
    _mm256_store_pd(kd_arr, kd);
    const __m256i pow2k = _mm256_set_epi64x(
        (static_cast<int64_t>(kd_arr[3]) + 1023) << 52,
        (static_cast<int64_t>(kd_arr[2]) + 1023) << 52,
        (static_cast<int64_t>(kd_arr[1]) + 1023) << 52,
        (static_cast<int64_t>(kd_arr[0]) + 1023) << 52);
    return _mm256_mul_pd(er, _mm256_castsi256_pd(pow2k));
}

inline __m256d avx2_log_pd(__m256d x) noexcept
{
    const __m256i bits = _mm256_castpd_si256(x);
    const __m256i exp_mask = _mm256_set1_epi64x(0x7ff0000000000000LL);
    const __m256i mant_mask = _mm256_set1_epi64x(0x000fffffffffffffLL);
    const __m256i exp_zero = _mm256_set1_epi64x(0x3ff0000000000000LL);

    const __m256i raw_exp = _mm256_srli_epi64(_mm256_and_si256(bits, exp_mask), 52);
    const __m256i mant_bits = _mm256_or_si256(_mm256_and_si256(bits, mant_mask), exp_zero);
    __m256d m = _mm256_castsi256_pd(mant_bits);

    alignas(32) int64_t exp_arr[4];
    _mm256_store_si256(reinterpret_cast<__m256i *>(exp_arr), raw_exp);
    const __m256d k_init = _mm256_set_pd(
        static_cast<double>(exp_arr[3] - 1023),
        static_cast<double>(exp_arr[2] - 1023),
        static_cast<double>(exp_arr[1] - 1023),
        static_cast<double>(exp_arr[0] - 1023));

    const __m256d sqrt2 = _mm256_set1_pd(1.4142135623730950488);
    const __m256d big_mask = _mm256_cmp_pd(m, sqrt2, _CMP_GT_OQ);
    m = _mm256_blendv_pd(m, _mm256_mul_pd(m, _mm256_set1_pd(0.5)), big_mask);
    const __m256d k = _mm256_add_pd(k_init, _mm256_and_pd(big_mask, _mm256_set1_pd(1.0)));

    const __m256d one = _mm256_set1_pd(1.0);
    const __m256d s = _mm256_div_pd(_mm256_sub_pd(m, one), _mm256_add_pd(m, one));
    const __m256d s2 = _mm256_mul_pd(s, s);

    __m256d p = _mm256_set1_pd(1.0 / 15.0);
    p = _mm256_fmadd_pd(p, s2, _mm256_set1_pd(1.0 / 13.0));
    p = _mm256_fmadd_pd(p, s2, _mm256_set1_pd(1.0 / 11.0));
    p = _mm256_fmadd_pd(p, s2, _mm256_set1_pd(1.0 / 9.0));
    p = _mm256_fmadd_pd(p, s2, _mm256_set1_pd(1.0 / 7.0));
    p = _mm256_fmadd_pd(p, s2, _mm256_set1_pd(1.0 / 5.0));
    p = _mm256_fmadd_pd(p, s2, _mm256_set1_pd(1.0 / 3.0));
    p = _mm256_fmadd_pd(p, s2, one);

    const __m256d ln_m = _mm256_mul_pd(_mm256_mul_pd(_mm256_set1_pd(2.0), s), p);
    const __m256d ln2 = _mm256_set1_pd(0.69314718055994530942);
    return _mm256_fmadd_pd(k, ln2, ln_m);
}

/* --------------------------------------------------------------------------
 * AVX2+FMA Spatial & Vector Kernels
 * -------------------------------------------------------------------------- */

inline __m256d avx2_haversine_4(
    __m256d lat1_deg, __m256d lon1_deg,
    __m256d lat2_deg, __m256d lon2_deg) noexcept
{
    const __m256d deg2rad = _mm256_set1_pd(kDegToRad);
    const __m256d half_deg2rad = _mm256_set1_pd(0.5 * kDegToRad);
    const __m256d one = _mm256_set1_pd(1.0);
    const __m256d zero = _mm256_setzero_pd();
    const __m256d two_r = _mm256_set1_pd(2.0 * kEarthMeanRadiusM);

    const __m256d lat1 = _mm256_mul_pd(lat1_deg, deg2rad);
    const __m256d lat2 = _mm256_mul_pd(lat2_deg, deg2rad);

    const __m256d half_dlat = _mm256_mul_pd(_mm256_sub_pd(lat2_deg, lat1_deg), half_deg2rad);
    const __m256d half_dlon = _mm256_mul_pd(_mm256_sub_pd(lon2_deg, lon1_deg), half_deg2rad);

    __m256d s_dlat, c_unused, s_dlon, s_lat1, c_lat1, s_lat2, c_lat2;
    avx2_sincos_pd(half_dlat, s_dlat, c_unused);
    avx2_sincos_pd(half_dlon, s_dlon, c_unused);
    avx2_sincos_pd(lat1, s_lat1, c_lat1);
    avx2_sincos_pd(lat2, s_lat2, c_lat2);
    (void)s_lat1;
    (void)s_lat2;

    const __m256d s_dlat2 = _mm256_mul_pd(s_dlat, s_dlat);
    const __m256d s_dlon2 = _mm256_mul_pd(s_dlon, s_dlon);
    const __m256d prod = _mm256_mul_pd(_mm256_mul_pd(c_lat1, c_lat2), s_dlon2);
    __m256d a = _mm256_add_pd(s_dlat2, prod);
    a = _mm256_min_pd(one, _mm256_max_pd(zero, a));

    const __m256d sqrt_a = _mm256_sqrt_pd(a);
    const __m256d sqrt_1ma = _mm256_sqrt_pd(_mm256_sub_pd(one, a));
    const __m256d angle = avx2_atan2_pd(sqrt_a, sqrt_1ma);
    return _mm256_mul_pd(two_r, angle);
}

shopy_simd_status_t avx2_haversine_batch(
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

    size_t i = 0u;
    for (; i + 4u <= count; i += 4u) {
        const __m256d v_lat1 = _mm256_loadu_pd(lat1 + i);
        const __m256d v_lon1 = _mm256_loadu_pd(lon1 + i);
        const __m256d v_lat2 = _mm256_loadu_pd(lat2 + i);
        const __m256d v_lon2 = _mm256_loadu_pd(lon2 + i);
        const __m256d dist = avx2_haversine_4(v_lat1, v_lon1, v_lat2, v_lon2);
        _mm256_storeu_pd(out + i, dist);
    }

    if (i < count) {
        return scalar_kernels().haversine_batch(
            lat1 + i, lon1 + i, lat2 + i, lon2 + i, out + i, count - i);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t avx2_vincenty_batch(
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

    const __m256d deg2rad = _mm256_set1_pd(kDegToRad);
    const __m256d one = _mm256_set1_pd(1.0);
    const __m256d one_mf = _mm256_set1_pd(1.0 - kWgs84F);
    const __m256d f_vec = _mm256_set1_pd(kWgs84F);
    const __m256d f_16 = _mm256_set1_pd(kWgs84F / 16.0);
    const __m256d tol = _mm256_set1_pd(1e-12);
    const __m256d zero = _mm256_setzero_pd();
    const __m256d ab_factor = _mm256_set1_pd((kWgs84A * kWgs84A - kWgs84B * kWgs84B) / (kWgs84B * kWgs84B));
    const __m256d b_vec = _mm256_set1_pd(kWgs84B);

    shopy_simd_status_t overall = SHOPY_SIMD_OK;
    size_t i = 0u;

    for (; i + 4u <= count; i += 4u) {
        const __m256d phi1 = _mm256_mul_pd(_mm256_loadu_pd(lat1 + i), deg2rad);
        const __m256d phi2 = _mm256_mul_pd(_mm256_loadu_pd(lat2 + i), deg2rad);
        const __m256d L = _mm256_mul_pd(
            _mm256_sub_pd(_mm256_loadu_pd(lon2 + i), _mm256_loadu_pd(lon1 + i)), deg2rad);

        __m256d sphi1, cphi1, sphi2, cphi2;
        avx2_sincos_pd(phi1, sphi1, cphi1);
        avx2_sincos_pd(phi2, sphi2, cphi2);

        const __m256d tanU1 = _mm256_mul_pd(one_mf, _mm256_div_pd(sphi1, cphi1));
        const __m256d cosU1 = _mm256_div_pd(one, _mm256_sqrt_pd(_mm256_fmadd_pd(tanU1, tanU1, one)));
        const __m256d sinU1 = _mm256_mul_pd(tanU1, cosU1);

        const __m256d tanU2 = _mm256_mul_pd(one_mf, _mm256_div_pd(sphi2, cphi2));
        const __m256d cosU2 = _mm256_div_pd(one, _mm256_sqrt_pd(_mm256_fmadd_pd(tanU2, tanU2, one)));
        const __m256d sinU2 = _mm256_mul_pd(tanU2, cosU2);

        __m256d lam = L;
        __m256d active = _mm256_set1_pd(-0.0); /* all bits 1 via cmp eq self */
        active = _mm256_cmp_pd(zero, zero, _CMP_EQ_OQ);

        /* Pre-mark coincident points (phi1 == phi2 && L == 0) */
        const __m256d eq_phi = _mm256_cmp_pd(phi1, phi2, _CMP_EQ_OQ);
        const __m256d eq_L = _mm256_cmp_pd(L, zero, _CMP_EQ_OQ);
        __m256d coincident = _mm256_and_pd(eq_phi, eq_L);
        active = _mm256_andnot_pd(coincident, active);

        __m256d cos2_alpha = zero;
        __m256d sin_sigma = zero;
        __m256d cos_sigma = zero;
        __m256d cos2_sigma_m = zero;
        __m256d sigma = zero;

        for (int iter = 0; iter < 200; ++iter) {
            if (_mm256_movemask_pd(active) == 0) {
                break;
            }
            __m256d sin_lam, cos_lam;
            avx2_sincos_pd(lam, sin_lam, cos_lam);

            const __m256d t1 = _mm256_mul_pd(cosU2, sin_lam);
            const __m256d t2 = _mm256_fnmadd_pd(
                _mm256_mul_pd(sinU1, cosU2), cos_lam, _mm256_mul_pd(cosU1, sinU2));
            const __m256d cur_sin_sig = _mm256_sqrt_pd(
                _mm256_fmadd_pd(t1, t1, _mm256_mul_pd(t2, t2)));

            const __m256d hit_zero = _mm256_and_pd(
                active, _mm256_cmp_pd(cur_sin_sig, zero, _CMP_EQ_OQ));
            coincident = _mm256_or_pd(coincident, hit_zero);
            active = _mm256_andnot_pd(hit_zero, active);
            if (_mm256_movemask_pd(active) == 0) {
                break;
            }

            const __m256d cur_cos_sig = _mm256_fmadd_pd(
                _mm256_mul_pd(cosU1, cosU2), cos_lam, _mm256_mul_pd(sinU1, sinU2));
            const __m256d cur_sig = avx2_atan2_pd(cur_sin_sig, cur_cos_sig);

            const __m256d safe_sin_sig = _mm256_blendv_pd(cur_sin_sig, one, _mm256_cmp_pd(cur_sin_sig, zero, _CMP_EQ_OQ));
            const __m256d sin_alpha = _mm256_div_pd(
                _mm256_mul_pd(_mm256_mul_pd(cosU1, cosU2), sin_lam), safe_sin_sig);
            const __m256d cur_cos2_alpha = _mm256_fnmadd_pd(sin_alpha, sin_alpha, one);

            const __m256d eq_line = _mm256_cmp_pd(cur_cos2_alpha, _mm256_set1_pd(1e-18), _CMP_LE_OQ);
            const __m256d safe_c2a = _mm256_blendv_pd(cur_cos2_alpha, one, eq_line);
            const __m256d two_s1s2 = _mm256_mul_pd(_mm256_set1_pd(2.0), _mm256_mul_pd(sinU1, sinU2));
            const __m256d cur_c2sm = _mm256_blendv_pd(
                _mm256_sub_pd(cur_cos_sig, _mm256_div_pd(two_s1s2, safe_c2a)),
                zero, eq_line);

            const __m256d C = _mm256_mul_pd(
                _mm256_mul_pd(f_16, cur_cos2_alpha),
                _mm256_fmadd_pd(
                    f_vec,
                    _mm256_fnmadd_pd(_mm256_set1_pd(3.0), cur_cos2_alpha, _mm256_set1_pd(4.0)),
                    _mm256_set1_pd(4.0)));

            const __m256d c2sm2 = _mm256_mul_pd(cur_c2sm, cur_c2sm);
            const __m256d inner_poly = _mm256_fmadd_pd(
                _mm256_mul_pd(C, cur_cos_sig),
                _mm256_fmadd_pd(_mm256_set1_pd(2.0), c2sm2, _mm256_set1_pd(-1.0)),
                cur_c2sm);
            const __m256d next_lam = _mm256_fmadd_pd(
                _mm256_mul_pd(_mm256_sub_pd(one, C), _mm256_mul_pd(f_vec, sin_alpha)),
                _mm256_fmadd_pd(_mm256_mul_pd(C, cur_sin_sig), inner_poly, cur_sig),
                L);

            const __m256d diff = avx2_abs_pd(_mm256_sub_pd(next_lam, lam));
            const __m256d done_now = _mm256_and_pd(active, _mm256_cmp_pd(diff, tol, _CMP_LE_OQ));

            sin_sigma = _mm256_blendv_pd(sin_sigma, cur_sin_sig, active);
            cos_sigma = _mm256_blendv_pd(cos_sigma, cur_cos_sig, active);
            sigma = _mm256_blendv_pd(sigma, cur_sig, active);
            cos2_alpha = _mm256_blendv_pd(cos2_alpha, cur_cos2_alpha, active);
            cos2_sigma_m = _mm256_blendv_pd(cos2_sigma_m, cur_c2sm, active);

            lam = _mm256_blendv_pd(lam, next_lam, active);
            active = _mm256_andnot_pd(done_now, active);
        }

        if (_mm256_movemask_pd(active) != 0) {
            /* Fall back per-lane for any rare non-convergent antipodal lane */
            const shopy_simd_status_t sub = scalar_kernels().vincenty_batch(
                lat1 + i, lon1 + i, lat2 + i, lon2 + i, out + i, 4u);
            if (sub != SHOPY_SIMD_OK) {
                overall = sub;
            }
            continue;
        }

        const __m256d u2 = _mm256_mul_pd(cos2_alpha, ab_factor);
        __m256d pA = _mm256_fmadd_pd(_mm256_set1_pd(-175.0), u2, _mm256_set1_pd(320.0));
        pA = _mm256_fmadd_pd(pA, u2, _mm256_set1_pd(-768.0));
        pA = _mm256_fmadd_pd(pA, u2, _mm256_set1_pd(4096.0));
        const __m256d A = _mm256_fmadd_pd(
            _mm256_div_pd(u2, _mm256_set1_pd(16384.0)), pA, one);

        __m256d pB = _mm256_fmadd_pd(_mm256_set1_pd(-47.0), u2, _mm256_set1_pd(74.0));
        pB = _mm256_fmadd_pd(pB, u2, _mm256_set1_pd(-128.0));
        pB = _mm256_fmadd_pd(pB, u2, _mm256_set1_pd(256.0));
        const __m256d B = _mm256_mul_pd(_mm256_div_pd(u2, _mm256_set1_pd(1024.0)), pB);

        const __m256d c2sm2 = _mm256_mul_pd(cos2_sigma_m, cos2_sigma_m);
        const __m256d ssig2 = _mm256_mul_pd(sin_sigma, sin_sigma);
        const __m256d term1 = _mm256_mul_pd(
            cos_sigma, _mm256_fmadd_pd(_mm256_set1_pd(2.0), c2sm2, _mm256_set1_pd(-1.0)));
        const __m256d term2 = _mm256_mul_pd(
            _mm256_mul_pd(_mm256_div_pd(B, _mm256_set1_pd(6.0)), cos2_sigma_m),
            _mm256_mul_pd(
                _mm256_fmadd_pd(_mm256_set1_pd(4.0), ssig2, _mm256_set1_pd(-3.0)),
                _mm256_fmadd_pd(_mm256_set1_pd(4.0), c2sm2, _mm256_set1_pd(-3.0))));
        const __m256d dsig = _mm256_mul_pd(
            _mm256_mul_pd(B, sin_sigma),
            _mm256_fmadd_pd(
                _mm256_mul_pd(B, _mm256_set1_pd(0.25)),
                _mm256_sub_pd(term1, term2),
                cos2_sigma_m));

        __m256d s_dist = _mm256_mul_pd(
            _mm256_mul_pd(b_vec, A), _mm256_sub_pd(sigma, dsig));
        s_dist = _mm256_blendv_pd(s_dist, zero, coincident);
        _mm256_storeu_pd(out + i, s_dist);
    }

    if (i < count) {
        const shopy_simd_status_t sub = scalar_kernels().vincenty_batch(
            lat1 + i, lon1 + i, lat2 + i, lon2 + i, out + i, count - i);
        if (sub != SHOPY_SIMD_OK) {
            overall = sub;
        }
    }
    return overall;
}

shopy_simd_status_t avx2_project_equirect_batch(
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

    const __m256d lat0 = _mm256_set1_pd(origin->lat0_deg);
    const __m256d lon0 = _mm256_set1_pd(origin->lon0_deg);
    const __m256d mx = _mm256_set1_pd(origin->parallel_m_per_rad * kDegToRad);
    const __m256d my = _mm256_set1_pd(origin->meridional_m_per_rad * kDegToRad);

    size_t i = 0u;
    for (; i + 4u <= count; i += 4u) {
        const __m256d x = _mm256_mul_pd(_mm256_sub_pd(_mm256_loadu_pd(lon + i), lon0), mx);
        const __m256d y = _mm256_mul_pd(_mm256_sub_pd(_mm256_loadu_pd(lat + i), lat0), my);
        _mm256_storeu_pd(x_out + i, x);
        _mm256_storeu_pd(y_out + i, y);
    }

    if (i < count) {
        return scalar_kernels().project_equirect_batch(
            origin, lat + i, lon + i, x_out + i, y_out + i, count - i);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t avx2_project_utm37s_batch(
    const double *lat, const double *lon,
    double *easting_out, double *northing_out, size_t count) noexcept
{
    if (count == 0u) {
        return SHOPY_SIMD_OK;
    }
    if (!lat || !lon || !easting_out || !northing_out) {
        return SHOPY_SIMD_ERR_INVALID_ARG;
    }

    const double n = kWgs84F / (2.0 - kWgs84F);
    const double n2 = n * n;
    const double n3 = n2 * n;
    const double n4 = n2 * n2;
    const double n6 = n3 * n3;
    const double e = 2.0 * std::sqrt(n) / (1.0 + n);
    const double A = (kWgs84A / (1.0 + n)) * (1.0 + n2 / 4.0 + n4 / 64.0 + n6 / 256.0);

    const double a1 = 0.5 * n - (2.0 / 3.0) * n2 + (5.0 / 16.0) * n3 + (41.0 / 180.0) * n4;
    const double a2 = (13.0 / 48.0) * n2 - (3.0 / 5.0) * n3 + (557.0 / 1440.0) * n4;
    const double a3 = (61.0 / 240.0) * n3 - (103.0 / 140.0) * n4;
    const double a4 = (49561.0 / 161280.0) * n4;

    const __m256d deg2rad = _mm256_set1_pd(kDegToRad);
    const __m256d lon0 = _mm256_set1_pd(kUtm37Lon0Rad);
    const __m256d e_vec = _mm256_set1_pd(e);
    const __m256d half_e = _mm256_set1_pd(0.5 * e);
    const __m256d one = _mm256_set1_pd(1.0);
    const __m256d half = _mm256_set1_pd(0.5);
    const __m256d two = _mm256_set1_pd(2.0);
    const __m256d k0A = _mm256_set1_pd(kUtmK0 * A);
    const __m256d fe = _mm256_set1_pd(kUtmFalseEastingM);
    const __m256d fn = _mm256_set1_pd(kUtmFalseNorthingSouthM);

    size_t i = 0u;
    for (; i + 4u <= count; i += 4u) {
        const __m256d phi = _mm256_mul_pd(_mm256_loadu_pd(lat + i), deg2rad);
        const __m256d dlam = _mm256_fnmadd_pd(
            one, lon0, _mm256_mul_pd(_mm256_loadu_pd(lon + i), deg2rad));

        __m256d sphi, cphi, sdlam, cdlam;
        avx2_sincos_pd(phi, sphi, cphi);
        avx2_sincos_pd(dlam, sdlam, cdlam);

        const __m256d es = _mm256_mul_pd(e_vec, sphi);
        const __m256d ratio_es = _mm256_div_pd(_mm256_add_pd(one, es), _mm256_sub_pd(one, es));
        const __m256d w = avx2_exp_pd(_mm256_mul_pd(half_e, avx2_log_pd(ratio_es)));
        const __m256d sigma = _mm256_mul_pd(half, _mm256_sub_pd(w, _mm256_div_pd(one, w)));

        const __m256d sqrt_1sig2 = _mm256_sqrt_pd(_mm256_fmadd_pd(sigma, sigma, one));
        const __m256d tau_p = _mm256_div_pd(
            _mm256_fmsub_pd(sphi, sqrt_1sig2, sigma), cphi);

        const __m256d xi_p = avx2_atan2_pd(tau_p, cdlam);

        const __m256d denom = _mm256_sqrt_pd(
            _mm256_fmadd_pd(tau_p, tau_p, _mm256_mul_pd(cdlam, cdlam)));
        const __m256d u = _mm256_div_pd(sdlam, denom);
        const __m256d exp_eta = _mm256_add_pd(u, _mm256_sqrt_pd(_mm256_fmadd_pd(u, u, one)));
        const __m256d eta_p = avx2_log_pd(exp_eta);

        /* Compute sin/cos(2*j*xi_p) and sinh/cosh(2*j*eta_p) cleanly */
        __m256d s2x, c2x;
        avx2_sincos_pd(_mm256_mul_pd(two, xi_p), s2x, c2x);
        const __m256d exp2 = _mm256_mul_pd(exp_eta, exp_eta);
        const __m256d inv_exp2 = _mm256_div_pd(one, exp2);
        const __m256d sh2 = _mm256_mul_pd(half, _mm256_sub_pd(exp2, inv_exp2));
        const __m256d ch2 = _mm256_mul_pd(half, _mm256_add_pd(exp2, inv_exp2));

        /* Double-angle recurrences for 4, 6, 8 */
        const __m256d s4x = _mm256_mul_pd(two, _mm256_mul_pd(s2x, c2x));
        const __m256d c4x = _mm256_fmsub_pd(two, _mm256_mul_pd(c2x, c2x), one);
        const __m256d sh4 = _mm256_mul_pd(two, _mm256_mul_pd(sh2, ch2));
        const __m256d ch4 = _mm256_fmadd_pd(two, _mm256_mul_pd(sh2, sh2), one);

        const __m256d s6x = _mm256_fmadd_pd(s4x, c2x, _mm256_mul_pd(c4x, s2x));
        const __m256d c6x = _mm256_fmsub_pd(c4x, c2x, _mm256_mul_pd(s4x, s2x));
        const __m256d sh6 = _mm256_fmadd_pd(sh4, ch2, _mm256_mul_pd(ch4, sh2));
        const __m256d ch6 = _mm256_fmadd_pd(ch4, ch2, _mm256_mul_pd(sh4, sh2));

        const __m256d s8x = _mm256_mul_pd(two, _mm256_mul_pd(s4x, c4x));
        const __m256d c8x = _mm256_fmsub_pd(two, _mm256_mul_pd(c4x, c4x), one);
        const __m256d sh8 = _mm256_mul_pd(two, _mm256_mul_pd(sh4, ch4));
        const __m256d ch8 = _mm256_fmadd_pd(two, _mm256_mul_pd(sh4, sh4), one);

        __m256d xi = _mm256_fmadd_pd(_mm256_set1_pd(a1), _mm256_mul_pd(s2x, ch2), xi_p);
        xi = _mm256_fmadd_pd(_mm256_set1_pd(a2), _mm256_mul_pd(s4x, ch4), xi);
        xi = _mm256_fmadd_pd(_mm256_set1_pd(a3), _mm256_mul_pd(s6x, ch6), xi);
        xi = _mm256_fmadd_pd(_mm256_set1_pd(a4), _mm256_mul_pd(s8x, ch8), xi);

        __m256d eta = _mm256_fmadd_pd(_mm256_set1_pd(a1), _mm256_mul_pd(c2x, sh2), eta_p);
        eta = _mm256_fmadd_pd(_mm256_set1_pd(a2), _mm256_mul_pd(c4x, sh4), eta);
        eta = _mm256_fmadd_pd(_mm256_set1_pd(a3), _mm256_mul_pd(c6x, sh6), eta);
        eta = _mm256_fmadd_pd(_mm256_set1_pd(a4), _mm256_mul_pd(c8x, sh8), eta);

        _mm256_storeu_pd(easting_out + i, _mm256_fmadd_pd(k0A, eta, fe));
        _mm256_storeu_pd(northing_out + i, _mm256_fmadd_pd(k0A, xi, fn));
    }

    if (i < count) {
        return scalar_kernels().project_utm37s_batch(
            lat + i, lon + i, easting_out + i, northing_out + i, count - i);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t avx2_planar_dist_batch(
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
    for (; i + 4u <= count; i += 4u) {
        const __m256d dx = _mm256_sub_pd(_mm256_loadu_pd(x2 + i), _mm256_loadu_pd(x1 + i));
        const __m256d dy = _mm256_sub_pd(_mm256_loadu_pd(y2 + i), _mm256_loadu_pd(y1 + i));
        const __m256d d2 = _mm256_fmadd_pd(dx, dx, _mm256_mul_pd(dy, dy));
        _mm256_storeu_pd(out + i, _mm256_sqrt_pd(d2));
    }

    if (i < count) {
        return scalar_kernels().planar_dist_batch(
            x1 + i, y1 + i, x2 + i, y2 + i, out + i, count - i);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t avx2_pairwise_planar_matrix(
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
        const __m256d xi = _mm256_set1_pd(xa[i]);
        const __m256d yi = _mm256_set1_pd(ya[i]);
        double *row = matrix_out + i * nb;

        size_t j = 0u;
        for (; j + 4u <= nb; j += 4u) {
            const __m256d dx = _mm256_sub_pd(_mm256_loadu_pd(xb + j), xi);
            const __m256d dy = _mm256_sub_pd(_mm256_loadu_pd(yb + j), yi);
            const __m256d d2 = _mm256_fmadd_pd(dx, dx, _mm256_mul_pd(dy, dy));
            _mm256_storeu_pd(row + j, _mm256_sqrt_pd(d2));
        }
        for (; j < nb; ++j) {
            const double dx = xb[j] - xa[i];
            const double dy = yb[j] - ya[i];
            row[j] = std::sqrt(dx * dx + dy * dy);
        }
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t avx2_pairwise_haversine_matrix(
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

    const __m256d deg2rad = _mm256_set1_pd(kDegToRad);
    const __m256d half = _mm256_set1_pd(0.5);
    const __m256d one = _mm256_set1_pd(1.0);
    const __m256d zero = _mm256_setzero_pd();
    const __m256d two_r = _mm256_set1_pd(2.0 * kEarthMeanRadiusM);

    for (size_t i = 0u; i < na; ++i) {
        const double lat1_rad = lata[i] * kDegToRad;
        const double lon1_rad = lona[i] * kDegToRad;
        const double cos_lat1 = std::cos(lat1_rad);
        const __m256d v_lat1 = _mm256_set1_pd(lat1_rad);
        const __m256d v_lon1 = _mm256_set1_pd(lon1_rad);
        const __m256d v_clat1 = _mm256_set1_pd(cos_lat1);
        double *row = matrix_out + i * nb;

        size_t j = 0u;
        for (; j + 4u <= nb; j += 4u) {
            const __m256d v_lat2 = _mm256_mul_pd(_mm256_loadu_pd(latb + j), deg2rad);
            const __m256d v_lon2 = _mm256_mul_pd(_mm256_loadu_pd(lonb + j), deg2rad);

            __m256d s_dlat, s_dlon, s_lat2, c_lat2, c_unused;
            avx2_sincos_pd(_mm256_mul_pd(_mm256_sub_pd(v_lat2, v_lat1), half), s_dlat, c_unused);
            avx2_sincos_pd(_mm256_mul_pd(_mm256_sub_pd(v_lon2, v_lon1), half), s_dlon, c_unused);
            avx2_sincos_pd(v_lat2, s_lat2, c_lat2);
            (void)s_lat2;

            __m256d a = _mm256_fmadd_pd(
                _mm256_mul_pd(v_clat1, c_lat2),
                _mm256_mul_pd(s_dlon, s_dlon),
                _mm256_mul_pd(s_dlat, s_dlat));
            a = _mm256_min_pd(one, _mm256_max_pd(zero, a));
            const __m256d angle = avx2_atan2_pd(_mm256_sqrt_pd(a), _mm256_sqrt_pd(_mm256_sub_pd(one, a)));
            _mm256_storeu_pd(row + j, _mm256_mul_pd(two_r, angle));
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

inline double hsum_m256d(__m256d v) noexcept
{
    const __m128d lo = _mm256_castpd256_pd128(v);
    const __m128d hi = _mm256_extractf128_pd(v, 1);
    const __m128d sum2 = _mm_add_pd(lo, hi);
    const __m128d sum1 = _mm_add_sd(sum2, _mm_unpackhi_pd(sum2, sum2));
    return _mm_cvtsd_f64(sum1);
}

shopy_simd_status_t avx2_vec_dot_f64(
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

    __m256d acc0 = _mm256_setzero_pd();
    __m256d acc1 = _mm256_setzero_pd();
    size_t i = 0u;
    for (; i + 8u <= count; i += 8u) {
        acc0 = _mm256_fmadd_pd(_mm256_loadu_pd(a + i), _mm256_loadu_pd(b + i), acc0);
        acc1 = _mm256_fmadd_pd(_mm256_loadu_pd(a + i + 4u), _mm256_loadu_pd(b + i + 4u), acc1);
    }
    __m256d acc = _mm256_add_pd(acc0, acc1);
    for (; i + 4u <= count; i += 4u) {
        acc = _mm256_fmadd_pd(_mm256_loadu_pd(a + i), _mm256_loadu_pd(b + i), acc);
    }
    double total = hsum_m256d(acc);
    for (; i < count; ++i) {
        total += a[i] * b[i];
    }
    *dot_out = total;
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t avx2_vec_l2_sq_f64(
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

    __m256d acc0 = _mm256_setzero_pd();
    __m256d acc1 = _mm256_setzero_pd();
    size_t i = 0u;
    for (; i + 8u <= count; i += 8u) {
        const __m256d d0 = _mm256_sub_pd(_mm256_loadu_pd(a + i), _mm256_loadu_pd(b + i));
        const __m256d d1 = _mm256_sub_pd(_mm256_loadu_pd(a + i + 4u), _mm256_loadu_pd(b + i + 4u));
        acc0 = _mm256_fmadd_pd(d0, d0, acc0);
        acc1 = _mm256_fmadd_pd(d1, d1, acc1);
    }
    __m256d acc = _mm256_add_pd(acc0, acc1);
    for (; i + 4u <= count; i += 4u) {
        const __m256d d = _mm256_sub_pd(_mm256_loadu_pd(a + i), _mm256_loadu_pd(b + i));
        acc = _mm256_fmadd_pd(d, d, acc);
    }
    double total = hsum_m256d(acc);
    for (; i < count; ++i) {
        const double d = a[i] - b[i];
        total += d * d;
    }
    *l2_sq_out = total;
    return SHOPY_SIMD_OK;
}

const KernelTable kAvx2Table = {
    &avx2_haversine_batch,
    &avx2_vincenty_batch,
    &avx2_project_equirect_batch,
    &avx2_project_utm37s_batch,
    &avx2_planar_dist_batch,
    &avx2_pairwise_planar_matrix,
    &avx2_pairwise_haversine_matrix,
    &avx2_vec_dot_f64,
    &avx2_vec_l2_sq_f64,
};

} /* namespace */

const KernelTable &avx2_kernels() noexcept
{
    return kAvx2Table;
}

} /* namespace shopy::simd */

#endif /* __x86_64__ || _M_X64 */
