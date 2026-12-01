//! CVRPTW-SoC Optimizer:
//! - Hard Anti-Subsidy Micro-Order Gate (< KES 250.00 => Mtaa Wave >= 3 drops within 1-2 km)
//! - Payload bounds (<= 230 kg, <= 70 L), 30-min SLA windows, >= 18% SoC return reserve
//! - Parallel Tempering + Tabu Search over Contraction Hierarchies shortest-path matrices

use crate::ch_graph::ContractionHierarchy;
use crate::domain::{
    DeliveryOrder, EvRiderSpec, MTAA_WAVE_MAX_GEOFENCE_M, MTAA_WAVE_MIN_DROPS,
};
use crate::error::{Result, RoutingError};
use crate::ffi_simd;
use rand::rngs::StdRng;
use rand::{Rng, SeedableRng};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::time::Instant;
use uuid::Uuid;

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub enum RouteStop {
    Pickup(usize),       // index into input orders slice
    Dropoff(usize),      // index into input orders slice
    BatterySwap(usize),  // road graph node id in swap_station_nodes
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct RouteEvaluation {
    pub total_dist_m: f64,
    pub dead_dist_m: f64,
    pub total_time_s: f64,
    pub tardiness_s: f64,
    pub min_margin_soc: f64,
    pub final_soc: f64,
    pub peak_mass_grams: u32,
    pub peak_volume_ml: u32,
    pub objective_cost: f64,
    pub drop_count: usize,
    pub has_micro_order: bool,
    pub geofence_diameter_m: f64,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct PlannedRiderRoute {
    pub rider_id: Uuid,
    pub rider_index: usize,
    pub stops: Vec<RouteStop>,
    pub order_ids: Vec<Uuid>,
    pub metrics: RouteEvaluation,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct RoutingSolution {
    pub routes: Vec<PlannedRiderRoute>,
    /// Sub-KES 250 orders held cleanly for the next Mtaa Wave batch (NEVER dispatched solo).
    pub held_micro_orders: Vec<Uuid>,
    /// Orders that exceeded fleet capacity/battery/time feasibility.
    pub unassigned_orders: Vec<Uuid>,
    pub total_objective_cost: f64,
    pub total_dist_m: f64,
    pub total_dead_km: f64,
    pub total_tardiness_s: f64,
    pub solve_time_us: u128,
}

#[derive(Clone, Debug)]
pub struct SolverConfig {
    pub lambda_dead_km: f64,
    pub lambda_dist_km: f64,
    pub lambda_tardy_min: f64,
    pub pt_iterations: usize,
    pub tabu_tenure: usize,
    pub rng_seed: u64,
}

impl Default for SolverConfig {
    fn default() -> Self {
        Self {
            lambda_dead_km: 2.5,
            lambda_dist_km: 1.0,
            lambda_tardy_min: 10.0,
            pt_iterations: 200,
            tabu_tenure: 12,
            rng_seed: 0x54484f5059u64,
        }
    }
}

/// Precomputed CH shortest-path cache + swap return-reserve lookup for fast O(stops) route evaluation.
struct SolverContext<'a> {
    orders: &'a [DeliveryOrder],
    riders: &'a [EvRiderSpec],
    swap_nodes: &'a [usize],
    cfg: &'a SolverConfig,
    /// Map road graph node -> index in active_nodes
    node_to_idx: HashMap<usize, usize>,
    dist_mat: Vec<f64>,
    time_mat: Vec<f64>,
    grade_mat: Vec<f64>,
    dim: usize,
    /// Minimum unloaded distance+grade factor from active_idx to any swap station (or hub)
    min_return_dist_idx: Vec<f64>,
    min_return_grade_idx: Vec<f64>,
    /// Pairwise dropoff Haversine distance matrix between orders (orders.len() x orders.len())
    order_dropoff_spread: Vec<f64>,
}

impl<'a> SolverContext<'a> {
    fn new(
        ch: &'a ContractionHierarchy,
        orders: &'a [DeliveryOrder],
        riders: &'a [EvRiderSpec],
        swap_nodes: &'a [usize],
        cfg: &'a SolverConfig,
    ) -> Result<Self> {
        let mut active_nodes: Vec<usize> = Vec::new();
        let mut node_to_idx = HashMap::new();
        let mut push_node = |n: usize| {
            if let std::collections::hash_map::Entry::Vacant(e) = node_to_idx.entry(n) {
                let idx = active_nodes.len();
                e.insert(idx);
                active_nodes.push(n);
            }
        };

        for r in riders {
            push_node(r.start_node);
        }
        for o in orders {
            push_node(o.pickup_node);
            push_node(o.dropoff_node);
        }
        for &s in swap_nodes {
            push_node(s);
        }

        let sp = ch.shortest_path_matrix(&active_nodes)?;
        let dim = sp.dim();

        let mut min_ret_d = vec![f64::INFINITY; dim];
        let mut min_ret_g = vec![0.0; dim];

        // Return reserve targets: swap_nodes if non-empty, else rider start nodes
        let mut targets: Vec<usize> = swap_nodes.iter().map(|n| node_to_idx[n]).collect();
        if targets.is_empty() {
            for r in riders {
                targets.push(node_to_idx[&r.start_node]);
            }
        }
        for u in 0..dim {
            for &t in &targets {
                let d = sp.dist_m[u * dim + t];
                if d < min_ret_d[u] {
                    min_ret_d[u] = d;
                    min_ret_g[u] = sp.grade_m[u * dim + t];
                }
            }
        }

        let n_ord = orders.len();
        let order_dropoff_spread = if n_ord > 0 {
            let lats: Vec<f64> = orders.iter().map(|o| o.dropoff_lat).collect();
            let lons: Vec<f64> = orders.iter().map(|o| o.dropoff_lon).collect();
            ffi_simd::pairwise_haversine_matrix(&lats, &lons, &lats, &lons)?
        } else {
            Vec::new()
        };

        Ok(Self {
            orders,
            riders,
            swap_nodes,
            cfg,
            node_to_idx,
            dist_mat: sp.dist_m,
            time_mat: sp.time_s,
            grade_mat: sp.grade_m,
            dim,
            min_return_dist_idx: min_ret_d,
            min_return_grade_idx: min_ret_g,
            order_dropoff_spread,
        })
    }

    #[inline]
    fn leg(&self, node_a: usize, node_b: usize) -> (f64, f64, f64) {
        let ia = self.node_to_idx[&node_a];
        let ib = self.node_to_idx[&node_b];
        let idx = ia * self.dim + ib;
        (self.dist_mat[idx], self.time_mat[idx], self.grade_mat[idx])
    }

    #[inline]
    fn energy_delta(rider: &EvRiderSpec, dist_m: f64, grade_m: f64, mass_grams: u32) -> f64 {
        if dist_m <= 0.0 {
            return 0.0;
        }
        let load_frac = (mass_grams as f64) / 230_000.0;
        let grade_frac = grade_m / dist_m;
        (dist_m / rider.oem_type.nominal_range_m()) * (1.0 + 0.25 * load_frac + 0.50 * grade_frac)
    }

    /// Evaluate complete feasibility and objective cost of a candidate route for `rider_idx`.
    fn evaluate_route(&self, rider_idx: usize, stops: &[RouteStop]) -> Option<RouteEvaluation> {
        let rider = &self.riders[rider_idx];
        if stops.is_empty() {
            return Some(RouteEvaluation {
                total_dist_m: 0.0,
                dead_dist_m: 0.0,
                total_time_s: 0.0,
                tardiness_s: 0.0,
                min_margin_soc: rider.initial_soc - rider.min_return_soc,
                final_soc: rider.initial_soc,
                peak_mass_grams: 0,
                peak_volume_ml: 0,
                objective_cost: 0.0,
                drop_count: 0,
                has_micro_order: false,
                geofence_diameter_m: 0.0,
            });
        }

        let mut picked = HashMap::<usize, bool>::new();
        let mut drop_orders = Vec::<usize>::new();

        let mut cur_node = rider.start_node;
        let mut cur_time = 0.0_f64;
        let mut cur_mass: u32 = 0;
        let mut cur_vol: u32 = 0;
        let mut cur_soc = rider.initial_soc;

        let mut total_dist = 0.0_f64;
        let mut dead_dist = 0.0_f64;
        let mut tardiness = 0.0_f64;
        let mut peak_mass: u32 = 0;
        let mut peak_vol: u32 = 0;
        let mut min_margin_soc = f64::INFINITY;
        let mut has_micro_order = false;

        for &stop in stops {
            let next_node = match stop {
                RouteStop::Pickup(oi) => self.orders[oi].pickup_node,
                RouteStop::Dropoff(oi) => self.orders[oi].dropoff_node,
                RouteStop::BatterySwap(sn) => sn,
            };

            let (d, t, g) = self.leg(cur_node, next_node);
            if !d.is_finite() || !t.is_finite() {
                return None;
            }

            if cur_mass == 0 {
                dead_dist += d;
            }
            total_dist += d;
            cur_time += t;
            cur_soc -= Self::energy_delta(rider, d, g, cur_mass);

            let next_idx = self.node_to_idx[&next_node];
            let ret_e = Self::energy_delta(
                rider,
                self.min_return_dist_idx[next_idx],
                self.min_return_grade_idx[next_idx],
                0,
            );
            if !ret_e.is_finite() {
                return None;
            }

            match stop {
                RouteStop::BatterySwap(_) => {
                    // Must arrive at swap station with positive SoC (or >= 0.05 safety)
                    if cur_soc < 0.05 {
                        return None;
                    }
                    cur_soc = 1.0;
                    cur_time += rider.oem_type.swap_dwell_secs();
                    let margin = cur_soc - (rider.min_return_soc + ret_e);
                    if margin < 0.0 {
                        return None;
                    }
                    min_margin_soc = min_margin_soc.min(margin);
                }
                RouteStop::Pickup(oi) => {
                    if picked.contains_key(&oi) {
                        return None;
                    }
                    let margin = cur_soc - (rider.min_return_soc + ret_e);
                    if margin < 0.0 {
                        return None;
                    }
                    min_margin_soc = min_margin_soc.min(margin);

                    let o = &self.orders[oi];
                    cur_mass = cur_mass.checked_add(o.mass_grams)?;
                    cur_vol = cur_vol.checked_add(o.volume_ml)?;
                    if cur_mass > rider.max_mass_grams || cur_vol > rider.max_volume_ml {
                        return None;
                    }
                    peak_mass = peak_mass.max(cur_mass);
                    peak_vol = peak_vol.max(cur_vol);
                    picked.insert(oi, false);
                    cur_time = cur_time.max(o.window_start_sec) + o.service_dwell_sec * 0.5;
                    if o.basket_cents.requires_mtaa_wave() {
                        has_micro_order = true;
                    }
                }
                RouteStop::Dropoff(oi) => {
                    match picked.get_mut(&oi) {
                        Some(done) if !*done => *done = true,
                        _ => return None, // Precedence violation or duplicate dropoff
                    }
                    let margin = cur_soc - (rider.min_return_soc + ret_e);
                    if margin < 0.0 {
                        return None;
                    }
                    min_margin_soc = min_margin_soc.min(margin);

                    let o = &self.orders[oi];
                    cur_mass = cur_mass.saturating_sub(o.mass_grams);
                    cur_vol = cur_vol.saturating_sub(o.volume_ml);

                    let arrival = cur_time.max(o.window_start_sec);
                    if arrival > o.window_end_sec {
                        tardiness += arrival - o.window_end_sec;
                    }
                    cur_time = arrival + o.service_dwell_sec;
                    drop_orders.push(oi);
                }
            }
            cur_node = next_node;
        }

        // All picked orders must be dropped off
        if picked.values().any(|&done| !done) {
            return None;
        }

        // Compute dropoff geofence diameter via precomputed Haversine matrix
        let n_ord = self.orders.len();
        let mut spread_m = 0.0_f64;
        for i in 0..drop_orders.len() {
            for j in (i + 1)..drop_orders.len() {
                let d = self.order_dropoff_spread[drop_orders[i] * n_ord + drop_orders[j]];
                if d > spread_m {
                    spread_m = d;
                }
            }
        }

        // Hard Anti-Subsidy Micro-Order Gate invariant
        if has_micro_order && (drop_orders.len() < MTAA_WAVE_MIN_DROPS || spread_m > MTAA_WAVE_MAX_GEOFENCE_M) {
            return None;
        }

        let obj = self.cfg.lambda_dead_km * (dead_dist / 1000.0)
            + self.cfg.lambda_dist_km * (total_dist / 1000.0)
            + self.cfg.lambda_tardy_min * (tardiness / 60.0);

        Some(RouteEvaluation {
            total_dist_m: total_dist,
            dead_dist_m: dead_dist,
            total_time_s: cur_time,
            tardiness_s: tardiness,
            min_margin_soc,
            final_soc: cur_soc,
            peak_mass_grams: peak_mass,
            peak_volume_ml: peak_vol,
            objective_cost: obj,
            drop_count: drop_orders.len(),
            has_micro_order,
            geofence_diameter_m: spread_m,
        })
    }

    /// Evaluate a route directly, or try inserting the nearest Spiro/swap station if SoC reserve failed.
    fn evaluate_with_optional_swap(
        &self,
        rider_idx: usize,
        stops: &[RouteStop],
    ) -> Option<(Vec<RouteStop>, RouteEvaluation)> {
        if let Some(ev) = self.evaluate_route(rider_idx, stops) {
            return Some((stops.to_vec(), ev));
        }
        if self.swap_nodes.is_empty() || stops.is_empty() {
            return None;
        }
        // Try inserting one swap stop at any position (preferring earliest feasible)
        let mut best: Option<(Vec<RouteStop>, RouteEvaluation)> = None;
        for &swap_node in self.swap_nodes {
            for pos in 0..=stops.len() {
                let mut cand = Vec::with_capacity(stops.len() + 1);
                cand.extend_from_slice(&stops[..pos]);
                cand.push(RouteStop::BatterySwap(swap_node));
                cand.extend_from_slice(&stops[pos..]);
                if let Some(ev) = self.evaluate_route(rider_idx, &cand) {
                    let take = match &best {
                        None => true,
                        Some((_, b_ev)) => ev.objective_cost < b_ev.objective_cost,
                    };
                    if take {
                        best = Some((cand, ev));
                    }
                }
            }
        }
        best
    }
}

#[derive(Clone)]
struct SolverState {
    routes: Vec<Vec<RouteStop>>,
    evals: Vec<RouteEvaluation>,
    total_cost: f64,
}

/// Solve CVRPTW-SoC using Contraction Hierarchies + Parallel Tempering + Tabu Search.
pub fn solve_cvrptw_soc(
    ch: &ContractionHierarchy,
    orders: &[DeliveryOrder],
    riders: &[EvRiderSpec],
    swap_station_nodes: &[usize],
    cfg: &SolverConfig,
) -> Result<RoutingSolution> {
    let t_start = Instant::now();

    for r in riders {
        r.validate()?;
    }
    for o in orders {
        o.validate()?;
        if o.pickup_node >= ch.node_count() || o.dropoff_node >= ch.node_count() {
            return Err(RoutingError::GraphError("order node out of road graph bounds".to_string()));
        }
    }

    if riders.is_empty() {
        let mut held = Vec::new();
        let mut unass = Vec::new();
        for o in orders {
            if o.basket_cents.requires_mtaa_wave() {
                held.push(o.id);
            } else {
                unass.push(o.id);
            }
        }
        return Ok(RoutingSolution {
            routes: Vec::new(),
            held_micro_orders: held,
            unassigned_orders: unass,
            total_objective_cost: 0.0,
            total_dist_m: 0.0,
            total_dead_km: 0.0,
            total_tardiness_s: 0.0,
            solve_time_us: t_start.elapsed().as_micros(),
        });
    }

    let ctx = SolverContext::new(ch, orders, riders, swap_station_nodes, cfg)?;

    // Step 1: Partition orders into micro-order wave candidates (< KES 250) and express-eligible (>= KES 250)
    let mut micro_indices: Vec<usize> = Vec::new();
    let mut express_indices: Vec<usize> = Vec::new();
    for (idx, o) in orders.iter().enumerate() {
        if o.basket_cents.requires_mtaa_wave() {
            micro_indices.push(idx);
        } else {
            express_indices.push(idx);
        }
    }

    // Form geofenced Mtaa Wave clusters (each >= 3 drops within <= 2,000 m diameter)
    let mut micro_clusters: Vec<Vec<usize>> = Vec::new();
    let mut used_micro = vec![false; orders.len()];
    let n_ord = orders.len();

    for &seed in &micro_indices {
        if used_micro[seed] {
            continue;
        }
        let mut cluster = vec![seed];
        // Gather nearby micro-orders keeping cluster pairwise spread <= MTAA_WAVE_MAX_GEOFENCE_M
        let mut candidates: Vec<(f64, usize)> = micro_indices
            .iter()
            .copied()
            .filter(|&j| j != seed && !used_micro[j])
            .map(|j| (ctx.order_dropoff_spread[seed * n_ord + j], j))
            .filter(|&(d, _)| d <= MTAA_WAVE_MAX_GEOFENCE_M)
            .collect();
        candidates.sort_by(|a, b| a.0.partial_cmp(&b.0).unwrap_or(std::cmp::Ordering::Equal));

        for &(_, cand) in &candidates {
            let fits_geofence = cluster.iter().all(|&m| {
                ctx.order_dropoff_spread[m * n_ord + cand] <= MTAA_WAVE_MAX_GEOFENCE_M
            });
            if fits_geofence && cluster.len() < 6 {
                cluster.push(cand);
            }
        }

        if cluster.len() >= MTAA_WAVE_MIN_DROPS {
            for &m in &cluster {
                used_micro[m] = true;
            }
            micro_clusters.push(cluster);
        }
    }

    // Any remaining sub-KES 250 orders cannot form a >= 3-drop wave -> HELD (never solo dispatched!)
    let mut held_micro_orders: Vec<Uuid> = Vec::new();
    for &idx in &micro_indices {
        if !used_micro[idx] {
            held_micro_orders.push(orders[idx].id);
        }
    }

    // Step 2: Construct initial feasible solution
    let mut init_routes: Vec<Vec<RouteStop>> = vec![Vec::new(); riders.len()];
    let mut init_evals: Vec<RouteEvaluation> = (0..riders.len())
        .map(|r| ctx.evaluate_route(r, &[]).expect("empty route always valid"))
        .collect();
    let mut unassigned_orders: Vec<Uuid> = Vec::new();

    // Assign each Mtaa Wave micro-cluster atomically to the best feasible rider
    for cluster in micro_clusters {
        let mut best_r: Option<(usize, Vec<RouteStop>, RouteEvaluation)> = None;
        for r_idx in 0..riders.len() {
            let mut cand_stops = init_routes[r_idx].clone();
            // Interleave Pickup -> Dropoff or batch Pickups then Dropoffs (try batched pickups first, then sequential)
            let mut seq1 = cand_stops.clone();
            for &oi in &cluster {
                seq1.push(RouteStop::Pickup(oi));
            }
            for &oi in &cluster {
                seq1.push(RouteStop::Dropoff(oi));
            }
            if let Some((built, ev)) = ctx.evaluate_with_optional_swap(r_idx, &seq1) {
                let delta = ev.objective_cost - init_evals[r_idx].objective_cost;
                let better = best_r
                    .as_ref()
                    .map(|(_, _, bev)| delta < bev.objective_cost - init_evals[r_idx].objective_cost)
                    .unwrap_or(true);
                if better {
                    best_r = Some((r_idx, built, ev));
                }
            }

            // Also try pickup-then-dropoff per order in cluster
            for &oi in &cluster {
                cand_stops.push(RouteStop::Pickup(oi));
                cand_stops.push(RouteStop::Dropoff(oi));
            }
            if let Some((built, ev)) = ctx.evaluate_with_optional_swap(r_idx, &cand_stops) {
                let delta = ev.objective_cost - init_evals[r_idx].objective_cost;
                let better = best_r
                    .as_ref()
                    .map(|(_, _, bev)| delta < bev.objective_cost - init_evals[r_idx].objective_cost)
                    .unwrap_or(true);
                if better {
                    best_r = Some((r_idx, built, ev));
                }
            }
        }

        if let Some((r_idx, stops, ev)) = best_r {
            init_routes[r_idx] = stops;
            init_evals[r_idx] = ev;
        } else {
            for oi in cluster {
                held_micro_orders.push(orders[oi].id);
            }
        }
    }

    // Assign express-eligible (>= KES 250) orders via cheapest feasible insertion
    for oi in express_indices {
        let mut best_ins: Option<(usize, Vec<RouteStop>, RouteEvaluation, f64)> = None;
        for r_idx in 0..riders.len() {
            let base = &init_routes[r_idx];
            // Strip existing swap stops when testing re-insertion or append cleanly
            let max_p = base.len();
            for p_pos in 0..=max_p {
                for d_pos in (p_pos + 1)..=(max_p + 1) {
                    let mut cand = Vec::with_capacity(max_p + 2);
                    cand.extend_from_slice(&base[..p_pos]);
                    cand.push(RouteStop::Pickup(oi));
                    cand.extend_from_slice(&base[p_pos..d_pos - 1]);
                    cand.push(RouteStop::Dropoff(oi));
                    cand.extend_from_slice(&base[d_pos - 1..]);

                    if let Some((built, ev)) = ctx.evaluate_with_optional_swap(r_idx, &cand) {
                        let delta = ev.objective_cost - init_evals[r_idx].objective_cost;
                        let better = best_ins
                            .as_ref()
                            .map(|(_, _, _, bd)| delta < *bd)
                            .unwrap_or(true);
                        if better {
                            best_ins = Some((r_idx, built, ev, delta));
                        }
                    }
                    // Bound insertion scan on long routes to keep initial construction fast
                    if d_pos - p_pos > 4 {
                        break;
                    }
                }
            }
        }

        if let Some((r_idx, stops, ev, _)) = best_ins {
            init_routes[r_idx] = stops;
            init_evals[r_idx] = ev;
        } else {
            unassigned_orders.push(orders[oi].id);
        }
    }

    let init_total: f64 = init_evals.iter().map(|e| e.objective_cost).sum();
    let initial_state = SolverState {
        routes: init_routes,
        evals: init_evals,
        total_cost: init_total,
    };

    // Step 3: Parallel Tempering (4 replicas) + Tabu Search refinement
    let betas = [2.5_f64, 0.8_f64, 0.25_f64, 0.08_f64];
    let mut replicas: Vec<SolverState> = vec![initial_state.clone(); betas.len()];
    let mut global_best = initial_state;
    let mut tabu_until: Vec<HashMap<(usize, usize), usize>> = vec![HashMap::new(); betas.len()];
    let mut rng = StdRng::seed_from_u64(cfg.rng_seed);

    for iter in 0..cfg.pt_iterations {
        for rep_idx in 0..betas.len() {
            let state = &mut replicas[rep_idx];
            if riders.is_empty() {
                continue;
            }
            let r_from = rng.gen_range(0..riders.len());
            if state.routes[r_from].len() < 2 {
                continue;
            }

            // Pick a random order present in r_from
            let drop_positions: Vec<usize> = state.routes[r_from]
                .iter()
                .filter_map(|s| match s {
                    RouteStop::Dropoff(oi) => Some(*oi),
                    _ => None,
                })
                .collect();
            if drop_positions.is_empty() {
                continue;
            }
            let oi = drop_positions[rng.gen_range(0..drop_positions.len())];

            // Choose operator: 50% Intra-route reorder, 50% Inter-route relocate
            if riders.len() == 1 || rng.gen_bool(0.5) {
                // Intra-route reorder of stops (excluding BatterySwap, re-evaluated with swap repair)
                let cleaned: Vec<RouteStop> = state.routes[r_from]
                    .iter()
                    .copied()
                    .filter(|s| !matches!(s, RouteStop::BatterySwap(_)) && *s != RouteStop::Pickup(oi) && *s != RouteStop::Dropoff(oi))
                    .collect();
                let m = cleaned.len();
                let p_pos = rng.gen_range(0..=m);
                let d_pos = rng.gen_range((p_pos + 1)..=(m + 1));
                let mut cand = Vec::with_capacity(m + 2);
                cand.extend_from_slice(&cleaned[..p_pos]);
                cand.push(RouteStop::Pickup(oi));
                cand.extend_from_slice(&cleaned[p_pos..d_pos - 1]);
                cand.push(RouteStop::Dropoff(oi));
                cand.extend_from_slice(&cleaned[d_pos - 1..]);

                if let Some((built, ev)) = ctx.evaluate_with_optional_swap(r_from, &cand) {
                    let delta = ev.objective_cost - state.evals[r_from].objective_cost;
                    let accept = delta <= 0.0
                        || rng.gen::<f64>() < (-betas[rep_idx] * delta).exp();
                    if accept {
                        state.routes[r_from] = built;
                        state.evals[r_from] = ev;
                        state.total_cost += delta;
                        if state.total_cost + 1e-9 < global_best.total_cost {
                            global_best = state.clone();
                        }
                    }
                }
            } else {
                // Inter-route relocate of order `oi` from `r_from` to `r_to`
                let r_to = loop {
                    let c = rng.gen_range(0..riders.len());
                    if c != r_from {
                        break c;
                    }
                };

                let is_tabu = tabu_until[rep_idx]
                    .get(&(oi, r_to))
                    .map(|&exp| iter < exp)
                    .unwrap_or(false);

                let src_cleaned: Vec<RouteStop> = state.routes[r_from]
                    .iter()
                    .copied()
                    .filter(|s| *s != RouteStop::Pickup(oi) && *s != RouteStop::Dropoff(oi))
                    .collect();

                let Some((src_built, src_ev)) = ctx.evaluate_with_optional_swap(r_from, &src_cleaned) else {
                    continue;
                };

                let dst_len = state.routes[r_to].len();
                let p_pos = rng.gen_range(0..=dst_len);
                let d_pos = rng.gen_range((p_pos + 1)..=(dst_len + 1));
                let mut dst_cand = Vec::with_capacity(dst_len + 2);
                dst_cand.extend_from_slice(&state.routes[r_to][..p_pos]);
                dst_cand.push(RouteStop::Pickup(oi));
                dst_cand.extend_from_slice(&state.routes[r_to][p_pos..d_pos - 1]);
                dst_cand.push(RouteStop::Dropoff(oi));
                dst_cand.extend_from_slice(&state.routes[r_to][d_pos - 1..]);

                let Some((dst_built, dst_ev)) = ctx.evaluate_with_optional_swap(r_to, &dst_cand) else {
                    continue;
                };

                let delta = (src_ev.objective_cost + dst_ev.objective_cost)
                    - (state.evals[r_from].objective_cost + state.evals[r_to].objective_cost);
                let candidate_total = state.total_cost + delta;
                let aspiration = candidate_total + 1e-9 < global_best.total_cost;

                if is_tabu && !aspiration {
                    continue;
                }

                let accept = delta <= 0.0 || rng.gen::<f64>() < (-betas[rep_idx] * delta).exp();
                if accept {
                    state.routes[r_from] = src_built;
                    state.evals[r_from] = src_ev;
                    state.routes[r_to] = dst_built;
                    state.evals[r_to] = dst_ev;
                    state.total_cost = candidate_total;
                    tabu_until[rep_idx].insert((oi, r_from), iter + cfg.tabu_tenure);

                    if state.total_cost + 1e-9 < global_best.total_cost {
                        global_best = state.clone();
                    }
                }
            }
        }

        // Parallel Tempering adjacent replica exchange every 10 steps
        if iter % 10 == 9 {
            for r in 0..(betas.len() - 1) {
                let exponent = (betas[r] - betas[r + 1])
                    * (replicas[r].total_cost - replicas[r + 1].total_cost);
                let p_swap = if exponent >= 0.0 { 1.0 } else { exponent.exp() };
                if rng.gen::<f64>() < p_swap {
                    replicas.swap(r, r + 1);
                }
            }
        }
    }

    let mut planned = Vec::new();
    let mut sum_dist = 0.0;
    let mut sum_dead = 0.0;
    let mut sum_tardy = 0.0;

    for (r_idx, stops) in global_best.routes.into_iter().enumerate() {
        let ev = global_best.evals[r_idx].clone();
        if stops.is_empty() {
            continue;
        }
        let order_ids: Vec<Uuid> = stops
            .iter()
            .filter_map(|s| match s {
                RouteStop::Dropoff(oi) => Some(orders[*oi].id),
                _ => None,
            })
            .collect();
        sum_dist += ev.total_dist_m;
        sum_dead += ev.dead_dist_m;
        sum_tardy += ev.tardiness_s;

        planned.push(PlannedRiderRoute {
            rider_id: riders[r_idx].id,
            rider_index: r_idx,
            stops,
            order_ids,
            metrics: ev,
        });
    }

    Ok(RoutingSolution {
        routes: planned,
        held_micro_orders,
        unassigned_orders,
        total_objective_cost: global_best.total_cost,
        total_dist_m: sum_dist,
        total_dead_km: sum_dead / 1000.0,
        total_tardiness_s: sum_tardy,
        solve_time_us: t_start.elapsed().as_micros(),
    })
}
