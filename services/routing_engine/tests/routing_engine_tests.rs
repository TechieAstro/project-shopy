use proptest::prelude::*;
use shopy_routing_engine::ch_graph::{ContractionHierarchy, RoadGraph};
use shopy_routing_engine::cvrptw_solver::{solve_cvrptw_soc, RouteStop, SolverConfig};
use shopy_routing_engine::domain::{
    DeliveryOrder, EvOemType, EvRiderSpec, KesCents, MAX_EV_PAYLOAD_GRAMS, MAX_EV_VOLUME_ML,
    MICRO_ORDER_GATE_CENTS, MIN_RETURN_SOC, MTAA_WAVE_MAX_GEOFENCE_M, MTAA_WAVE_MIN_DROPS,
};
use shopy_routing_engine::ffi_simd;
use shopy_routing_engine::matching::{
    compute_cak_compliant_cost_matrix, hungarian_min_cost, match_orders_to_dukas_mcmf,
    DukaCandidateOffer, MatchingWeights, UnanchoredOrderDemand,
};
use std::time::Instant;
use uuid::Uuid;

/// Build a 13x13 = 169-node Zimmerman Ward street grid (~1.9 sq km) with realistic road distances & grades.
fn build_zimmerman_grid_graph() -> (RoadGraph, Vec<(f64, f64)>) {
    let rows = 13usize;
    let cols = 13usize;
    let mut coords = Vec::with_capacity(rows * cols);
    // Span ~1.38 km x 1.38 km around Zimmerman Ward (-1.2135, 36.8935)
    for r in 0..rows {
        for c in 0..cols {
            let lat = -1.2195 + (r as f64) * 0.0010;
            let lon = 36.8875 + (c as f64) * 0.0010;
            coords.push((lat, lon));
        }
    }
    let mut graph = RoadGraph::from_lat_lon(&coords).expect("UTM projection FFI");
    for r in 0..rows {
        for c in 0..cols {
            let u = r * cols + c;
            if c + 1 < cols {
                let v = r * cols + (c + 1);
                let dist = 115.0; // slight street tortuosity above ~111m
                let time = dist / 7.5; // ~27 km/h e-moto urban average
                graph.add_bidirectional_edge(u, v, dist, time, 0.01).unwrap();
            }
            if r + 1 < rows {
                let v = (r + 1) * cols + c;
                let dist = 115.0;
                let time = dist / 7.5;
                graph.add_bidirectional_edge(u, v, dist, time, 0.015).unwrap();
            }
        }
    }
    (graph, coords)
}

#[test]
fn test_simd_ffi_bridge_and_ch_astar_exactness() {
    let detected = ffi_simd::detect_isa();
    println!("Routing Engine active SIMD ISA: {}", ffi_simd::isa_name(detected));
    let origin = ffi_simd::zimmerman_ward_origin().expect("Zimmerman origin");
    assert!((origin.lat0_deg - (-1.2135)).abs() < 1e-12);

    let (graph, _) = build_zimmerman_grid_graph();
    let ch = ContractionHierarchy::build(&graph);

    // Compare Contraction Hierarchies + Bidirectional A* against naive Dijkstra across 100 pairs
    for i in 0..100usize {
        let s = (i * 17) % 169;
        let t = (i * 53 + 7) % 169;
        let ref_res = graph.dijkstra_reference(s, t).expect("connected path");
        let ch_res = ch.shortest_path(s, t).expect("CH path");
        assert!(
            (ref_res.0 - ch_res.distance_m).abs() < 1e-6,
            "CH mismatch s={} t={}: ref={} ch={}",
            s,
            t,
            ref_res.0,
            ch_res.distance_m
        );
    }
}

#[test]
fn test_hungarian_mcmf_and_cak_rrp_invariance() {
    // Known 3x3 Hungarian test: optimal = (0->1:1, 1->0:2, 2->2:3) => sum = 6
    let mat = vec![10, 1, 9, 2, 10, 8, 9, 8, 3];
    let (assign, cost) = hungarian_min_cost(&mat, 3, 3).unwrap();
    assert_eq!(assign, vec![Some(1), Some(0), Some(2)]);
    assert_eq!(cost, 6);

    let orders = vec![
        UnanchoredOrderDemand {
            order_id: Uuid::new_v4(),
            consumer_lat_deg: -1.2130,
            consumer_lon_deg: 36.8930,
            base_rider_insertion_m: 200.0,
        },
        UnanchoredOrderDemand {
            order_id: Uuid::new_v4(),
            consumer_lat_deg: -1.2140,
            consumer_lon_deg: 36.8940,
            base_rider_insertion_m: 250.0,
        },
    ];
    let dukas_base = vec![
        DukaCandidateOffer {
            duka_id: Uuid::new_v4(),
            duka_node: 10,
            lat_deg: -1.2131,
            lon_deg: 36.8931,
            fulfillment_sla_score: 950,
            min_fifo_days_to_expiry: 4,
            merchant_basket_cents: 19_000,
            non_binding_rrp_cents: 20_000,
            available_slots: 1, // Capacity 1 forces second order to Duka 2 via MCMF
        },
        DukaCandidateOffer {
            duka_id: Uuid::new_v4(),
            duka_node: 20,
            lat_deg: -1.2141,
            lon_deg: 36.8941,
            fulfillment_sla_score: 900,
            min_fifo_days_to_expiry: 15,
            merchant_basket_cents: 19_500,
            non_binding_rrp_cents: 20_000,
            available_slots: 2,
        },
    ];
    let mut dukas_mutated_rrp = dukas_base.clone();
    dukas_mutated_rrp[0].non_binding_rrp_cents = 30_000; // +50% RRP
    dukas_mutated_rrp[1].non_binding_rrp_cents = 10_000; // -50% RRP

    let ins = vec![120.0, 450.0, 420.0, 110.0];
    let weights = MatchingWeights::default();

    let c1 = compute_cak_compliant_cost_matrix(&orders, &dukas_base, &ins, &weights).unwrap();
    let c2 = compute_cak_compliant_cost_matrix(&orders, &dukas_mutated_rrp, &ins, &weights).unwrap();
    assert_eq!(c1, c2, "CAK Sec 21(4): cost matrix must be bit-identical regardless of RRP");

    let (m1, tc1) = match_orders_to_dukas_mcmf(&orders, &dukas_base, &ins, &weights).unwrap();
    let (m2, tc2) = match_orders_to_dukas_mcmf(&orders, &dukas_mutated_rrp, &ins, &weights).unwrap();
    assert_eq!(m1, vec![Some(0), Some(1)]);
    assert_eq!(m1, m2);
    assert_eq!(tc1, tc2);
}

#[test]
fn test_hard_anti_subsidy_micro_order_gate() {
    let (graph, coords) = build_zimmerman_grid_graph();
    let ch = ContractionHierarchy::build(&graph);

    let riders = vec![EvRiderSpec {
        id: Uuid::new_v4(),
        oem_type: EvOemType::SpiroSwap,
        start_node: 84, // Center of Zimmerman
        initial_soc: 0.90,
        max_mass_grams: MAX_EV_PAYLOAD_GRAMS,
        max_volume_ml: MAX_EV_VOLUME_ML,
        min_return_soc: MIN_RETURN_SOC,
    }];

    // Case A: Only 2 sub-KES 250 orders (< 3 drops) -> MUST NEVER dispatch solo!
    let two_micro: Vec<DeliveryOrder> = [50usize, 51usize]
        .iter()
        .map(|&n| DeliveryOrder {
            id: Uuid::new_v4(),
            basket_cents: KesCents(15_000),
            pickup_node: 84,
            dropoff_node: n,
            dropoff_lat: coords[n].0,
            dropoff_lon: coords[n].1,
            mass_grams: 1_500,
            volume_ml: 2_000,
            window_start_sec: 0.0,
            window_end_sec: 1_800.0,
            service_dwell_sec: 120.0,
        })
        .collect();

    let sol_two = solve_cvrptw_soc(&ch, &two_micro, &riders, &[84], &SolverConfig::default()).unwrap();
    assert!(sol_two.routes.is_empty(), "2 sub-KES 250 orders must not dispatch");
    assert_eq!(sol_two.held_micro_orders.len(), 2);

    // Case B: 3 sub-KES 250 orders within < 1 km geofence -> MUST batch into 1 Mtaa Wave!
    let three_micro: Vec<DeliveryOrder> = [50usize, 51usize, 64usize]
        .iter()
        .map(|&n| DeliveryOrder {
            id: Uuid::new_v4(),
            basket_cents: KesCents(12_000),
            pickup_node: 84,
            dropoff_node: n,
            dropoff_lat: coords[n].0,
            dropoff_lon: coords[n].1,
            mass_grams: 1_500,
            volume_ml: 2_000,
            window_start_sec: 0.0,
            window_end_sec: 1_800.0,
            service_dwell_sec: 120.0,
        })
        .collect();

    let sol_three = solve_cvrptw_soc(&ch, &three_micro, &riders, &[84], &SolverConfig::default()).unwrap();
    assert!(sol_three.held_micro_orders.is_empty());
    assert_eq!(sol_three.routes.len(), 1);
    assert_eq!(sol_three.routes[0].metrics.drop_count, 3);
    assert!(sol_three.routes[0].metrics.geofence_diameter_m <= MTAA_WAVE_MAX_GEOFENCE_M);

    // Case C: 3 sub-KES 250 orders spread > 2 km apart (one far outside geofence) -> MUST hold
    let far_orders = vec![
        DeliveryOrder {
            id: Uuid::new_v4(),
            basket_cents: KesCents(10_000),
            pickup_node: 0,
            dropoff_node: 0,
            dropoff_lat: -1.2135,
            dropoff_lon: 36.8935,
            mass_grams: 1_000,
            volume_ml: 1_000,
            window_start_sec: 0.0,
            window_end_sec: 1_800.0,
            service_dwell_sec: 90.0,
        },
        DeliveryOrder {
            id: Uuid::new_v4(),
            basket_cents: KesCents(10_000),
            pickup_node: 1,
            dropoff_node: 1,
            dropoff_lat: -1.2400, // ~3 km south
            dropoff_lon: 36.8935,
            mass_grams: 1_000,
            volume_ml: 1_000,
            window_start_sec: 0.0,
            window_end_sec: 1_800.0,
            service_dwell_sec: 90.0,
        },
        DeliveryOrder {
            id: Uuid::new_v4(),
            basket_cents: KesCents(10_000),
            pickup_node: 2,
            dropoff_node: 2,
            dropoff_lat: -1.1850, // ~3 km north
            dropoff_lon: 36.8935,
            mass_grams: 1_000,
            volume_ml: 1_000,
            window_start_sec: 0.0,
            window_end_sec: 1_800.0,
            service_dwell_sec: 90.0,
        },
    ];
    let sol_far = solve_cvrptw_soc(&ch, &far_orders, &riders, &[84], &SolverConfig::default()).unwrap();
    assert!(sol_far.routes.is_empty());
    assert_eq!(sol_far.held_micro_orders.len(), 3);
}

#[test]
fn test_spiro_swap_station_insertion_and_roam_dual_reserve() {
    // Linear 3-node corridor with 10 km legs where Spiro rider starts at 0.25 SoC
    let coords = vec![
        (-1.2135, 36.8935), // 0: Hub & Spiro Swap Kiosk
        (-1.2135, 36.9834), // 1: ~10 km east
        (-1.2135, 37.0733), // 2: ~20 km east
    ];
    let mut graph = RoadGraph::from_lat_lon(&coords).unwrap();
    graph.add_bidirectional_edge(0, 1, 10_000.0, 900.0, 0.0).unwrap();
    graph.add_bidirectional_edge(1, 2, 10_000.0, 900.0, 0.0).unwrap();
    let ch = ContractionHierarchy::build(&graph);

    let spiro_low_soc = vec![EvRiderSpec {
        id: Uuid::new_v4(),
        oem_type: EvOemType::SpiroSwap, // 75 km range => 10 km consumes ~13.3% SoC
        start_node: 0,
        initial_soc: 0.28, // Cannot do 10 km + 18% return reserve (requires 0.133 + 0.133 + 0.18 = 0.446!) without swap!
        max_mass_grams: MAX_EV_PAYLOAD_GRAMS,
        max_volume_ml: MAX_EV_VOLUME_ML,
        min_return_soc: MIN_RETURN_SOC,
    }];

    let order = vec![DeliveryOrder {
        id: Uuid::new_v4(),
        basket_cents: KesCents(50_000),
        pickup_node: 0,
        dropoff_node: 1,
        dropoff_lat: coords[1].0,
        dropoff_lon: coords[1].1,
        mass_grams: 10_000,
        volume_ml: 10_000,
        window_start_sec: 0.0,
        window_end_sec: 1_800.0,
        service_dwell_sec: 60.0,
    }];

    let sol = solve_cvrptw_soc(&ch, &order, &spiro_low_soc, &[0], &SolverConfig::default()).unwrap();
    assert_eq!(sol.routes.len(), 1);
    assert!(
        sol.routes[0]
            .stops
            .iter()
            .any(|s| matches!(s, RouteStop::BatterySwap(0))),
        "Solver must insert Spiro swap kiosk when initial SoC violates 18% return reserve"
    );
    assert!(sol.routes[0].metrics.min_margin_soc >= 0.0);

    // Roam Dual off-swap zone: no swap kiosks passed, relies on 140 km dual battery
    let roam = vec![EvRiderSpec {
        id: Uuid::new_v4(),
        oem_type: EvOemType::RoamDual,
        start_node: 0,
        initial_soc: 0.70,
        max_mass_grams: MAX_EV_PAYLOAD_GRAMS,
        max_volume_ml: MAX_EV_VOLUME_ML,
        min_return_soc: MIN_RETURN_SOC,
    }];
    let sol_roam = solve_cvrptw_soc(&ch, &order, &roam, &[], &SolverConfig::default()).unwrap();
    assert_eq!(sol_roam.routes.len(), 1);
    assert!(sol_roam.routes[0].metrics.min_margin_soc >= 0.0);
}

#[test]
fn test_zimmerman_ward_150_dukas_20_riders_latency_benchmark() {
    let t_graph = Instant::now();
    let (graph, coords) = build_zimmerman_grid_graph();
    let ch = ContractionHierarchy::build(&graph);
    let ch_build_us = t_graph.elapsed().as_micros();

    // 20 EV riders (14 Spiro urban swap + 6 Roam Air dual-battery)
    let mut riders = Vec::with_capacity(20);
    for r in 0..20usize {
        riders.push(EvRiderSpec {
            id: Uuid::new_v4(),
            oem_type: if r < 14 { EvOemType::SpiroSwap } else { EvOemType::RoamDual },
            start_node: (r * 7) % 150,
            initial_soc: 0.85,
            max_mass_grams: MAX_EV_PAYLOAD_GRAMS,
            max_volume_ml: MAX_EV_VOLUME_ML,
            min_return_soc: MIN_RETURN_SOC,
        });
    }

    // 75 peak-wave orders across 150 duka nodes (mix of sub-KES 250 micro-orders & express baskets)
    let mut orders = Vec::with_capacity(75);
    for i in 0..75usize {
        let pickup = (i * 2) % 150;
        let dropoff = (pickup + 1 + (i % 5)) % 169;
        let basket = if i % 2 == 0 { 16_000 } else { 42_000 };
        orders.push(DeliveryOrder {
            id: Uuid::new_v4(),
            basket_cents: KesCents(basket),
            pickup_node: pickup,
            dropoff_node: dropoff,
            dropoff_lat: coords[dropoff].0,
            dropoff_lon: coords[dropoff].1,
            mass_grams: 2_500,
            volume_ml: 3_000,
            window_start_sec: 0.0,
            window_end_sec: 1_800.0,
            service_dwell_sec: 90.0,
        });
    }

    let swap_nodes = vec![20usize, 84usize, 148usize];
    let cfg = SolverConfig {
        pt_iterations: 150,
        ..SolverConfig::default()
    };

    let sol = solve_cvrptw_soc(&ch, &orders, &riders, &swap_nodes, &cfg).unwrap();
    println!(
        "Zimmerman 150-duka/20-rider benchmark: CH_build={}us, PT+Tabu_solve={}us, routes={}, held_micro={}, unassigned={}, dist_m={:.1}, dead_km={:.3}",
        ch_build_us,
        sol.solve_time_us,
        sol.routes.len(),
        sol.held_micro_orders.len(),
        sol.unassigned_orders.len(),
        sol.total_dist_m,
        sol.total_dead_km
    );

    assert!(!sol.routes.is_empty());
    for route in &sol.routes {
        if route.metrics.has_micro_order {
            assert!(route.metrics.drop_count >= MTAA_WAVE_MIN_DROPS);
            assert!(route.metrics.geofence_diameter_m <= MTAA_WAVE_MAX_GEOFENCE_M);
        }
        assert!(route.metrics.peak_mass_grams <= MAX_EV_PAYLOAD_GRAMS);
        assert!(route.metrics.peak_volume_ml <= MAX_EV_VOLUME_ML);
        assert!(route.metrics.min_margin_soc >= 0.0);
        assert!(route.metrics.final_soc >= MIN_RETURN_SOC);
    }
}

proptest! {
    #![proptest_config(ProptestConfig::with_cases(128))]

    #[test]
    fn prop_cvrptw_soc_invariants_never_violated(
        specs in prop::collection::vec(
            (5_000i64..=80_000i64, 0usize..169usize, 0usize..169usize, 500u32..=45_000u32, 500u32..=15_000u32),
            1..18
        ),
        soc_pct in 45u32..=100u32,
        use_roam in any::<bool>(),
    ) {
        let (graph, coords) = build_zimmerman_grid_graph();
        let ch = ContractionHierarchy::build(&graph);

        let riders = vec![
            EvRiderSpec {
                id: Uuid::new_v4(),
                oem_type: if use_roam { EvOemType::RoamDual } else { EvOemType::SpiroSwap },
                start_node: 84,
                initial_soc: (soc_pct as f64) / 100.0,
                max_mass_grams: MAX_EV_PAYLOAD_GRAMS,
                max_volume_ml: MAX_EV_VOLUME_ML,
                min_return_soc: MIN_RETURN_SOC,
            },
            EvRiderSpec {
                id: Uuid::new_v4(),
                oem_type: EvOemType::SpiroSwap,
                start_node: 42,
                initial_soc: 0.85,
                max_mass_grams: MAX_EV_PAYLOAD_GRAMS,
                max_volume_ml: MAX_EV_VOLUME_ML,
                min_return_soc: MIN_RETURN_SOC,
            },
        ];

        let orders: Vec<DeliveryOrder> = specs
            .into_iter()
            .map(|(cents, p, d, mass, vol)| DeliveryOrder {
                id: Uuid::new_v4(),
                basket_cents: KesCents(cents),
                pickup_node: p,
                dropoff_node: d,
                dropoff_lat: coords[d].0,
                dropoff_lon: coords[d].1,
                mass_grams: mass,
                volume_ml: vol,
                window_start_sec: 0.0,
                window_end_sec: 1_800.0,
                service_dwell_sec: 60.0,
            })
            .collect();

        let cfg = SolverConfig {
            pt_iterations: 40,
            ..SolverConfig::default()
        };
        let sol = solve_cvrptw_soc(&ch, &orders, &riders, &[42, 84], &cfg).unwrap();

        for route in &sol.routes {
            if route.metrics.has_micro_order {
                prop_assert!(route.metrics.drop_count >= MTAA_WAVE_MIN_DROPS);
                prop_assert!(route.metrics.geofence_diameter_m <= MTAA_WAVE_MAX_GEOFENCE_M);
            }
            prop_assert!(route.metrics.peak_mass_grams <= MAX_EV_PAYLOAD_GRAMS);
            prop_assert!(route.metrics.peak_volume_ml <= MAX_EV_VOLUME_ML);
            prop_assert!(route.metrics.min_margin_soc >= 0.0);
            prop_assert!(route.metrics.final_soc >= MIN_RETURN_SOC);
        }

        // Verify no dispatched route contains a single sub-KES 250 order below 3 drops
        let micro_count: usize = orders.iter().filter(|o| o.basket_cents.0 < MICRO_ORDER_GATE_CENTS).count();
        if micro_count < 3 {
            for route in &sol.routes {
                prop_assert!(!route.metrics.has_micro_order);
            }
        }
    }
}
