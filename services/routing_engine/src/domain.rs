//! Core routing domain types, KES integer-cent micro-order gate, and EV battery models.

use crate::error::{Result, RoutingError};
use serde::{Deserialize, Serialize};
use uuid::Uuid;

/// Hard Anti-Subsidy Micro-Order Gate: KES 250.00 = 25,000 integer cents.
pub const MICRO_ORDER_GATE_CENTS: i64 = 25_000;

/// Minimum drops required in a Mtaa Wave compound loop for sub-KES 250 orders.
pub const MTAA_WAVE_MIN_DROPS: usize = 3;

/// Maximum Mtaa Wave estate geofence diameter (meters): 1 to 2 km.
pub const MTAA_WAVE_MAX_GEOFENCE_M: f64 = 2_000.0;

/// Maximum Mtaa Wave SLA window duration (seconds): 30 minutes = 1,800 s.
pub const MTAA_WAVE_WINDOW_SECS: f64 = 1_800.0;

/// Hard EV payload mass limit (grams): 230 kg = 230,000 g.
pub const MAX_EV_PAYLOAD_GRAMS: u32 = 230_000;

/// Hard EV cargo volume limit (milliliters): 70 L = 70,000 mL.
pub const MAX_EV_VOLUME_ML: u32 = 70_000;

/// Hard minimum return-to-swap battery State-of-Charge reserve: 18%.
pub const MIN_RETURN_SOC: f64 = 0.18;

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
#[repr(transparent)]
pub struct KesCents(pub i64);

impl KesCents {
    #[inline]
    pub const fn requires_mtaa_wave(self) -> bool {
        self.0 < MICRO_ORDER_GATE_CENTS
    }
}

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub enum EvOemType {
    /// Urban battery-swap kiosk architecture (nominal range ~75 km per pack).
    SpiroSwap,
    /// Dual-battery off-swap zone architecture (nominal range ~140 km combined).
    RoamDual,
}

impl EvOemType {
    /// Nominal unloaded urban range in meters before load/grade derating.
    pub const fn nominal_range_m(self) -> f64 {
        match self {
            Self::SpiroSwap => 75_000.0,
            Self::RoamDual => 140_000.0,
        }
    }

    /// Dwell time (seconds) to perform a battery swap at kiosk or dual-pack switch.
    pub const fn swap_dwell_secs(self) -> f64 {
        match self {
            Self::SpiroSwap => 180.0,
            Self::RoamDual => 120.0,
        }
    }
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct EvRiderSpec {
    pub id: Uuid,
    pub oem_type: EvOemType,
    pub start_node: usize,
    pub initial_soc: f64,
    pub max_mass_grams: u32,
    pub max_volume_ml: u32,
    pub min_return_soc: f64,
}

impl EvRiderSpec {
    pub fn validate(&self) -> Result<()> {
        if !(0.0..=1.0).contains(&self.initial_soc) || !self.initial_soc.is_finite() {
            return Err(RoutingError::InvalidInput("rider initial_soc must be in [0, 1]".to_string()));
        }
        if self.max_mass_grams == 0 || self.max_mass_grams > MAX_EV_PAYLOAD_GRAMS {
            return Err(RoutingError::InvalidInput(format!(
                "max_mass_grams {} exceeds 230 kg cap",
                self.max_mass_grams
            )));
        }
        if self.max_volume_ml == 0 || self.max_volume_ml > MAX_EV_VOLUME_ML {
            return Err(RoutingError::InvalidInput(format!(
                "max_volume_ml {} exceeds 70 L cap",
                self.max_volume_ml
            )));
        }
        if self.min_return_soc < MIN_RETURN_SOC || self.min_return_soc >= 1.0 {
            return Err(RoutingError::InvalidInput(format!(
                "min_return_soc {} must be >= 0.18 and < 1.0",
                self.min_return_soc
            )));
        }
        Ok(())
    }
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct DeliveryOrder {
    pub id: Uuid,
    pub basket_cents: KesCents,
    pub pickup_node: usize,
    pub dropoff_node: usize,
    pub dropoff_lat: f64,
    pub dropoff_lon: f64,
    pub mass_grams: u32,
    pub volume_ml: u32,
    pub window_start_sec: f64,
    pub window_end_sec: f64,
    pub service_dwell_sec: f64,
}

impl DeliveryOrder {
    pub fn validate(&self) -> Result<()> {
        if self.basket_cents.0 <= 0 {
            return Err(RoutingError::InvalidInput("basket_cents must be > 0".to_string()));
        }
        if self.mass_grams == 0 || self.mass_grams > MAX_EV_PAYLOAD_GRAMS {
            return Err(RoutingError::InvalidInput("order mass exceeds 230 kg EV limit".to_string()));
        }
        if self.volume_ml == 0 || self.volume_ml > MAX_EV_VOLUME_ML {
            return Err(RoutingError::InvalidInput("order volume exceeds 70 L EV limit".to_string()));
        }
        if self.window_end_sec < self.window_start_sec {
            return Err(RoutingError::InvalidInput("invalid SLA time window".to_string()));
        }
        Ok(())
    }
}
