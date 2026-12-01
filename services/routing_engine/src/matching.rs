//! Bipartite & Tripartite Order-to-Duka-to-Rider Matching:
//! - Hungarian Algorithm (Kuhn-Munkres O(n^3))
//! - Min-Cost Max-Flow (Successive Shortest Augmenting Path)
//! - CAK Cap. 504 Section 21(4) Compliant Cost Function (zero RRP deviation bias)

use crate::error::{Result, RoutingError};
use crate::ffi_simd;
use serde::{Deserialize, Serialize};
use std::collections::VecDeque;
use uuid::Uuid;

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct DukaCandidateOffer {
    pub duka_id: Uuid,
    pub duka_node: usize,
    pub lat_deg: f64,
    pub lon_deg: f64,
    /// Fulfillment SLA score in [0, 1000].
    pub fulfillment_sla_score: u16,
    /// Minimum days to FIFO batch expiry for requested SKUs.
    pub min_fifo_days_to_expiry: u16,
    /// Merchant-set retail basket price in integer KES cents.
    pub merchant_basket_cents: i64,
    /// Producer Non-Binding RRP in integer cents (stored for display ONLY; MUST NEVER affect matching cost).
    pub non_binding_rrp_cents: i64,
    /// Available concurrent order fulfillment slots at this duka.
    pub available_slots: u32,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct UnanchoredOrderDemand {
    pub order_id: Uuid,
    pub consumer_lat_deg: f64,
    pub consumer_lon_deg: f64,
    /// Estimated rider loop insertion distance in meters if routed via candidate duka.
    pub base_rider_insertion_m: f64,
}

#[derive(Copy, Clone, Debug)]
pub struct MatchingWeights {
    pub w_sla_penalty: f64,
    pub w_distance_m: f64,
    pub w_fifo_urgency: f64,
    pub w_rider_insertion_m: f64,
    pub w_merchant_price_kes: f64,
}

impl Default for MatchingWeights {
    fn default() -> Self {
        Self {
            w_sla_penalty: 0.4,
            w_distance_m: 1.0,
            w_fifo_urgency: 80.0,
            w_rider_insertion_m: 0.8,
            w_merchant_price_kes: 0.5,
        }
    }
}

/// Compute CAK Section 21(4)-compliant bipartite/tripartite edge cost in scaled integer micro-units.
/// Strictly invariant with respect to `non_binding_rrp_cents` (d(cost)/d(RRP) == 0).
pub fn compute_cak_compliant_cost_matrix(
    orders: &[UnanchoredOrderDemand],
    dukas: &[DukaCandidateOffer],
    rider_insertion_m: &[f64],
    weights: &MatchingWeights,
) -> Result<Vec<i64>> {
    let n_ord = orders.len();
    let n_duka = dukas.len();
    if rider_insertion_m.len() != n_ord * n_duka {
        return Err(RoutingError::InvalidInput(
            "rider_insertion_m must have len == orders.len() * dukas.len()".to_string(),
        ));
    }
    if n_ord == 0 || n_duka == 0 {
        return Ok(Vec::new());
    }

    let o_lats: Vec<f64> = orders.iter().map(|o| o.consumer_lat_deg).collect();
    let o_lons: Vec<f64> = orders.iter().map(|o| o.consumer_lon_deg).collect();
    let d_lats: Vec<f64> = dukas.iter().map(|d| d.lat_deg).collect();
    let d_lons: Vec<f64> = dukas.iter().map(|d| d.lon_deg).collect();

    // Compute exact pairwise Haversine distance matrix via Phase 2B C++23 AVX2/NEON FFI
    let dist_mat = ffi_simd::pairwise_haversine_matrix(&o_lats, &o_lons, &d_lats, &d_lons)?;

    let mut costs = vec![0i64; n_ord * n_duka];
    for i in 0..n_ord {
        for j in 0..n_duka {
            let d = &dukas[j];
            let sla_penalty = (1000u16.saturating_sub(d.fulfillment_sla_score.min(1000))) as f64;
            let dist_m = dist_mat[i * n_duka + j];
            let fifo_urgency = -(-((d.min_fifo_days_to_expiry as f64) / 30.0)).exp();
            let ins_m = rider_insertion_m[i * n_duka + j];
            let price_kes = (d.merchant_basket_cents as f64) / 100.0;

            // Note: d.non_binding_rrp_cents is intentionally unused (CAK Sec 21(4) invariance).
            let raw_cost = weights.w_sla_penalty * sla_penalty
                + weights.w_distance_m * dist_m
                + weights.w_fifo_urgency * fifo_urgency
                + weights.w_rider_insertion_m * ins_m
                + weights.w_merchant_price_kes * price_kes;

            costs[i * n_duka + j] = (raw_cost * 1000.0).round() as i64;
        }
    }
    Ok(costs)
}

/// Kuhn-Munkres (Hungarian) O(n^3) exact minimum-cost bipartite matching.
/// Returns `assignment[row] = Some(col)` for each row (or `None` if cols < rows) and total cost.
pub fn hungarian_min_cost(
    cost_matrix: &[i64],
    rows: usize,
    cols: usize,
) -> Result<(Vec<Option<usize>>, i64)> {
    if cost_matrix.len() != rows * cols {
        return Err(RoutingError::InvalidInput("cost matrix dimension mismatch".to_string()));
    }
    if rows == 0 {
        return Ok((Vec::new(), 0));
    }
    if cols == 0 {
        return Ok((vec![None; rows], 0));
    }

    let n = rows.max(cols);
    let inf: i64 = 1_000_000_000_000_000i64;
    let pad_cost: i64 = 1_000_000_000_000i64;

    let mut u = vec![0i64; n + 1];
    let mut v = vec![0i64; n + 1];
    let mut p = vec![0usize; n + 1];
    let mut way = vec![0usize; n + 1];

    for i in 1..=n {
        p[0] = i;
        let mut j0 = 0usize;
        let mut minv = vec![inf; n + 1];
        let mut used = vec![false; n + 1];

        loop {
            used[j0] = true;
            let i0 = p[j0];
            let mut delta = inf;
            let mut j1 = 0usize;

            for j in 1..=n {
                if !used[j] {
                    let c = if i0 <= rows && j <= cols {
                        cost_matrix[(i0 - 1) * cols + (j - 1)]
                    } else {
                        pad_cost
                    };
                    let cur = c.saturating_sub(u[i0]).saturating_sub(v[j]);
                    if cur < minv[j] {
                        minv[j] = cur;
                        way[j] = j0;
                    }
                    if minv[j] < delta {
                        delta = minv[j];
                        j1 = j;
                    }
                }
            }

            for j in 0..=n {
                if used[j] {
                    u[p[j]] = u[p[j]].saturating_add(delta);
                    v[j] = v[j].saturating_sub(delta);
                } else {
                    minv[j] = minv[j].saturating_sub(delta);
                }
            }

            j0 = j1;
            if p[j0] == 0 {
                break;
            }
        }

        loop {
            let j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
            if j0 == 0 {
                break;
            }
        }
    }

    let mut row_to_col = vec![None; rows];
    let mut total_cost = 0i64;
    for (j, &pj) in p.iter().enumerate().take(cols + 1).skip(1) {
        if pj >= 1 && pj <= rows {
            let r = pj - 1;
            let c = j - 1;
            row_to_col[r] = Some(c);
            total_cost = total_cost.saturating_add(cost_matrix[r * cols + c]);
        }
    }
    Ok((row_to_col, total_cost))
}

#[derive(Clone, Debug)]
struct FlowEdge {
    to: usize,
    rev: usize,
    cap: i64,
    cost: i64,
}

/// Directed Min-Cost Max-Flow solver (Successive Shortest Augmenting Path with SPFA)
/// for capacitated tripartite Order -> Duka -> Rider assignment.
pub struct MinCostMaxFlow {
    adj: Vec<Vec<FlowEdge>>,
}

impl MinCostMaxFlow {
    pub fn new(num_nodes: usize) -> Self {
        Self {
            adj: vec![Vec::new(); num_nodes],
        }
    }

    pub fn add_edge(&mut self, from: usize, to: usize, cap: i64, cost: i64) {
        let fwd_rev = self.adj[to].len();
        let rev_rev = self.adj[from].len();
        self.adj[from].push(FlowEdge {
            to,
            rev: fwd_rev,
            cap,
            cost,
        });
        self.adj[to].push(FlowEdge {
            to: from,
            rev: rev_rev,
            cap: 0,
            cost: -cost,
        });
    }

    pub fn flow_on_edge(&self, from: usize, to: usize) -> i64 {
        for e in &self.adj[from] {
            if e.to == to {
                return self.adj[to][e.rev].cap;
            }
        }
        0
    }

    pub fn min_cost_max_flow(&mut self, src: usize, sink: usize) -> (i64, i64) {
        let n = self.adj.len();
        let mut total_flow = 0i64;
        let mut total_cost = 0i64;
        let inf = i64::MAX / 4;

        loop {
            let mut dist = vec![inf; n];
            let mut parent_node = vec![usize::MAX; n];
            let mut parent_edge = vec![usize::MAX; n];
            let mut in_queue = vec![false; n];
            let mut q = VecDeque::new();

            dist[src] = 0;
            in_queue[src] = true;
            q.push_back(src);

            while let Some(u) = q.pop_front() {
                in_queue[u] = false;
                for (idx, e) in self.adj[u].iter().enumerate() {
                    if e.cap > 0 && dist[u] + e.cost < dist[e.to] {
                        dist[e.to] = dist[u] + e.cost;
                        parent_node[e.to] = u;
                        parent_edge[e.to] = idx;
                        if !in_queue[e.to] {
                            in_queue[e.to] = true;
                            q.push_back(e.to);
                        }
                    }
                }
            }

            if dist[sink] >= inf {
                break;
            }

            let mut push = i64::MAX;
            let mut cur = sink;
            while cur != src {
                let pn = parent_node[cur];
                let pe = parent_edge[cur];
                push = push.min(self.adj[pn][pe].cap);
                cur = pn;
            }

            cur = sink;
            while cur != src {
                let pn = parent_node[cur];
                let pe = parent_edge[cur];
                let rev = self.adj[pn][pe].rev;
                self.adj[pn][pe].cap -= push;
                self.adj[cur][rev].cap += push;
                cur = pn;
            }

            total_flow += push;
            total_cost += push * dist[sink];
        }

        (total_flow, total_cost)
    }
}

/// Capacitated Order -> Duka matching via Min-Cost Max-Flow honoring duka slot limits.
pub fn match_orders_to_dukas_mcmf(
    orders: &[UnanchoredOrderDemand],
    dukas: &[DukaCandidateOffer],
    rider_insertion_m: &[f64],
    weights: &MatchingWeights,
) -> Result<(Vec<Option<usize>>, i64)> {
    let cost_mat =
        compute_cak_compliant_cost_matrix(orders, dukas, rider_insertion_m, weights)?;
    let n_ord = orders.len();
    let n_duka = dukas.len();
    if n_ord == 0 || n_duka == 0 {
        return Ok((vec![None; n_ord], 0));
    }

    let src = 0usize;
    let ord_off = 1usize;
    let duka_off = ord_off + n_ord;
    let sink = duka_off + n_duka;

    let mut mcmf = MinCostMaxFlow::new(sink + 1);
    for i in 0..n_ord {
        mcmf.add_edge(src, ord_off + i, 1, 0);
        for j in 0..n_duka {
            if dukas[j].available_slots > 0 {
                mcmf.add_edge(ord_off + i, duka_off + j, 1, cost_mat[i * n_duka + j]);
            }
        }
    }
    for (j, d) in dukas.iter().enumerate() {
        mcmf.add_edge(duka_off + j, sink, d.available_slots as i64, 0);
    }

    let (_flow, total_cost) = mcmf.min_cost_max_flow(src, sink);
    let mut assignment = vec![None; n_ord];
    for (i, slot) in assignment.iter_mut().enumerate().take(n_ord) {
        for j in 0..n_duka {
            if mcmf.flow_on_edge(ord_off + i, duka_off + j) > 0 {
                *slot = Some(j);
                break;
            }
        }
    }
    Ok((assignment, total_cost))
}
