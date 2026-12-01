//! Safe Rust FFI bridge to `/core/simd_math/` (`shopy_simd_math.h`).

#![allow(non_camel_case_types)]

use crate::error::{Result, RoutingError};
use std::ffi::CStr;
use std::os::raw::c_char;

const SHOPY_SIMD_OK: i32 = 0;

#[repr(C)]
#[derive(Copy, Clone, Debug, Eq, PartialEq)]
pub enum SimdIsa {
    Scalar = 0,
    Avx2Fma = 1,
    Arm64Neon = 2,
}

#[repr(C, align(64))]
#[derive(Copy, Clone, Debug)]
pub struct ShopyGeoOrigin {
    pub lat0_deg: f64,
    pub lon0_deg: f64,
    pub lat0_rad: f64,
    pub lon0_rad: f64,
    pub meridional_m_per_rad: f64,
    pub parallel_m_per_rad: f64,
    pub reserved_pad: [f64; 2],
}

impl Default for ShopyGeoOrigin {
    fn default() -> Self {
        Self {
            lat0_deg: 0.0,
            lon0_deg: 0.0,
            lat0_rad: 0.0,
            lon0_rad: 0.0,
            meridional_m_per_rad: 0.0,
            parallel_m_per_rad: 0.0,
            reserved_pad: [0.0; 2],
        }
    }
}

extern "C" {
    fn shopy_simd_detect_isa() -> SimdIsa;
    fn shopy_simd_active_isa() -> SimdIsa;
    fn shopy_simd_select_isa(isa: SimdIsa) -> i32;
    fn shopy_simd_isa_name(isa: SimdIsa) -> *const c_char;
    fn shopy_simd_origin_zimmerman_ward(origin_out: *mut ShopyGeoOrigin) -> i32;

    fn shopy_simd_haversine_batch(
        lat1_deg: *const f64,
        lon1_deg: *const f64,
        lat2_deg: *const f64,
        lon2_deg: *const f64,
        dist_m_out: *mut f64,
        count: usize,
    ) -> i32;

    fn shopy_simd_vincenty_batch(
        lat1_deg: *const f64,
        lon1_deg: *const f64,
        lat2_deg: *const f64,
        lon2_deg: *const f64,
        dist_m_out: *mut f64,
        count: usize,
    ) -> i32;

    fn shopy_simd_project_equirect_batch(
        origin: *const ShopyGeoOrigin,
        lat_deg: *const f64,
        lon_deg: *const f64,
        x_m_out: *mut f64,
        y_m_out: *mut f64,
        count: usize,
    ) -> i32;

    fn shopy_simd_project_utm37s_batch(
        lat_deg: *const f64,
        lon_deg: *const f64,
        easting_m_out: *mut f64,
        northing_m_out: *mut f64,
        count: usize,
    ) -> i32;

    fn shopy_simd_pairwise_planar_matrix(
        x_a_m: *const f64,
        y_a_m: *const f64,
        count_a: usize,
        x_b_m: *const f64,
        y_b_m: *const f64,
        count_b: usize,
        dist_matrix_out: *mut f64,
    ) -> i32;

    fn shopy_simd_pairwise_haversine_matrix(
        lat_a_deg: *const f64,
        lon_a_deg: *const f64,
        count_a: usize,
        lat_b_deg: *const f64,
        lon_b_deg: *const f64,
        count_b: usize,
        dist_matrix_out: *mut f64,
    ) -> i32;
}

fn check_rc(rc: i32) -> Result<()> {
    if rc == SHOPY_SIMD_OK {
        Ok(())
    } else {
        Err(RoutingError::SimdFfi(rc))
    }
}

pub fn detect_isa() -> SimdIsa {
    unsafe { shopy_simd_detect_isa() }
}

pub fn active_isa() -> SimdIsa {
    unsafe { shopy_simd_active_isa() }
}

pub fn select_isa(isa: SimdIsa) -> Result<()> {
    check_rc(unsafe { shopy_simd_select_isa(isa) })
}

pub fn isa_name(isa: SimdIsa) -> &'static str {
    unsafe {
        let p = shopy_simd_isa_name(isa);
        if p.is_null() {
            "UNKNOWN"
        } else {
            CStr::from_ptr(p).to_str().unwrap_or("UNKNOWN")
        }
    }
}

pub fn zimmerman_ward_origin() -> Result<ShopyGeoOrigin> {
    let mut origin = ShopyGeoOrigin::default();
    check_rc(unsafe { shopy_simd_origin_zimmerman_ward(&mut origin as *mut ShopyGeoOrigin) })?;
    Ok(origin)
}

pub fn haversine_batch(lat1: &[f64], lon1: &[f64], lat2: &[f64], lon2: &[f64]) -> Result<Vec<f64>> {
    let n = lat1.len();
    if lon1.len() != n || lat2.len() != n || lon2.len() != n {
        return Err(RoutingError::InvalidInput("mismatched batch slice lengths".to_string()));
    }
    let mut out = vec![0.0; n];
    check_rc(unsafe {
        shopy_simd_haversine_batch(
            lat1.as_ptr(),
            lon1.as_ptr(),
            lat2.as_ptr(),
            lon2.as_ptr(),
            out.as_mut_ptr(),
            n,
        )
    })?;
    Ok(out)
}

pub fn vincenty_batch(lat1: &[f64], lon1: &[f64], lat2: &[f64], lon2: &[f64]) -> Result<Vec<f64>> {
    let n = lat1.len();
    if lon1.len() != n || lat2.len() != n || lon2.len() != n {
        return Err(RoutingError::InvalidInput("mismatched batch slice lengths".to_string()));
    }
    let mut out = vec![0.0; n];
    check_rc(unsafe {
        shopy_simd_vincenty_batch(
            lat1.as_ptr(),
            lon1.as_ptr(),
            lat2.as_ptr(),
            lon2.as_ptr(),
            out.as_mut_ptr(),
            n,
        )
    })?;
    Ok(out)
}

pub fn project_equirect_batch(
    origin: &ShopyGeoOrigin,
    lat: &[f64],
    lon: &[f64],
) -> Result<(Vec<f64>, Vec<f64>)> {
    if lat.len() != lon.len() {
        return Err(RoutingError::InvalidInput("mismatched lat/lon lengths".to_string()));
    }
    let n = lat.len();
    let mut x = vec![0.0; n];
    let mut y = vec![0.0; n];
    check_rc(unsafe {
        shopy_simd_project_equirect_batch(
            origin as *const ShopyGeoOrigin,
            lat.as_ptr(),
            lon.as_ptr(),
            x.as_mut_ptr(),
            y.as_mut_ptr(),
            n,
        )
    })?;
    Ok((x, y))
}

pub fn project_utm37s_batch(lat: &[f64], lon: &[f64]) -> Result<(Vec<f64>, Vec<f64>)> {
    if lat.len() != lon.len() {
        return Err(RoutingError::InvalidInput("mismatched lat/lon lengths".to_string()));
    }
    let n = lat.len();
    let mut easting = vec![0.0; n];
    let mut northing = vec![0.0; n];
    check_rc(unsafe {
        shopy_simd_project_utm37s_batch(
            lat.as_ptr(),
            lon.as_ptr(),
            easting.as_mut_ptr(),
            northing.as_mut_ptr(),
            n,
        )
    })?;
    Ok((easting, northing))
}

pub fn pairwise_planar_matrix(
    xa: &[f64],
    ya: &[f64],
    xb: &[f64],
    yb: &[f64],
) -> Result<Vec<f64>> {
    if xa.len() != ya.len() || xb.len() != yb.len() {
        return Err(RoutingError::InvalidInput("mismatched planar coordinate lengths".to_string()));
    }
    let na = xa.len();
    let nb = xb.len();
    let mut mat = vec![0.0; na * nb];
    check_rc(unsafe {
        shopy_simd_pairwise_planar_matrix(
            xa.as_ptr(),
            ya.as_ptr(),
            na,
            xb.as_ptr(),
            yb.as_ptr(),
            nb,
            mat.as_mut_ptr(),
        )
    })?;
    Ok(mat)
}

pub fn pairwise_haversine_matrix(
    lata: &[f64],
    lona: &[f64],
    latb: &[f64],
    lonb: &[f64],
) -> Result<Vec<f64>> {
    if lata.len() != lona.len() || latb.len() != lonb.len() {
        return Err(RoutingError::InvalidInput("mismatched geographic lengths".to_string()));
    }
    let na = lata.len();
    let nb = latb.len();
    let mut mat = vec![0.0; na * nb];
    check_rc(unsafe {
        shopy_simd_pairwise_haversine_matrix(
            lata.as_ptr(),
            lona.as_ptr(),
            na,
            latb.as_ptr(),
            lonb.as_ptr(),
            nb,
            mat.as_mut_ptr(),
        )
    })?;
    Ok(mat)
}
