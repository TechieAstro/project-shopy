# Project SHOPY — Zimmerman Ward Phase 8 Pilot Simulation & Cross-Language Audit Report

- **Generated:** 2026-12-01 (Zimmerman Ward Seed `0x2026_1201_5448`)
- **Simulation Scope:** 150 mapped *dukas*, 700 B2C orders/24h, 20 EV riders (14 Spiro Swap + 6 Roam Air Dual-Battery), 30 B2B restock settlement cycles
- **Reference Display FX:** `1 USD = 129.00 KES` (all financial storage and ledger computations executed strictly in signed 64-bit integer KES cents)
- **Overall Go / No-Go Verdict:** **GO (100% Hypotheses & Invariants Passed)**

---

## 1. Go / No-Go Pilot Hypothesis Scorecard (H1–H5)

| Hypothesis | Target Threshold | Observed Result | Status |
|---|---|---|---|
| **H1 (Price & Margin)** | ≥ 10.0% basket compression vs. control; ≥ 15.0% *duka* gross margin | **11.53%** compression; **18.50%** *duka* gross margin | **PASS** |
| **H2 (Onboarding & Retention)** | ≥ 60.0% onboarding; ≥ 75.0% 60-day daily POS retention | **66.67%** (160/240); **86.88%** 60d retention | **PASS** |
| **H3 (Mtaa Wave Micro-Orders)** | ≥ 2.8 drops/loop; ≥ +KES 3.00 contribution margin (< KES 250) | **9.33 drops/loop**; **KES 9.17 (USD 0.07)** per order | **PASS** |
| **H4 (Closed-Loop Credit)** | ≥ 97.5% on-time repayment (PAR30 < 2.5%) | **100.00%** on-time (**0.00%** PAR30) across 104 loans | **PASS** |
| **H5 (Pro Anchor Shrinkage)** | ≥ 40.0% reduction in unexplained shrinkage variance | **67.22%** variance reduction (v0=0.6797, v1=0.2228) | **PASS** |

---

## 2. Sub-KES 250 Mtaa Wave Unit Economics & Basket Comparison (KES & USD)

| Metric | Amount (KES) | Amount (USD @ 129) | Notes |
|---|---|---|---|
| **Control Duka Avg. Basket** | KES 315.66 | USD 2.45 | Unbatched neighborhood dispersion benchmark |
| **SHOPY Avg. Basket (700 orders)** | KES 279.28 | USD 2.16 | Across 150 Zimmerman Ward *dukas* |
| **Sub-KES 250 Avg. Basket (420 orders)** | KES 167.19 | USD 1.30 | Pooled strictly via Mtaa Wave ≥ 3 drops |
| **(+) Consumer Pooled Delivery Fee** | +KES 15.00 | +USD 0.12 | Flat Mtaa Wave 30-min pooled fee |
| **(+) Platform Commission (1.5%)** | +KES 2.50 | +USD 0.02 | 150 bps platform take |
| **(-) Shared EV Rider Loop Cost** | -KES 7.13 | -USD 0.06 | Physics-derived from EV road distance @ KES 15/km |
| **(-) M-PESA Settlement Processing** | -KES 1.20 | -USD 0.01 | Amortized Daraja T+0 fee |
| **Net Contribution Margin / Order** | **+KES 9.17** | **+USD 0.07** | Meets H3 ≥ +KES 3.00 mandate |
| **24h Settled Escrow Volume** | KES 195,496.86 | USD 1515.48 | 1443 Merkle-signed journals |

---

## 3. Native Engine Latency & EV Fleet Physical Telemetry

### 3.1 Routing & Ledger Microsecond Latency Percentiles (`--release`)

| Engine Component | Samples | p50 (µs) | p95 (µs) | p99 (µs) | Max (µs) | Backing Kernel |
|---|---|---|---|---|---|---|
| **CVRPTW-SoC Wave Batch Optimizer** | 25 | 6042 µs | 6710 µs | 6762 µs | 7354 µs | Rust + C++23 `simd_math` FFI |
| **Double-Entry Escrow + Merkle Sign** | 1400 | 25 µs | 40 µs | 57 µs | 213 µs | Rust + C17 `crypto_vault` FFI |

### 3.2 Physical EV Envelope Invariants
- **Peak Observed EV Payload:** `36,288 g` (Cap: `230,000 g` / `230 kg`)
- **Peak Observed EV Volume:** `19,048 mL` (Cap: `70,000 mL` / `70 L`)
- **Minimum Observed Final Battery SoC:** `77.93%` (Hard Reserve Floor: `>= 18.00%`)

---

## 4. Chaos Engineering & Regulatory Invariant Verification

| Chaos / Regulatory Check | Observed Proof | Outcome |
|---|---|---|
| **Double-Entry Zero-Sum Conservation** | Global trial balance across 1443 journals = `0 cents` | **VERIFIED** |
| **C17 Ed25519ph + SHA-256 Merkle Integrity** | Full audit chain verification returned `True` (including 56 KPLC blackout offline events replayed) | **VERIFIED** |
| **Duplicate M-PESA Callback Idempotency** | 50 replayed Daraja STK webhooks returned identical journal receipts | **VERIFIED** |
| **Sub-KES 250 Anti-Subsidy Gate** | Solo routing held `True`; escrow unbatched reject `True` | **VERIFIED** |
| **30-Min Dispute Reversal & Expiry Gate** | 12 within-window reversals executed; post-30m dispute rejected `True` | **VERIFIED** |
| **CBK Closed-Loop Cash Loan Block** | Attempted non-producer credit disbursement rejected `True` | **VERIFIED** |
| **CAK Sec 21(4) RRP & PG17 RLS Wall** | Hungarian/MCMF cost invariant under ±45% RRP shift: `True`; PG17 cross-duka SQL rows: `0` | **VERIFIED** |
| **ODPC Sec 35 TreeSHAP & 24h HITL Queue** | Max TreeSHAP log-odds error `4.88e-15`; `46` borderline/adverse apps queued to 24h HITL | **VERIFIED** |
| **ODPC Nov 2025 Edge CCTV Compliance** | INT8 ONNX MAE `0.006719`; 14-day purge preserved dispute clip (`True`); zero facial recognition | **VERIFIED** |

---

## 5. Cross-Language Regression & Memory Safety Suite Results

All polyglot subsystems ran and passed cleanly on 2026-12-01 (`exit code 0`):

| Subsystem Test Suite | Result | Duration |
|---|---|---|
| C17 crypto_vault (ASan/UBSan CTest) | PASS | 0.22 s |
| C17 crypto_vault (Valgrind Memcheck) | PASS | 0.21 s |
| C++23 simd_math (ASan/UBSan CTest) | PASS | 0.04 s |
| C++23 simd_math (Valgrind Memcheck) | PASS | 0.02 s |
| C++23 edge_cv (ASan/UBSan CTest) | PASS | 0.44 s |
| C++23 edge_cv (Valgrind Memcheck) | PASS | 0.20 s |
| Rust ledger_escrow (cargo test --release) | PASS | 1.41 s |
| Rust routing_engine (cargo test --release) | PASS | 0.38 s |
| Go gateway_integrations (go test -race) | PASS | 0.36 s |
| Python ml (pytest Phase 6) | PASS | 4.14 s |
| TS @shopy/ui-kit (vitest) | PASS | 1.04 s |
| TS Portal 1 duka_pos_pwa (vitest) | PASS | 2.30 s |
| TS Portal 2 ward_control_tower (vitest) | PASS | 1.88 s |
| TS Portal 3 producer_console (vitest) | PASS | 1.92 s |
| TS Portal 4 consumer_portal (vitest) | PASS | 2.44 s |
| PostgreSQL 17 Schema/RLS/Kadogo & Escrow Tests | PASS | 0.56 s |
