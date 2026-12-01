# ADR-001: Polyglot Systems Architecture and Runtime Layering

- **Status:** Accepted
- **Date:** 2026-12-01
- **Authors:** Project SHOPY Principal Engineering & Strategy Council
- **Scope:** All core compute, ledger, routing, gateway integration, database, ML, and UI layers of Project SHOPY.

---

## 1. Context and Empirical Constraints

Project SHOPY is an asset-light, AI-native B2B2C retail and supply-chain operating system digitizing informal neighborhood shops (*dukas*) in Kenya, anchored on a high-density pilot in **Zimmerman Ward, Nairobi** ($1.9\text{ km}^2$, $49,533$ population, $\approx 15,770$ households, $150$ target *dukas*, and $18\text{–}20$ electric-vehicle (EV) riders).

### 1.1 Empirical Lessons from Kenyan Retail-Tech Precedents
Two structural failures inform every architectural boundary in SHOPY:
1. **Twiga Foods / GT Flow Ltd (Administration, August 2026)** and **Copia Kenya (Liquidation, September 2026)** demonstrated that centralized owned-warehousing, heavy-truck fixed overhead, and unbatched sub-economic doorstep delivery subsidies destroy unit economics in informal Kenyan retail.
2. **SHOPY Counter-Architecture:**
   - **Zero owned centralized inventory:** Inventory remains at Producer/Authorized Distributor depots or inside existing *duka* shelves acting as compensated micro-fulfillment nodes.
   - **Hard Anti-Subsidy Micro-Order Gate:** Solo unbatched express delivery for any B2C basket $< \text{KES } 250.00$ ($25,000$ integer cents) is algorithmically disabled and routed exclusively into **Mtaa Wave** 30-minute compound estate loops ($\ge 3$ drops within a $1\text{–}2\text{ km}$ geofence).
   - **Dual Hardware Tier Resilience:**
     - **SHOPY Lite:** BYOD Android phone/entry smartphone, 2D wireless barcode scanner, optional 58mm Bluetooth thermal printer, $20,000\text{ mAh}$ power bank.
     - **SHOPY Pro Anchor Node:** Handheld Android SmartPOS with integrated 58mm thermal printer, 2D scanner, ONVIF/RTSP Wi-Fi edge IP camera, and $12\text{V}$ Mini-UPS surviving $8\text{–}12\text{ hour}$ KPLC power blackouts.

### 1.2 Six Immutable Business and Legal Invariants
1. **CAK Section 21(4) Antitrust Compliance:** Architectural Chinese Wall isolating merchant prices; all producer price guidance labeled `"Non-Binding Recommended Retail Price (RRP)"` with zero ranking/credit penalties.
2. **Hard Anti-Subsidy Micro-Order Gate:** Sub-KES 250.00 B2C baskets restricted to Mtaa Wave compound batching.
3. **Closed-Loop Inventory Credit (CBK NDTCP / Business Laws Amendment Act, 2024):** Zero cash disbursement; 100% direct settlement to verified producer B2B accounts, capped at $40\text{–}50\%$ of verified 14-day POS COGS turnover, repaid via $12\text{–}15\%$ Daraja split sweeps + 9:00 PM EAT M-PESA Ratiba standing orders.
4. **Informal Retail Empathy:** Parent-Child bulk deconsolidation (*kadogo* sales at KES 10, 20, 50), Digital *Deni* tab ledger, and $<50\text{ ms}$ offline POS scan response.
5. **ODPC Data Protection Act (2019) & 2025/2026 Guidelines:** Kenyan data residency, Section 35 TreeSHAP explainability + 24-hour HITL review, zero contact scraping, and Nov 2025 Recorded Media Rules (on-edge CCTV, no biometrics, encrypted 10-second clips, 14–30 day microSD purge).
6. **Tripartite Chain-of-Custody Escrow:** Exact 64-bit integer-cent (`i64`) double-entry escrow locked until dual QR handshake (B2B) or 4-digit OTP + photo proof (B2C).

---

## 2. Decision: Five-Layer Polyglot Stack

No single language satisfies bare-metal SIMD spatial throughput, on-edge quantized computer vision under 12V UPS thermal budgets, mathematically zero-loss financial ledgers, high-concurrency telecom/fintech I/O, and offline-first POS web UX simultaneously. Project SHOPY therefore adopts a **strictly layered polyglot stack** communicating over explicit C ABIs, Protobuf/gRPC over mTLS 1.3, and Kafka/Redpanda event streams.

```text
+-----------------------------------------------------------------------------------+
| LAYER 5: Enterprise Web & Offline PWA Portals (TypeScript / Next.js / Tailwind)   |
|   apps/duka_pos_pwa (SQLite/IndexedDB) | producer_console | consumer | control    |
+-----------------------------------------+-----------------------------------------+
                                          | HTTPS / mTLS / gRPC-Web / WebSockets
+-----------------------------------------v-----------------------------------------+
| LAYER 2b: Telecom, Fintech & Tax Gateways (Go + Kafka/Redpanda)                   |
|   services/gateway_integrations: Daraja, KRA eTIMS, Africa's Talking, WhatsApp    |
+-----------------------------------------+-----------------------------------------+
                                          | gRPC (Protobuf) + mTLS 1.3 + Ed25519 PASETO
+-----------------------------------------v-----------------------------------------+
| LAYER 2a: Core Transactional & Optimization Engines (Rust)                        |
|   services/ledger_escrow (i64-cent ACIDS) | services/routing_engine (CVRPTW-SoC)  |
+-------------------+---------------------------------------------+-----------------+
                    | Static/Dynamic C ABI (extern "C")           | SQL / PostGIS /
                    | & Android JNI (Edge)                        | Timescale / Redis
+-------------------v-------------------------+   +---------------v-----------------+
| LAYER 1: Bare-Metal & Edge Core (C17/C++23) |   | LAYER 3: Data Plane             |
|   core/simd_math (AVX2 / ARM64 NEON)        |   |   PostgreSQL 17 + PostGIS       |
|   core/crypto_vault (libsodium / OpenSSL)   |   |   TimescaleDB + pgvector + RLS  |
|   core/edge_cv (ONNX Runtime INT8 + GPIO)   |   |   Redis (Namespaced Cache)      |
+---------------------------------------------+   +---------------------------------+
                                                                  ^
                                                                  | Batch / Async Scoring
                                                  +---------------+-----------------+
                                                  | LAYER 4: AI / ML (Python)       |
                                                  |   LightGBM + Croston/SBA        |
                                                  |   Monotonic GBDT + TreeSHAP     |
                                                  +---------------------------------+
```

### 2.1 Layer 1 — Bare-Metal Edge, SIMD Kernels, and Cryptographic Core (`C17`, `C++23`, `AVX2` / `NEON`)
- **`/core/simd_math/` (`C++23` + Intrinsics):**
  - **Why:** Computing $N \times M$ geodesic and planar distance matrices for 150 *dukas*, $\sim 700$ daily orders, and $20$ EV riders inside a Parallel Tempering + Tabu Search loop requires millions of distance evaluations per second. Zero-heap-allocation, `alignas(64)` structure-of-arrays (SoA) kernels using `x86_64` AVX2 (`_mm256_*`) on backend servers and `ARM64` NEON (`v*_f64`/`v*_f32`) on Android SmartPOS nodes eliminate GC pauses and cache-line splits.
- **`/core/edge_cv/` (`C++23` + ONNX Runtime INT8):**
  - **Why:** SHOPY Pro Anchor Nodes run on fanless ARM/Android hardware over 8–12 hour UPS power. Python/PyTorch is too heavy and memory-unpredictable. A native C++23 daemon ingesting RTSP H.264 frames, listening to hardware GPIO/serial till-drawer signals, running INT8-quantized YOLOv8-nano/MobileNet via ONNX Runtime, and encrypting flagged 10-second clips in RAM before microSD write keeps CPU/thermal footprint minimal and enforces ODPC Nov 2025 compliance by construction.
- **`/core/crypto_vault/` (`C17` + `libsodium` / `OpenSSL 3`):**
  - **Why:** Shared cryptographic source of truth across both Rust backend services (via FFI) and Android SmartPOS offline terminals (via JNI). Provides deterministic Ed25519 manifest signing, AES-256-GCM / ChaCha20-Poly1305 AEAD, Argon2id key derivation, and SHA-256 append-only Merkle chain primitives under a strict `extern "C"` ABI with zero dynamic allocation in hot paths.

### 2.2 Layer 2 — High-Throughput Core Engines and Gateways (`Rust` and `Go`)
- **`/services/ledger_escrow/` (`Rust`):**
  - **Why:** Double-entry escrow requires compile-time memory safety, absence of null-pointer/data-race UB, and strict `i64` checked arithmetic (`checked_add`, `checked_sub`, `checked_mul`, `i128` intermediates for proportional splits) so overflows panic or fail cleanly rather than wrapping silently. Rust's strong type system prevents currency-unit confusion (`Cents(i64)` newtype; zero `f32`/`f64` permitted in monetary types).
- **`/services/routing_engine/` (`Rust`):**
  - **Why:** Contraction Hierarchies + $A^*$ shortest-path queries, Kuhn-Munkres bipartite matching, and multi-threaded Parallel Tempering + Tabu Search share read-only road graphs lock-free via `Arc` without stop-the-world GC spikes, linking directly to `/core/simd_math/` via zero-copy `extern "C"` slices.
- **`/services/gateway_integrations/` (`Go` + `Kafka`/`Redpanda`):**
  - **Why:** Safaricom Daraja (STK Push, Buy Goods, B2B, Ratiba), KRA eTIMS, Africa's Talking USSD/SMS, and WhatsApp Business Cloud API are I/O-bound HTTP/JSON/XML protocols characterized by variable telecom latency, webhook retries, and rate limits. Go's goroutines, standard-library `net/http` TLS/HTTP2 tuning, context deadlines, and mature Kafka/Redpanda clients deliver optimal developer velocity and operational simplicity for external adapters.

### 2.3 Layer 3 — Transactional, Spatial, and Time-Series DBMS (`PostgreSQL 17`, `PostGIS`, `TimescaleDB`, `pgvector`, `Redis`)
- **Why PostgreSQL 17 Unified Engine:**
  - `SERIALIZABLE` / `REPEATABLE READ` ACID guarantees for double-entry postings.
  - Native **Row-Level Security (RLS)** enforces the CAK Section 21(4) Chinese Wall directly at the database kernel boundary (`SET LOCAL app.current_retailer_id = ...`), providing defense-in-depth even if an application query omits a `WHERE` predicate.
  - **PostGIS** (`GEOGRAPHY(Point, 4326)`) handles Zimmerman Ward polygons, *duka* coordinates, Plus Code centroids, and road graph topology.
  - **TimescaleDB** compresses and partitions high-frequency `ev_telemetry_logs` (GPS, SoC %, payload kg, OEM type).
  - **pgvector** stores consumer preference embeddings strictly gated by unbundled ODPC opt-in consent.
  - **Redis** caches ephemeral session state, USSD state machines, and strictly tenant-prefixed read-through caches (never cross-merchant price aggregates).

### 2.4 Layer 4 — AI/ML Pipeline (`Python` + `LightGBM` + `TreeSHAP` + `ONNX`)
- **Why:** LightGBM, Croston/SBA intermittent demand models, monotonic Gradient Boosted Scorecards, and exact `TreeSHAP` (`shap.TreeExplainer`) rely on battle-tested Python scientific libraries (`numpy`, `scipy`, `lightgbm`, `shap`, `onnxruntime`). Training and batch scoring run asynchronously in isolated Python workers; low-latency edge CV inference executes via exported INT8 ONNX models inside Layer 1 C++23.

### 2.5 Layer 5 — Enterprise Web Applications & Offline-First PWA (`TypeScript`, `Next.js`, `Tailwind CSS`)
- **Why:** Four role-specific portals (`duka_pos_pwa`, `producer_console`, `consumer_portal`, `ward_control_tower`) share a strict design-token library (`/packages/ui_kit/`) enforcing the institutional palette:
  - Canvas: Alabaster (`#F8FAFC`), Surface (`#FFFFFF`)
  - Structural Chrome: Slate Navy (`#0F172A`)
  - Primary Action: Cobalt (`#1E3A8A`, hover `#1D4ED8`)
  - Semantic Status: Kenyan Emerald (`#047857`), Warm Ochre (`#B45309`), Crimson (`#B91C1C`)
  - Strict accessibility & ergonomics: $\ge 4.5:1$ WCAG AA contrast, `font-variant-numeric: tabular-nums` on all KES displays, $\ge 48\text{px}$ *kadogo* touch keys, bilingual EN/SW toggle, local SQLite/IndexedDB outbox achieving $<50\text{ ms}$ POS scan latency during cellular outages, and zero blinking/pulsing or AI gimmick elements.

---

## 3. Cross-Language Interface Contracts & Security Boundaries

| Boundary | Transport / ABI | Serialization | Authentication & Integrity |
|---|---|---|---|
| `Rust` <-> `C17/C++23` (`simd_math`, `crypto_vault`) | Static/dynamic C ABI (`extern "C"`) | `#[repr(C)]`, `alignas(64)` POD structs & raw pointers + lengths | In-process; verified via ASan, Valgrind & `cbindgen`/manual header tests |
| `Android SmartPOS` <-> `crypto_vault` | Android JNI -> `extern "C"` | Byte buffers (`jbyteArray`) | Hardware-backed Android Keystore attestation + Ed25519 manifest signatures |
| `Go Gateways` <-> `Rust Core` | gRPC over HTTP/2 | Protobuf v3 (`/packages/contracts/`) | **mTLS 1.3** + short-lived Ed25519 PASETO service tokens |
| `Go Gateways` <-> `Event Bus` | Kafka / Redpanda | Protobuf + Schema Registry + Idempotency Key header | SASL/mTLS + Dead-Letter Queue (DLQ) for poison/reconcile events |
| `Web/PWA Portals` <-> `API Edge` | HTTPS (TLS 1.3) / WSS | JSON (exact integer cents as `string` or `int64` safe-int) | Short-lived PASETO/JWT + Device Attestation + Idempotency-Key header |

### 3.1 Monetary Representation Rule Across All Languages
All monetary values represent **integer hundredths of Kenyan Shillings (KES cents)** (`KES 250.00 = 25000`):
- **C17 / C++23:** `int64_t`
- **Rust:** `#[repr(transparent)] pub struct KesCents(i64);` (with `i128` for intermediate multiplications)
- **Go:** `int64` (never `float64` in money structs)
- **PostgreSQL:** `BIGINT` (`CHECK` constraints enforcing domain signs and zero-sum balances)
- **TypeScript / JSON:** `number` (safe integer up to $9 \times 10^{13}$ KES cents) or `string`-encoded `int64` over wire contracts, formatted strictly with integer division/modulo (`Math.trunc` / `BigInt`) and `tabular-nums`.

---

## 4. Alternatives Considered and Rejected

1. **Monolithic Node.js / TypeScript Backend:** Rejected due to floating-point `Number` precision hazards in financial accounting, single-threaded event-loop blocking during CVRPTW-SoC optimization, and inability to run deterministic AVX2/NEON SIMD or INT8 RTSP edge CV.
2. **All-Go Backend (including Routing & Ledger):** Rejected because Rust's ownership model, `checked_*` integer types, `i128` native math, zero-GC latency, and zero-overhead C FFI are superior for both lock-free combinatorial routing and formally tested double-entry ledgers.
3. **Cloud-Streamed CCTV for Pro Anchor Dukas:** Rejected because continuous RTSP upload violates the November 2025 ODPC Recorded Media Rules, saturates Kenyan 4G/LTE uplinks, and drains 12V Mini-UPS batteries during KPLC blackouts.

---

## 5. Consequences & Verification Gates
- **Build & CI Complexity:** Requires CMake + Ninja (C/C++), Cargo (Rust), Go toolchain, PostgreSQL 17 + pgTAP, Python 3.11+, and Node/TypeScript. Mitigated by strict phase gating (Phases 2–8) and containerized reproducible builds in `/infra/docker/`.
- **FFI Safety Obligation:** Every C ABI boundary must be covered by GoogleTest + AddressSanitizer + Valgrind leak checks (Phase 2) before Rust FFI integration (Phase 4).
