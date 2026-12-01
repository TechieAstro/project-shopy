/**
 * @file kernel_scalar.cpp
 * @brief Deterministic IEEE-754 scalar spatial & vector math kernels (fallback & reference).
 */

#include "simd_internal.hpp"

#include <algorithm>
#include <cmath>

namespace shopy::simd {
namespace {

inline double haversine_one(double lat1_deg, double lon1_deg, double lat2_deg, double lon2_deg) noexcept
{
    const double lat1 = lat1_deg * kDegToRad;
    const double lat2 = lat2_deg * kDegToRad;

    const double half_deg2rad = 0.5 * kDegToRad;
    const double dlat = (lat2_deg - lat1_deg) * half_deg2rad;
    const double dlon = (lon2_deg - lon1_deg) * half_deg2rad;
    const double s_dlat = std::sin(dlat);
    const double s_dlon = std::sin(dlon);

    double a = s_dlat * s_dlat + std::cos(lat1) * std::cos(lat2) * s_dlon * s_dlon;
    a = std::clamp(a, 0.0, 1.0);
    const double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
    return kEarthMeanRadiusM * c;
}

shopy_simd_status_t scalar_haversine_batch(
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
    for (size_t i = 0u; i < count; ++i) {
        out[i] = haversine_one(lat1[i], lon1[i], lat2[i], lon2[i]);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t scalar_vincenty_batch(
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

    shopy_simd_status_t overall = SHOPY_SIMD_OK;

    for (size_t i = 0u; i < count; ++i) {
        const double phi1 = lat1[i] * kDegToRad;
        const double phi2 = lat2[i] * kDegToRad;
        const double L = (lon2[i] - lon1[i]) * kDegToRad;

        if (phi1 == phi2 && L == 0.0) {
            out[i] = 0.0;
            continue;
        }

        const double tanU1 = (1.0 - kWgs84F) * std::tan(phi1);
        const double cosU1 = 1.0 / std::sqrt(1.0 + tanU1 * tanU1);
        const double sinU1 = tanU1 * cosU1;

        const double tanU2 = (1.0 - kWgs84F) * std::tan(phi2);
        const double cosU2 = 1.0 / std::sqrt(1.0 + tanU2 * tanU2);
        const double sinU2 = tanU2 * cosU2;

        double lambda = L;
        double cos2_alpha = 0.0;
        double sin_sigma = 0.0;
        double cos_sigma = 0.0;
        double cos2_sigma_m = 0.0;
        double sigma = 0.0;

        bool converged = false;
        bool coincident = false;

        for (int iter = 0; iter < 200; ++iter) {
            const double sin_lam = std::sin(lambda);
            const double cos_lam = std::cos(lambda);

            const double t1 = cosU2 * sin_lam;
            const double t2 = cosU1 * sinU2 - sinU1 * cosU2 * cos_lam;
            sin_sigma = std::sqrt(t1 * t1 + t2 * t2);
            if (sin_sigma == 0.0) {
                coincident = true;
                converged = true;
                break;
            }
            cos_sigma = sinU1 * sinU2 + cosU1 * cosU2 * cos_lam;
            sigma = std::atan2(sin_sigma, cos_sigma);

            const double sin_alpha = (cosU1 * cosU2 * sin_lam) / sin_sigma;
            cos2_alpha = 1.0 - sin_alpha * sin_alpha;
            cos2_sigma_m = (cos2_alpha > 1e-18)
                ? (cos_sigma - (2.0 * sinU1 * sinU2) / cos2_alpha)
                : 0.0;

            const double C = (kWgs84F / 16.0) * cos2_alpha *
                (4.0 + kWgs84F * (4.0 - 3.0 * cos2_alpha));
            const double lambda_prev = lambda;
            lambda = L + (1.0 - C) * kWgs84F * sin_alpha *
                (sigma + C * sin_sigma *
                    (cos2_sigma_m + C * cos_sigma * (-1.0 + 2.0 * cos2_sigma_m * cos2_sigma_m)));

            if (std::abs(lambda - lambda_prev) <= 1e-12) {
                converged = true;
                break;
            }
        }

        if (!converged) {
            out[i] = NAN;
            overall = SHOPY_SIMD_ERR_CONVERGENCE;
            continue;
        }
        if (coincident) {
            out[i] = 0.0;
            continue;
        }

        const double u2 = cos2_alpha * (kWgs84A * kWgs84A - kWgs84B * kWgs84B) / (kWgs84B * kWgs84B);
        const double A = 1.0 + (u2 / 16384.0) * (4096.0 + u2 * (-768.0 + u2 * (320.0 - 175.0 * u2)));
        const double B = (u2 / 1024.0) * (256.0 + u2 * (-128.0 + u2 * (74.0 - 47.0 * u2)));
        const double delta_sigma = B * sin_sigma *
            (cos2_sigma_m + (B / 4.0) *
                (cos_sigma * (-1.0 + 2.0 * cos2_sigma_m * cos2_sigma_m) -
                 (B / 6.0) * cos2_sigma_m * (-3.0 + 4.0 * sin_sigma * sin_sigma) *
                 (-3.0 + 4.0 * cos2_sigma_m * cos2_sigma_m)));
        out[i] = kWgs84B * A * (sigma - delta_sigma);
    }

    return overall;
}

shopy_simd_status_t scalar_project_equirect_batch(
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

    const double lat0_deg = origin->lat0_deg;
    const double lon0_deg = origin->lon0_deg;
    const double mx = origin->parallel_m_per_rad * kDegToRad;
    const double my = origin->meridional_m_per_rad * kDegToRad;

    for (size_t i = 0u; i < count; ++i) {
        x_out[i] = (lon[i] - lon0_deg) * mx;
        y_out[i] = (lat[i] - lat0_deg) * my;
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t scalar_project_utm37s_batch(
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

    for (size_t i = 0u; i < count; ++i) {
        const double phi = lat[i] * kDegToRad;
        const double dlam = lon[i] * kDegToRad - kUtm37Lon0Rad;

        const double sphi = std::sin(phi);
        const double cphi = std::cos(phi);
        const double sigma = std::sinh(e * std::atanh(e * sphi));
        const double tau_p = (sphi * std::sqrt(1.0 + sigma * sigma) - sigma) / cphi;

        const double sdlam = std::sin(dlam);
        const double cdlam = std::cos(dlam);

        const double xi_p = std::atan2(tau_p, cdlam);
        const double eta_p = std::asinh(sdlam / std::hypot(tau_p, cdlam));

        const double xi = xi_p
            + a1 * std::sin(2.0 * xi_p) * std::cosh(2.0 * eta_p)
            + a2 * std::sin(4.0 * xi_p) * std::cosh(4.0 * eta_p)
            + a3 * std::sin(6.0 * xi_p) * std::cosh(6.0 * eta_p)
            + a4 * std::sin(8.0 * xi_p) * std::cosh(8.0 * eta_p);

        const double eta = eta_p
            + a1 * std::cos(2.0 * xi_p) * std::sinh(2.0 * eta_p)
            + a2 * std::cos(4.0 * xi_p) * std::sinh(4.0 * eta_p)
            + a3 * std::cos(6.0 * xi_p) * std::sinh(6.0 * eta_p)
            + a4 * std::cos(8.0 * xi_p) * std::sinh(8.0 * eta_p);

        easting_out[i] = kUtmFalseEastingM + kUtmK0 * A * eta;
        northing_out[i] = kUtmFalseNorthingSouthM + kUtmK0 * A * xi;
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t scalar_planar_dist_batch(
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
    for (size_t i = 0u; i < count; ++i) {
        const double dx = x2[i] - x1[i];
        const double dy = y2[i] - y1[i];
        out[i] = std::sqrt(dx * dx + dy * dy);
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t scalar_pairwise_planar_matrix(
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
        const double xi = xa[i];
        const double yi = ya[i];
        double *row = matrix_out + i * nb;
        for (size_t j = 0u; j < nb; ++j) {
            const double dx = xb[j] - xi;
            const double dy = yb[j] - yi;
            row[j] = std::sqrt(dx * dx + dy * dy);
        }
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t scalar_pairwise_haversine_matrix(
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
    for (size_t i = 0u; i < na; ++i) {
        const double lat1 = lata[i] * kDegToRad;
        const double lon1 = lona[i] * kDegToRad;
        const double cos_lat1 = std::cos(lat1);
        double *row = matrix_out + i * nb;
        for (size_t j = 0u; j < nb; ++j) {
            const double lat2 = latb[j] * kDegToRad;
            const double lon2 = lonb[j] * kDegToRad;
            const double s_dlat = std::sin(0.5 * (lat2 - lat1));
            const double s_dlon = std::sin(0.5 * (lon2 - lon1));
            double a = s_dlat * s_dlat + cos_lat1 * std::cos(lat2) * s_dlon * s_dlon;
            a = std::clamp(a, 0.0, 1.0);
            row[j] = kEarthMeanRadiusM * 2.0 * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
        }
    }
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t scalar_vec_dot_f64(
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
    double acc = 0.0;
    for (size_t i = 0u; i < count; ++i) {
        acc += a[i] * b[i];
    }
    *dot_out = acc;
    return SHOPY_SIMD_OK;
}

shopy_simd_status_t scalar_vec_l2_sq_f64(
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
    double acc = 0.0;
    for (size_t i = 0u; i < count; ++i) {
        const double d = a[i] - b[i];
        acc += d * d;
    }
    *l2_sq_out = acc;
    return SHOPY_SIMD_OK;
}

const KernelTable kScalarTable = {
    &scalar_haversine_batch,
    &scalar_vincenty_batch,
    &scalar_project_equirect_batch,
    &scalar_project_utm37s_batch,
    &scalar_planar_dist_batch,
    &scalar_pairwise_planar_matrix,
    &scalar_pairwise_haversine_matrix,
    &scalar_vec_dot_f64,
    &scalar_vec_l2_sq_f64,
};

} /* namespace */

const KernelTable &scalar_kernels() noexcept
{
    return kScalarTable;
}

} /* namespace shopy::simd */
