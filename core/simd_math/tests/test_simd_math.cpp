/**
 * @file test_simd_math.cpp
 * @brief Comprehensive C++23 unit tests verifying sub-millimeter parity across scalar & SIMD.
 */

#include "shopy_simd_math.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>

extern "C" int shopy_test_c17_abi_smoke(void);

static_assert(alignof(shopy_geo_origin_t) == 64u);
static_assert(sizeof(shopy_geo_origin_t) == 64u);
static_assert(alignof(shopy_geo_soa_view_t) == 64u);
static_assert(sizeof(shopy_geo_soa_view_t) == 64u);

namespace {

int g_tests_run = 0;
int g_tests_failed = 0;

#define ASSERT_TRUE(cond)                                                       \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);\
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define ASSERT_NEAR(expected, actual, tol)                                      \
    do {                                                                        \
        const double _e = (expected);                                           \
        const double _a = (actual);                                             \
        const double _diff = std::abs(_e - _a);                                 \
        if (!std::isfinite(_a) || _diff > (tol)) {                              \
            std::fprintf(stderr,                                                \
                "FAIL %s:%d: expected %.12f, got %.12f (diff=%.3e > %.3e)\n",   \
                __FILE__, __LINE__, _e, _a, _diff, (double)(tol));              \
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define RUN_TEST(fn)                                                            \
    do {                                                                        \
        g_tests_run += 1;                                                       \
        if ((fn)() != 0) {                                                      \
            std::fprintf(stderr, "[FAIL] %s\n", #fn);                           \
            g_tests_failed += 1;                                                \
        } else {                                                                \
            std::printf("[PASS] %s\n", #fn);                                    \
        }                                                                       \
    } while (0)

/* Deterministic LCG PRNG for reproducible Zimmerman Ward / Nairobi coordinate generation */
double next_uniform(uint64_t &state, double lo, double hi) noexcept
{
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    const double u = static_cast<double>(state >> 11u) * (1.0 / 9007199254740992.0);
    return lo + (hi - lo) * u;
}

int test_isa_dispatch_and_alignment()
{
    const shopy_simd_isa_t detected = shopy_simd_detect_isa();
    std::printf("  Detected ISA: %s\n", shopy_simd_isa_name(detected));

#if defined(__x86_64__) || defined(_M_X64)
    ASSERT_TRUE(detected == SHOPY_SIMD_ISA_AVX2_FMA || detected == SHOPY_SIMD_ISA_SCALAR);
    ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_ARM64_NEON) == SHOPY_SIMD_ERR_UNSUPPORTED_ISA);
#elif defined(__aarch64__) || defined(_M_ARM64)
    ASSERT_TRUE(detected == SHOPY_SIMD_ISA_ARM64_NEON);
    ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_AVX2_FMA) == SHOPY_SIMD_ERR_UNSUPPORTED_ISA);
#endif

    ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_active_isa() == SHOPY_SIMD_ISA_SCALAR);
    ASSERT_TRUE(shopy_simd_select_isa(detected) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_active_isa() == detected);

    alignas(64) std::array<double, 8> buf{};
    ASSERT_TRUE(shopy_simd_is_aligned64(buf.data()));
    ASSERT_TRUE(!shopy_simd_is_aligned64(reinterpret_cast<const uint8_t *>(buf.data()) + 1));
    ASSERT_TRUE(!shopy_simd_is_aligned64(nullptr));

    ASSERT_TRUE(shopy_test_c17_abi_smoke() == 0);
    return 0;
}

int test_haversine_parity_and_edge_cases()
{
    const shopy_simd_isa_t best = shopy_simd_detect_isa();
    constexpr size_t kMaxN = 137u; /* exercises full 4-wide + unaligned tail counts */
    alignas(64) std::array<double, kMaxN> lat1{};
    alignas(64) std::array<double, kMaxN> lon1{};
    alignas(64) std::array<double, kMaxN> lat2{};
    alignas(64) std::array<double, kMaxN> lon2{};
    alignas(64) std::array<double, kMaxN> out_scalar{};
    alignas(64) std::array<double, kMaxN> out_simd{};

    uint64_t rng = 0x54484f5059ULL;
    for (size_t i = 0u; i < kMaxN; ++i) {
        if (i == 0u) {
            /* Coincident Zimmerman Ward anchor */
            lat1[i] = lat2[i] = SHOPY_ZIMMERMAN_LAT0_DEG;
            lon1[i] = lon2[i] = SHOPY_ZIMMERMAN_LON0_DEG;
        } else if (i == 1u) {
            /* Nairobi to Mombasa (~440 km) */
            lat1[i] = -1.286389; lon1[i] = 36.817223;
            lat2[i] = -4.043477; lon2[i] = 39.668206;
        } else {
            /* Zimmerman Ward / Greater Nairobi bbox */
            lat1[i] = next_uniform(rng, -1.35, -1.15);
            lon1[i] = next_uniform(rng, 36.75, 37.00);
            lat2[i] = next_uniform(rng, -1.35, -1.15);
            lon2[i] = next_uniform(rng, 36.75, 37.00);
        }
    }

    static constexpr std::array<size_t, 9> kCounts = { 0u, 1u, 2u, 3u, 4u, 5u, 7u, 17u, kMaxN };
    for (size_t n : kCounts) {
        ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR) == SHOPY_SIMD_OK);
        ASSERT_TRUE(
            shopy_simd_haversine_batch(
                lat1.data(), lon1.data(), lat2.data(), lon2.data(), out_scalar.data(), n) ==
            SHOPY_SIMD_OK);

        ASSERT_TRUE(shopy_simd_select_isa(best) == SHOPY_SIMD_OK);
        ASSERT_TRUE(
            shopy_simd_haversine_batch(
                lat1.data(), lon1.data(), lat2.data(), lon2.data(), out_simd.data(), n) ==
            SHOPY_SIMD_OK);

        for (size_t i = 0u; i < n; ++i) {
            ASSERT_NEAR(out_scalar[i], out_simd[i], 1e-6); /* < 1 micrometer parity */
        }
    }

    ASSERT_NEAR(0.0, out_simd[0], 1e-12);
    ASSERT_TRUE(out_simd[1] > 435000.0 && out_simd[1] < 450000.0);

    /* Zero count with NULL succeeds; non-zero with NULL fails */
    ASSERT_TRUE(shopy_simd_haversine_batch(nullptr, nullptr, nullptr, nullptr, nullptr, 0u) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_haversine_batch(nullptr, lon1.data(), lat2.data(), lon2.data(), out_simd.data(), 1u) == SHOPY_SIMD_ERR_INVALID_ARG);
    return 0;
}

int test_vincenty_parity_and_antipodal()
{
    const shopy_simd_isa_t best = shopy_simd_detect_isa();
    constexpr size_t kN = 19u;
    alignas(64) std::array<double, kN> lat1{};
    alignas(64) std::array<double, kN> lon1{};
    alignas(64) std::array<double, kN> lat2{};
    alignas(64) std::array<double, kN> lon2{};
    alignas(64) std::array<double, kN> out_scalar{};
    alignas(64) std::array<double, kN> out_simd{};

    uint64_t rng = 0xBEEFCAFEULL;
    lat1[0] = lat2[0] = -1.2135;
    lon1[0] = lon2[0] = 36.8935;
    for (size_t i = 1u; i < kN; ++i) {
        lat1[i] = next_uniform(rng, -1.225, -1.200);
        lon1[i] = next_uniform(rng, 36.880, 36.910);
        lat2[i] = next_uniform(rng, -1.225, -1.200);
        lon2[i] = next_uniform(rng, 36.880, 36.910);
    }

    ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_vincenty_batch(lat1.data(), lon1.data(), lat2.data(), lon2.data(), out_scalar.data(), kN) == SHOPY_SIMD_OK);

    ASSERT_TRUE(shopy_simd_select_isa(best) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_vincenty_batch(lat1.data(), lon1.data(), lat2.data(), lon2.data(), out_simd.data(), kN) == SHOPY_SIMD_OK);

    for (size_t i = 0u; i < kN; ++i) {
        ASSERT_NEAR(out_scalar[i], out_simd[i], 1e-6); /* < 1 micrometer parity */
    }
    ASSERT_NEAR(0.0, out_simd[0], 1e-12);

    /* Nearly antipodal point pair should cleanly signal SHOPY_SIMD_ERR_CONVERGENCE */
    alignas(64) std::array<double, 4> a_lat1 = { 0.0, 0.0, -1.2135, 0.0 };
    alignas(64) std::array<double, 4> a_lon1 = { 0.0, 0.0, 36.8935, 0.0 };
    alignas(64) std::array<double, 4> a_lat2 = { 0.0, 0.1, -1.2100, 0.0 };
    alignas(64) std::array<double, 4> a_lon2 = { 179.9999, 179.999, 36.8900, 0.0 };
    alignas(64) std::array<double, 4> a_out{};
    ASSERT_TRUE(
        shopy_simd_vincenty_batch(a_lat1.data(), a_lon1.data(), a_lat2.data(), a_lon2.data(), a_out.data(), 4u) ==
        SHOPY_SIMD_ERR_CONVERGENCE);

    return 0;
}

int test_zimmerman_planar_and_utm37s_parity()
{
    const shopy_simd_isa_t best = shopy_simd_detect_isa();
    shopy_geo_origin_t origin{};
    ASSERT_TRUE(shopy_simd_origin_zimmerman_ward(&origin) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_origin_init(91.0, 0.0, &origin) == SHOPY_SIMD_ERR_INVALID_ARG);
    ASSERT_TRUE(shopy_simd_origin_init(0.0, -181.0, &origin) == SHOPY_SIMD_ERR_INVALID_ARG);
    ASSERT_TRUE(shopy_simd_origin_zimmerman_ward(&origin) == SHOPY_SIMD_OK);

    constexpr size_t kN = 17u;
    alignas(64) std::array<double, kN> lat{};
    alignas(64) std::array<double, kN> lon{};
    alignas(64) std::array<double, kN> x_sc{}, y_sc{}, x_sm{}, y_sm{};
    alignas(64) std::array<double, kN> e_sc{}, n_sc{}, e_sm{}, n_sm{};

    /* Point 0: Zimmerman Ward origin; Point 1: Equator/Central Meridian (0, 39) */
    lat[0] = SHOPY_ZIMMERMAN_LAT0_DEG; lon[0] = SHOPY_ZIMMERMAN_LON0_DEG;
    lat[1] = 0.0; lon[1] = 39.0;
    uint64_t rng = 0x123456789ULL;
    for (size_t i = 2u; i < kN; ++i) {
        /* Points inside 1.9 sq km Zimmerman Ward (+/- 0.006 deg ~ +/- 670 m) */
        lat[i] = SHOPY_ZIMMERMAN_LAT0_DEG + next_uniform(rng, -0.006, 0.006);
        lon[i] = SHOPY_ZIMMERMAN_LON0_DEG + next_uniform(rng, -0.006, 0.006);
    }

    ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_project_equirect_batch(&origin, lat.data(), lon.data(), x_sc.data(), y_sc.data(), kN) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_project_utm37s_batch(lat.data(), lon.data(), e_sc.data(), n_sc.data(), kN) == SHOPY_SIMD_OK);

    ASSERT_TRUE(shopy_simd_select_isa(best) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_project_equirect_batch(&origin, lat.data(), lon.data(), x_sm.data(), y_sm.data(), kN) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_project_utm37s_batch(lat.data(), lon.data(), e_sm.data(), n_sm.data(), kN) == SHOPY_SIMD_OK);

    for (size_t i = 0u; i < kN; ++i) {
        ASSERT_NEAR(x_sc[i], x_sm[i], 1e-9);
        ASSERT_NEAR(y_sc[i], y_sm[i], 1e-9);
        ASSERT_NEAR(e_sc[i], e_sm[i], 1e-6);
        ASSERT_NEAR(n_sc[i], n_sm[i], 1e-6);
    }

    /* Exact reference checks */
    ASSERT_NEAR(0.0, x_sm[0], 1e-12);
    ASSERT_NEAR(0.0, y_sm[0], 1e-12);
    ASSERT_NEAR(500000.0, e_sm[1], 1e-9);
    ASSERT_NEAR(10000000.0, n_sm[1], 1e-9);
    ASSERT_NEAR(265598.388965, e_sm[0], 1e-4);
    ASSERT_NEAR(9865780.301883, n_sm[0], 1e-4);

    /* Equirectangular planar distance vs Vincenty geodesic across Zimmerman Ward (< 1 mm error!) */
    alignas(64) std::array<double, kN> d_planar{};
    alignas(64) std::array<double, kN> d_vincenty{};
    alignas(64) std::array<double, kN> origin_lat{};
    alignas(64) std::array<double, kN> origin_lon{};
    alignas(64) std::array<double, kN> zero_xy{};
    origin_lat.fill(SHOPY_ZIMMERMAN_LAT0_DEG);
    origin_lon.fill(SHOPY_ZIMMERMAN_LON0_DEG);

    ASSERT_TRUE(shopy_simd_planar_dist_batch(zero_xy.data(), zero_xy.data(), x_sm.data(), y_sm.data(), d_planar.data(), kN) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_vincenty_batch(origin_lat.data(), origin_lon.data(), lat.data(), lon.data(), d_vincenty.data(), kN) == SHOPY_SIMD_OK);

    for (size_t i = 2u; i < kN; ++i) {
        ASSERT_NEAR(d_vincenty[i], d_planar[i], 1e-3); /* < 1 mm across entire ward! */
    }
    return 0;
}

int test_pairwise_matrices_and_vectors()
{
    const shopy_simd_isa_t best = shopy_simd_detect_isa();
    constexpr size_t kNa = 13u;
    constexpr size_t kNb = 19u;

    alignas(64) std::array<double, kNa> lat_a{}, lon_a{}, xa{}, ya{};
    alignas(64) std::array<double, kNb> lat_b{}, lon_b{}, xb{}, yb{};
    alignas(64) std::array<double, kNa * kNb> mat_p_sc{}, mat_p_sm{};
    alignas(64) std::array<double, kNa * kNb> mat_h_sc{}, mat_h_sm{};

    uint64_t rng = 0xDEADBEEF1234ULL;
    for (size_t i = 0u; i < kNa; ++i) {
        lat_a[i] = next_uniform(rng, -1.23, -1.20);
        lon_a[i] = next_uniform(rng, 36.88, 36.91);
        xa[i] = next_uniform(rng, -1000.0, 1000.0);
        ya[i] = next_uniform(rng, -1000.0, 1000.0);
    }
    for (size_t j = 0u; j < kNb; ++j) {
        lat_b[j] = next_uniform(rng, -1.23, -1.20);
        lon_b[j] = next_uniform(rng, 36.88, 36.91);
        xb[j] = next_uniform(rng, -1000.0, 1000.0);
        yb[j] = next_uniform(rng, -1000.0, 1000.0);
    }

    ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_pairwise_planar_matrix(xa.data(), ya.data(), kNa, xb.data(), yb.data(), kNb, mat_p_sc.data()) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_pairwise_haversine_matrix(lat_a.data(), lon_a.data(), kNa, lat_b.data(), lon_b.data(), kNb, mat_h_sc.data()) == SHOPY_SIMD_OK);

    ASSERT_TRUE(shopy_simd_select_isa(best) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_pairwise_planar_matrix(xa.data(), ya.data(), kNa, xb.data(), yb.data(), kNb, mat_p_sm.data()) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_pairwise_haversine_matrix(lat_a.data(), lon_a.data(), kNa, lat_b.data(), lon_b.data(), kNb, mat_h_sm.data()) == SHOPY_SIMD_OK);

    for (size_t idx = 0u; idx < kNa * kNb; ++idx) {
        ASSERT_NEAR(mat_p_sc[idx], mat_p_sm[idx], 1e-9);
        ASSERT_NEAR(mat_h_sc[idx], mat_h_sm[idx], 1e-6);
    }

    /* Vector dot product & L2 squared across unaligned tail lengths (131) */
    constexpr size_t kV = 131u;
    alignas(64) std::array<double, kV> va{}, vb{};
    for (size_t i = 0u; i < kV; ++i) {
        va[i] = next_uniform(rng, -10.0, 10.0);
        vb[i] = next_uniform(rng, -10.0, 10.0);
    }
    double dot_sc = 0.0, dot_sm = 0.0, l2_sc = 0.0, l2_sm = 0.0;
    ASSERT_TRUE(shopy_simd_select_isa(SHOPY_SIMD_ISA_SCALAR) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_vec_dot_f64(va.data(), vb.data(), kV, &dot_sc) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_vec_l2_sq_f64(va.data(), vb.data(), kV, &l2_sc) == SHOPY_SIMD_OK);

    ASSERT_TRUE(shopy_simd_select_isa(best) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_vec_dot_f64(va.data(), vb.data(), kV, &dot_sm) == SHOPY_SIMD_OK);
    ASSERT_TRUE(shopy_simd_vec_l2_sq_f64(va.data(), vb.data(), kV, &l2_sm) == SHOPY_SIMD_OK);

    ASSERT_NEAR(dot_sc, dot_sm, 1e-9);
    ASSERT_NEAR(l2_sc, l2_sm, 1e-9);
    return 0;
}

} /* namespace */

int main()
{
    RUN_TEST(test_isa_dispatch_and_alignment);
    RUN_TEST(test_haversine_parity_and_edge_cases);
    RUN_TEST(test_vincenty_parity_and_antipodal);
    RUN_TEST(test_zimmerman_planar_and_utm37s_parity);
    RUN_TEST(test_pairwise_matrices_and_vectors);

    std::printf("Summary: %d/%d tests passed.\n", g_tests_run - g_tests_failed, g_tests_run);
    return (g_tests_failed == 0) ? 0 : 1;
}
