/**
 * @file test_c17_abi.c
 * @brief Verify shopy_simd_math.h compiles cleanly and executes from strict C17.
 */

#include "shopy_simd_math.h"

int shopy_test_c17_abi_smoke(void);

int shopy_test_c17_abi_smoke(void)
{
    shopy_geo_origin_t origin = { 0 };
    SHOPY_ALIGN64 double lat[4] = { -1.2135, -1.2100, -1.2170, -1.2150 };
    SHOPY_ALIGN64 double lon[4] = { 36.8935, 36.8900, 36.8970, 36.8950 };
    SHOPY_ALIGN64 double x[4];
    SHOPY_ALIGN64 double y[4];

    if (!shopy_simd_is_aligned64(&origin) || !shopy_simd_is_aligned64(lat)) {
        return 1;
    }
    if (shopy_simd_origin_zimmerman_ward(&origin) != SHOPY_SIMD_OK) {
        return 1;
    }
    if (shopy_simd_project_equirect_batch(&origin, lat, lon, x, y, 4u) != SHOPY_SIMD_OK) {
        return 1;
    }
    if (x[0] != 0.0 || y[0] != 0.0) {
        return 1;
    }
    return 0;
}
