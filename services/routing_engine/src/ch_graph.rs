//! Contraction Hierarchies paired with Bidirectional A* over Nairobi/Zimmerman road graphs.

use crate::error::{Result, RoutingError};
use crate::ffi_simd;
use std::cmp::Ordering;
use std::collections::BinaryHeap;

#[derive(Clone, Debug)]
pub struct RoadNode {
    pub id: usize,
    pub lat_deg: f64,
    pub lon_deg: f64,
    pub utm_easting_m: f64,
    pub utm_northing_m: f64,
}

#[derive(Copy, Clone, Debug)]
pub struct RoadEdge {
    pub to: usize,
    pub distance_m: f64,
    pub travel_time_s: f64,
    pub grade: f64,
}

#[derive(Clone, Debug)]
pub struct RoadGraph {
    pub nodes: Vec<RoadNode>,
    pub adj: Vec<Vec<RoadEdge>>,
}

impl RoadGraph {
    /// Construct a road graph and project all node coordinates to UTM Zone 37S via C++23 AVX2/NEON FFI.
    pub fn from_lat_lon(coords: &[(f64, f64)]) -> Result<Self> {
        let lats: Vec<f64> = coords.iter().map(|c| c.0).collect();
        let lons: Vec<f64> = coords.iter().map(|c| c.1).collect();
        let (eastings, northings) = ffi_simd::project_utm37s_batch(&lats, &lons)?;

        let mut nodes = Vec::with_capacity(coords.len());
        for (id, &(lat, lon)) in coords.iter().enumerate() {
            nodes.push(RoadNode {
                id,
                lat_deg: lat,
                lon_deg: lon,
                utm_easting_m: eastings[id],
                utm_northing_m: northings[id],
            });
        }
        Ok(Self {
            nodes,
            adj: vec![Vec::new(); coords.len()],
        })
    }

    pub fn add_directed_edge(
        &mut self,
        from: usize,
        to: usize,
        distance_m: f64,
        travel_time_s: f64,
        grade: f64,
    ) -> Result<()> {
        if from >= self.nodes.len() || to >= self.nodes.len() {
            return Err(RoutingError::GraphError("edge vertex out of bounds".to_string()));
        }
        if distance_m < 0.0 || travel_time_s < 0.0 || !distance_m.is_finite() || !travel_time_s.is_finite() {
            return Err(RoutingError::GraphError("negative or non-finite edge weight".to_string()));
        }
        // Admissible Euclidean lower-bound sanity check: road distance >= planar straight-line distance
        let dx = self.nodes[to].utm_easting_m - self.nodes[from].utm_easting_m;
        let dy = self.nodes[to].utm_northing_m - self.nodes[from].utm_northing_m;
        let euclid = (dx * dx + dy * dy).sqrt();
        let safe_dist = distance_m.max(euclid);

        self.adj[from].push(RoadEdge {
            to,
            distance_m: safe_dist,
            travel_time_s,
            grade,
        });
        Ok(())
    }

    pub fn add_bidirectional_edge(
        &mut self,
        u: usize,
        v: usize,
        distance_m: f64,
        travel_time_s: f64,
        grade_u_to_v: f64,
    ) -> Result<()> {
        self.add_directed_edge(u, v, distance_m, travel_time_s, grade_u_to_v)?;
        self.add_directed_edge(v, u, distance_m, travel_time_s, -grade_u_to_v)
    }

    /// Reference single-source Dijkstra for exactness verification against Contraction Hierarchies.
    pub fn dijkstra_reference(&self, src: usize, dst: usize) -> Option<(f64, f64)> {
        let n = self.nodes.len();
        if src >= n || dst >= n {
            return None;
        }
        if src == dst {
            return Some((0.0, 0.0));
        }
        let mut dist = vec![f64::INFINITY; n];
        let mut time = vec![f64::INFINITY; n];
        let mut heap = BinaryHeap::new();
        dist[src] = 0.0;
        time[src] = 0.0;
        heap.push(HeapState { cost: 0.0, node: src });

        while let Some(HeapState { cost, node }) = heap.pop() {
            if node == dst {
                return Some((dist[dst], time[dst]));
            }
            if cost > dist[node] + 1e-9 {
                continue;
            }
            for e in &self.adj[node] {
                let nc = cost + e.distance_m;
                if nc + 1e-9 < dist[e.to] {
                    dist[e.to] = nc;
                    time[e.to] = time[node] + e.travel_time_s;
                    heap.push(HeapState { cost: nc, node: e.to });
                }
            }
        }
        None
    }
}

#[derive(Copy, Clone, Debug)]
struct HeapState {
    cost: f64,
    node: usize,
}

impl PartialEq for HeapState {
    fn eq(&self, other: &Self) -> bool {
        self.cost == other.cost && self.node == other.node
    }
}
impl Eq for HeapState {}

impl Ord for HeapState {
    fn cmp(&self, other: &Self) -> Ordering {
        other
            .cost
            .partial_cmp(&self.cost)
            .unwrap_or(Ordering::Equal)
            .then_with(|| self.node.cmp(&other.node))
    }
}
impl PartialOrd for HeapState {
    fn partial_cmp(&self, other: &Self) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}

#[derive(Copy, Clone, Debug)]
pub struct ChArc {
    pub to: usize,
    pub distance_m: f64,
    pub travel_time_s: f64,
    pub energy_grade_factor: f64,
}

#[derive(Clone, Debug)]
pub struct PathMetrics {
    pub distance_m: f64,
    pub travel_time_s: f64,
    pub energy_grade_factor: f64,
}

/// Contraction Hierarchies index supporting Bidirectional A* shortest-path queries.
pub struct ContractionHierarchy {
    nodes: Vec<RoadNode>,
    rank: Vec<usize>,
    upward: Vec<Vec<ChArc>>,
    downward_rev: Vec<Vec<ChArc>>,
}

#[derive(Copy, Clone, Debug)]
struct DynEdge {
    to: usize,
    dist: f64,
    time: f64,
    grade_cost: f64,
}

impl ContractionHierarchy {
    /// Preprocess a RoadGraph into upward/downward Contraction Hierarchies with shortcut arcs.
    pub fn build(graph: &RoadGraph) -> Self {
        let n = graph.nodes.len();
        let mut out_edges: Vec<Vec<DynEdge>> = vec![Vec::new(); n];
        let mut in_edges: Vec<Vec<DynEdge>> = vec![Vec::new(); n];

        for (u, edges) in graph.adj.iter().enumerate() {
            for e in edges {
                let g_cost = e.distance_m * e.grade.max(0.0);
                out_edges[u].push(DynEdge {
                    to: e.to,
                    dist: e.distance_m,
                    time: e.travel_time_s,
                    grade_cost: g_cost,
                });
                in_edges[e.to].push(DynEdge {
                    to: u,
                    dist: e.distance_m,
                    time: e.travel_time_s,
                    grade_cost: g_cost,
                });
            }
        }

        // Order vertices by initial (in_deg * out_deg - in_deg - out_deg) edge-difference heuristic
        let mut order: Vec<usize> = (0..n).collect();
        order.sort_by_key(|&v| {
            let id = in_edges[v].len() as isize;
            let od = out_edges[v].len() as isize;
            (id * od) - id - od
        });

        let mut rank = vec![0usize; n];
        for (r, &v) in order.iter().enumerate() {
            rank[v] = r;
        }

        let mut contracted = vec![false; n];
        let mut dist_scratch = vec![f64::INFINITY; n];
        let mut seen_nodes: Vec<usize> = Vec::new();

        for &v in &order {
            contracted[v] = true;

            // Collect active incoming and outgoing neighbors
            let ins: Vec<DynEdge> = in_edges[v]
                .iter()
                .copied()
                .filter(|e| !contracted[e.to])
                .collect();
            let outs: Vec<DynEdge> = out_edges[v]
                .iter()
                .copied()
                .filter(|e| !contracted[e.to])
                .collect();

            if ins.is_empty() || outs.is_empty() {
                continue;
            }

            let max_out_dist = outs.iter().map(|e| e.dist).fold(0.0_f64, f64::max);

            for &in_e in &ins {
                let u = in_e.to;
                let limit = in_e.dist + max_out_dist;

                // Bounded witness Dijkstra from u avoiding v and contracted nodes
                for &idx in &seen_nodes {
                    dist_scratch[idx] = f64::INFINITY;
                }
                seen_nodes.clear();

                let mut pq = BinaryHeap::new();
                dist_scratch[u] = 0.0;
                seen_nodes.push(u);
                pq.push(HeapState { cost: 0.0, node: u });

                let mut settled = 0usize;
                while let Some(HeapState { cost, node }) = pq.pop() {
                    if cost > dist_scratch[node] + 1e-9 || cost > limit {
                        continue;
                    }
                    settled += 1;
                    if settled > 64 {
                        break; // Bounded witness search preserves exactness (may add harmless shortcut)
                    }
                    for &e in &out_edges[node] {
                        if contracted[e.to] {
                            continue;
                        }
                        let nc = cost + e.dist;
                        if nc <= limit + 1e-9 && nc + 1e-9 < dist_scratch[e.to] {
                            if dist_scratch[e.to].is_infinite() {
                                seen_nodes.push(e.to);
                            }
                            dist_scratch[e.to] = nc;
                            pq.push(HeapState { cost: nc, node: e.to });
                        }
                    }
                }

                for &out_e in &outs {
                    let w = out_e.to;
                    if u == w {
                        continue;
                    }
                    let via_v = in_e.dist + out_e.dist;
                    if dist_scratch[w] > via_v + 1e-9 {
                        let sc_time = in_e.time + out_e.time;
                        let sc_grade = in_e.grade_cost + out_e.grade_cost;
                        insert_or_relax(&mut out_edges[u], w, via_v, sc_time, sc_grade);
                        insert_or_relax(&mut in_edges[w], u, via_v, sc_time, sc_grade);
                    }
                }
            }
        }

        let mut upward = vec![Vec::new(); n];
        let mut downward_rev = vec![Vec::new(); n];

        for u in 0..n {
            for &e in &out_edges[u] {
                let arc = ChArc {
                    to: e.to,
                    distance_m: e.dist,
                    travel_time_s: e.time,
                    energy_grade_factor: e.grade_cost,
                };
                if rank[u] < rank[e.to] {
                    upward[u].push(arc);
                } else {
                    // Store reverse arc on target node for backward search in G^down
                    downward_rev[e.to].push(ChArc {
                        to: u,
                        distance_m: e.dist,
                        travel_time_s: e.time,
                        energy_grade_factor: e.grade_cost,
                    });
                }
            }
        }

        Self {
            nodes: graph.nodes.clone(),
            rank,
            upward,
            downward_rev,
        }
    }

    #[inline]
    fn utm_heuristic(&self, a: usize, b: usize) -> f64 {
        let dx = self.nodes[b].utm_easting_m - self.nodes[a].utm_easting_m;
        let dy = self.nodes[b].utm_northing_m - self.nodes[a].utm_northing_m;
        (dx * dx + dy * dy).sqrt()
    }

    /// Exact Bidirectional CH + A* shortest-path query from `src` to `dst`.
    pub fn shortest_path(&self, src: usize, dst: usize) -> Option<PathMetrics> {
        let n = self.nodes.len();
        if src >= n || dst >= n {
            return None;
        }
        if src == dst {
            return Some(PathMetrics {
                distance_m: 0.0,
                travel_time_s: 0.0,
                energy_grade_factor: 0.0,
            });
        }

        let _ = &self.rank; // rank encoded directly in upward / downward_rev topology

        let mut df = vec![f64::INFINITY; n];
        let mut tf = vec![0.0; n];
        let mut gf = vec![0.0; n];

        let mut db = vec![f64::INFINITY; n];
        let mut tb = vec![0.0; n];
        let mut gb = vec![0.0; n];

        let mut pq_f = BinaryHeap::new();
        let mut pq_b = BinaryHeap::new();

        df[src] = 0.0;
        db[dst] = 0.0;
        pq_f.push(HeapState {
            cost: self.utm_heuristic(src, dst),
            node: src,
        });
        pq_b.push(HeapState {
            cost: self.utm_heuristic(dst, src),
            node: dst,
        });

        let mut best_dist = f64::INFINITY;
        let mut best_time = f64::INFINITY;
        let mut best_grade = 0.0;

        while !pq_f.is_empty() || !pq_b.is_empty() {
            if let Some(HeapState { cost: f_est, node: u }) = pq_f.pop() {
                if f_est <= best_dist + 1e-9 && df[u] + self.utm_heuristic(u, dst) <= best_dist + 1e-9 {
                    if db[u].is_finite() {
                        let cand = df[u] + db[u];
                        if cand < best_dist {
                            best_dist = cand;
                            best_time = tf[u] + tb[u];
                            best_grade = gf[u] + gb[u];
                        }
                    }
                    for arc in &self.upward[u] {
                        let nd = df[u] + arc.distance_m;
                        if nd + 1e-9 < df[arc.to] {
                            df[arc.to] = nd;
                            tf[arc.to] = tf[u] + arc.travel_time_s;
                            gf[arc.to] = gf[u] + arc.energy_grade_factor;
                            let est = nd + self.utm_heuristic(arc.to, dst);
                            if est <= best_dist + 1e-9 {
                                pq_f.push(HeapState { cost: est, node: arc.to });
                            }
                        }
                    }
                }
            }

            if let Some(HeapState { cost: b_est, node: v }) = pq_b.pop() {
                if b_est <= best_dist + 1e-9 && db[v] + self.utm_heuristic(src, v) <= best_dist + 1e-9 {
                    if df[v].is_finite() {
                        let cand = df[v] + db[v];
                        if cand < best_dist {
                            best_dist = cand;
                            best_time = tf[v] + tb[v];
                            best_grade = gf[v] + gb[v];
                        }
                    }
                    for arc in &self.downward_rev[v] {
                        let nd = db[v] + arc.distance_m;
                        if nd + 1e-9 < db[arc.to] {
                            db[arc.to] = nd;
                            tb[arc.to] = tb[v] + arc.travel_time_s;
                            gb[arc.to] = gb[v] + arc.energy_grade_factor;
                            let est = nd + self.utm_heuristic(src, arc.to);
                            if est <= best_dist + 1e-9 {
                                pq_b.push(HeapState { cost: est, node: arc.to });
                            }
                        }
                    }
                }
            }

            let min_f = pq_f.peek().map(|s| s.cost).unwrap_or(f64::INFINITY);
            let min_b = pq_b.peek().map(|s| s.cost).unwrap_or(f64::INFINITY);
            if min_f > best_dist + 1e-9 && min_b > best_dist + 1e-9 {
                break;
            }
        }

        if best_dist.is_finite() {
            Some(PathMetrics {
                distance_m: best_dist,
                travel_time_s: best_time,
                energy_grade_factor: best_grade,
            })
        } else {
            None
        }
    }

    pub fn node_count(&self) -> usize {
        self.nodes.len()
    }

    /// Precompute full N x N shortest-path matrix over a subset of active graph vertices.
    pub fn shortest_path_matrix(&self, subset: &[usize]) -> Result<ShortestPathMatrix> {
        let k = subset.len();
        let mut dist = vec![f64::INFINITY; k * k];
        let mut time = vec![f64::INFINITY; k * k];
        let mut grade = vec![0.0; k * k];

        for (i, &u) in subset.iter().enumerate() {
            for (j, &v) in subset.iter().enumerate() {
                if let Some(m) = self.shortest_path(u, v) {
                    dist[i * k + j] = m.distance_m;
                    time[i * k + j] = m.travel_time_s;
                    grade[i * k + j] = m.energy_grade_factor;
                }
            }
        }
        Ok(ShortestPathMatrix {
            nodes: subset.to_vec(),
            dist_m: dist,
            time_s: time,
            grade_m: grade,
        })
    }
}

fn insert_or_relax(edges: &mut Vec<DynEdge>, to: usize, dist: f64, time: f64, grade_cost: f64) {
    if let Some(existing) = edges.iter_mut().find(|e| e.to == to) {
        if dist + 1e-9 < existing.dist {
            existing.dist = dist;
            existing.time = time;
            existing.grade_cost = grade_cost;
        }
    } else {
        edges.push(DynEdge {
            to,
            dist,
            time,
            grade_cost,
        });
    }
}

#[derive(Clone, Debug)]
pub struct ShortestPathMatrix {
    pub nodes: Vec<usize>,
    pub dist_m: Vec<f64>,
    pub time_s: Vec<f64>,
    pub grade_m: Vec<f64>,
}

impl ShortestPathMatrix {
    #[inline]
    pub fn dim(&self) -> usize {
        self.nodes.len()
    }

    #[inline]
    pub fn get(&self, i: usize, j: usize) -> (f64, f64, f64) {
        let k = self.nodes.len();
        let idx = i * k + j;
        (self.dist_m[idx], self.time_s[idx], self.grade_m[idx])
    }
}
