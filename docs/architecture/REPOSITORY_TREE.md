# Project SHOPY — Full Repository Directory Tree

This document records the authoritative monorepo directory structure for **Project SHOPY** (Kenya B2B2C Retail & Supply Chain Operating System) and maps each subsystem to its SDLC phase, primary language/runtime, and architectural layer.

## Directory Layout

```text
project-shopy/
├── AGENTS.md                                   # Standing workspace & engineering invariants
├── docs/
│   ├── PROJECT_SHOPY_MASTER_SPEC.md            # Master system engineering & implementation directive
│   └── architecture/                           # Phase 1: Formal ADRs, Threat Model, Compliance, Math & ERDs
│       ├── REPOSITORY_TREE.md                  # This file: canonical directory layout & phase map
│       ├── ADR-001-polyglot-stack.md           # Polyglot systems architecture & FFI/RPC boundaries
│       ├── STRIDE-threat-model.md              # End-to-end STRIDE threat model & attack mitigations
│       ├── COMPLIANCE-odpc-dpia.md             # ODPC DPA (2019), Sec 35 XAI & Nov 2025 CCTV rules
│       ├── COMPLIANCE-cak-section-21-4.md      # Competition Act Cap. 504 Sec 21(4) Chinese Wall spec
│       ├── MATH-cvrptw-soc.md                  # Formal CVRPTW-SoC, Anti-Subsidy Gate & Matching proofs
│       ├── MATH-double-entry-escrow.md         # Formal integer-cent double-entry & escrow state proofs
│       └── ERD-core-data-model.md              # Normalized PostgreSQL 17 / PostGIS / TimescaleDB ERDs
│
├── core/                                       # Layer 1 / Phase 2: Bare-Metal Edge, SIMD & Crypto (C17/C++23/ASM)
│   ├── simd_math/                              # Cache-aligned (alignas(64)) spatial/vector kernels (AVX2 & NEON)
│   │   ├── include/                            # Public C17 ABI headers (extern "C") for Rust FFI & JNI
│   │   ├── src/                                # x86_64 AVX2, ARM64 NEON, and scalar fallback implementations
│   │   ├── tests/                              # GoogleTest determinism & ASan/Valgrind verification suites
│   │   └── benchmarks/                         # Nanosecond micro-benchmarks (distance matrix & planar projections)
│   ├── edge_cv/                                # Pro Anchor on-edge RTSP + till-GPIO anomaly daemon (ONNX INT8)
│   │   ├── include/                            # C/C++ interfaces for inference, GPIO/serial trigger & clip vault
│   │   ├── src/                                # RTSP ingest, YOLOv8-nano/MobileNet INT8, in-memory clip encryption
│   │   ├── models/                             # Quantized INT8 ONNX model artifacts & calibration manifests
│   │   └── tests/                              # Offline ring-buffer, zero-biometric & purge verification tests
│   └── crypto_vault/                           # Deterministic Ed25519, AES-256-GCM, ChaCha20, Argon2id & Merkle tree
│       ├── include/                            # Clean C17 ABI (extern "C") exposed to Rust FFI & Android JNI
│       ├── src/                                # libsodium/OpenSSL cryptographic primitives & append-only Merkle log
│       ├── tests/                              # Cryptographic KATs, Merkle tamper proofs, ASan/Valgrind suites
│       └── fuzz/                               # libFuzzer harnesses for manifest parsing & Merkle verification
│
├── services/                                   # Layer 2 / Phases 4–5: High-Throughput Core Engines & Gateways
│   ├── routing_engine/                         # Phase 4 (Rust): Lock-free CVRPTW-SoC, CH+A*, Hungarian & Mtaa Wave
│   │   ├── src/                                # FFI bridge to simd_math, CH graph, Parallel Tempering + Tabu Search
│   │   ├── tests/                              # proptest invariants (sub-KES 250 gate, <=230kg, <=70L, >=18% SoC)
│   │   └── benches/                            # Criterion latency benchmarks for Zimmerman Ward peak load
│   ├── ledger_escrow/                          # Phase 4 (Rust): Strictly serializable i64-cent double-entry escrow
│   │   ├── src/                                # FFI bridge to crypto_vault, atomic journal postings, split sweeps
│   │   └── tests/                              # proptest zero-sum conservation, idempotency & state-machine proofs
│   └── gateway_integrations/                   # Phase 5 (Go): External telecom/fintech/tax adapters over Kafka/Redpanda
│       ├── cmd/                                # Service entrypoints & mTLS 1.3 gRPC/REST server bootstrap
│       ├── internal/
│       │   ├── daraja/                         # Safaricom Daraja STK Push, Buy Goods, B2B, M-PESA Ratiba
│       │   ├── etims/                          # KRA eTIMS invoice signing & 1.5% Turnover Tax provisioning hooks
│       │   ├── africastalking/                 # Africa's Talking USSD session state machine & SMS Deni reminders
│       │   ├── whatsapp/                       # WhatsApp Business Cloud API catalog/order webhook handler
│       │   └── kafka/                          # Idempotent producer/consumer, circuit breakers & dead-letter queues
│       └── tests/                              # Contract tests, replay idempotency & DLQ recovery tests
│
├── db/                                         # Layer 3 / Phase 3: PostgreSQL 17, PostGIS, TimescaleDB, pgvector
│   ├── migrations/                             # Ordered, idempotent DDL migrations (BIGINT cents, constraints)
│   ├── rls/                                    # Row-Level Security policies enforcing CAK Sec 21(4) Chinese Wall
│   ├── tests/                                  # pgTAP database unit tests (RLS isolation, kadogo triggers, FK checks)
│   └── seeds/                                  # Zimmerman Ward polygon, road graph, 150 duka & Spiro/Roam station seeds
│
├── ml/                                         # Phase 6: AI/ML Forecasting, TreeSHAP Credit & Edge CV Training
│   ├── demand_forecasting/                     # LightGBM + Croston/SBA intermittent kadogo 48–72h demand forecaster
│   ├── credit_underwriting/                    # Monotonic GBDT scorecard + exact TreeSHAP (EN/SW) & HITL queue
│   └── edge_cv_training/                       # YOLOv8-nano/MobileNet shelf-motion training & INT8 ONNX calibration
│
├── apps/                                       # Layer 5 / Phase 7: Enterprise Portals (TypeScript, Next.js, Tailwind)
│   ├── duka_pos_pwa/                           # Duka POS & Merchant Terminal (offline SQLite/IndexedDB, 48px+ keys)
│   ├── producer_console/                       # Producer Supply, Ward Telemetry, Batch Provenance & T+1 Settlement
│   ├── consumer_portal/                        # Consumer Lightweight Storefront + Plus Code & WhatsApp/USSD bridge
│   └── ward_control_tower/                     # Ward Command, Mtaa Wave Logistics, EV SoC & Section 35 HITL Queue
│
├── packages/                                   # Shared Frontend & Interface Contracts
│   ├── ui_kit/                                 # Alabaster (#F8FAFC) / Slate Navy (#0F172A) / Cobalt (#1E3A8A) tokens
│   └── contracts/                              # Protobuf, OpenAPI & JSON Schema definitions across Rust/Go/TS
│
├── infra/                                      # Deployment, Security Mesh & Event Backbone Configs
│   ├── docker/                                 # Container definitions (Kenyan region residency enforced)
│   ├── mtls/                                   # mTLS 1.3 SPIFFE/CA trust bundle templates & PASETO key rotation
│   └── kafka/                                  # Redpanda/Kafka topic partitions, retention & ACL definitions
│
├── simulation/                                 # Phase 8: Deterministic Pilot Validation & Chaos Harness
│   └── zimmerman_ward/                         # 150 dukas, 700 orders/day, 20 EVs, KPLC blackouts, H1–H5 verifier
│
└── scripts/                                    # Build, verification, and audit tooling
```

## Phase-to-Directory Execution Gate

| Phase | Target Directories | Entry Gate | Exit Gate |
|---|---|---|---|
| **Phase 1** | `/docs/architecture/` | Master Spec & `AGENTS.md` | All ADRs, STRIDE, ODPC/CAK compliance, Math proofs & ERDs reviewed |
| **Phase 2** | `/core/simd_math/`, `/core/crypto_vault/`, `/core/edge_cv/` | Phase 1 complete | CMake+Ninja build, GoogleTest, ASan, Valgrind 0-leak, benchmarks pass |
| **Phase 3** | `/db/` | Phase 2 complete | PostgreSQL 17 migrations, RLS policies & pgTAP unit tests 100% pass |
| **Phase 4** | `/services/ledger_escrow/`, `/services/routing_engine/` | Phase 3 complete | Cargo build + FFI link + `proptest` invariants 100% pass |
| **Phase 5** | `/services/gateway_integrations/` | Phase 4 complete | Go build, Daraja/eTIMS/AT/WhatsApp contract & DLQ tests 100% pass |
| **Phase 6** | `/ml/` | Phase 5 complete | Forecasting calibration, TreeSHAP monotonicity & INT8 export verified |
| **Phase 7** | `/apps/`, `/packages/` | Phase 6 complete | Next.js/TS builds, offline outbox & WCAG AA / palette tests pass |
| **Phase 8** | `/simulation/zimmerman_ward/` | Phase 7 complete | Zimmerman Ward H1–H5 Go/No-Go audit report verified |
