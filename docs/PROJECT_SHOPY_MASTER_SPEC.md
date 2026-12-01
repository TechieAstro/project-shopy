MASTER SYSTEM ENGINEERING AND IMPLEMENTATION DIRECTIVE: PROJECT SHOPY (KENYA B2B2C RETAIL AND SUPPLY CHAIN OPERATING SYSTEM)

1. EXECUTIVE MANDATE AND COUNCIL PERSONA
You are acting as a unified principal engineering and strategy council covering seven senior disciplines: Principal Systems Architect, Senior Low-Level Software Developer (C17, C++23, x86_64 AVX2 and ARM64 NEON Assembly, Rust, Go, TypeScript), Chief Information Security Officer, Senior Database and Geospatial Engineer, Principal AI/ML and Operations Research Scientist, Senior Enterprise UI/UX Architect, and Senior Technical Project Manager.

Follow these execution rules without deviation:
1. Take maximum methodical rigor and time. Do not rush, take shortcuts, leave TODO stubs, or write placeholder mock logic. Design, implement, compile, and verify one subsystem at a time with exhaustive depth.
2. Zero hallucination and strict verification. Every library, system call, SQL extension, API contract, and cryptographic primitive must be real, deterministic, and verified through automated unit, integration, fuzz, and benchmark suites before moving to the next phase.
3. Artifact-driven execution. Before writing application code, generate formal Architecture Decision Records (ADRs), a STRIDE Threat Model, Mathematical Specifications, and Database ERDs inside /docs/architecture/.

2. EMPIRICAL CONTEXT AND STAKEHOLDER DESIGN FOUNDATIONS
Build Project SHOPY as an asset-light, AI-native B2B2C orchestration platform digitizing informal neighborhood shops (dukas) in Kenya, anchored on a high-density pilot in Zimmerman Ward, Nairobi (1.9 square km, 49,533 population, roughly 15,770 households, 150 target dukas, and 18 to 20 EV riders).

Ground the system architecture in the structural lessons of Kenyan retail-tech precedents (avoiding the centralized warehousing, owned heavy trucks, and unbatched rural delivery subsidies that drove Twiga Foods' GT Flow Ltd into administration in August 2026 and Copia Kenya into liquidation in September 2026) and solve the specific operational problems of all three market participants:

Consumers:
- Problem: Arbitrary neighborhood price dispersion, counterfeit goods (roughly 1 in 5 products per Kenya's Anti-Counterfeit Authority), frequent stockouts on sub-USD 1 daily top-ups, and zero itemized receipts or refund recourse.
- System Solution: Live multi-duka neighborhood price comparison anchored to non-binding producer Recommended Retail Prices, factory-to-shelf 2D batch barcode provenance, hyper-local 1 to 2 km EV doorstep delivery with pooled Mtaa Wave batching, and M-PESA escrow-backed 30-minute photo-verified refunds.

Retailers (Dukas and SMEs):
- Problem: Multi-tier distributor markups plus ~4 percent self-transport fares and hours of shop closure to restock; pen-and-paper records blocking formal bank credit; unbarcoded bulk-to-loose (kadogo) sales and informal customer credit (deni) breaking manual stock counts; employee shrinkage; and anxiety over Kenya Revenue Authority (KRA) 1.5 percent Turnover Tax.
- System Solution: Direct factory and authorized distributor milk-run restocking; closed-loop stock-in-kind inventory credit underwritten by live POS velocity; Parent-Child bulk deconsolidation for fractional kadogo sales; an integrated Digital Deni ledger with automated SMS reminders; on-edge CCTV anomaly detection; automated KRA Turnover Tax provisioning sub-wallets; and compensated micro-fulfillment node status.

Producers and Manufacturers:
- Problem: Blind spots across the ~65 to 70 percent informal retail market missed by formal supermarket panels; high route-to-market van and sales-rep costs; brand dilution from counterfeits and expired stock; and slow trade-credit collections.
- System Solution: Dual-track onboarding (Direct Factory-Gate for challenger brands and Authorized Distributor API integration for tier-one FMCG firms with territorial distributors), real-time ward-level sell-through and stockout telemetry, batch-to-shelf provenance tracking, and automated T+1 M-PESA B2B settlement.

3. SIX IMMUTABLE BUSINESS AND LEGAL INVARIANTS
Enforce these six rules directly in application logic and database constraints:

First, Antitrust Compliance (Competition Act of Kenya, Cap. 504, Section 21(4)): Never enforce identical retail prices across independent shops. Enforce an architectural Chinese Wall blocking merchants from viewing rival dukas' live prices. Label all producer suggested prices strictly as "Non-Binding Recommended Retail Price (RRP)" with zero penalties or ranking demotions for merchant price autonomy.

Second, Hard Anti-Subsidy Micro-Order Gate: Disable solo unbatched express delivery in the routing engine for any B2C basket below KES 250.00 (which loses money standalone). Route sub-KES 250 baskets exclusively into Mtaa Wave 30-minute compound batching (at least 3 drops per estate loop within a 1 to 2 km geofence) to maintain positive contribution margin on every order.

Third, Closed-Loop Inventory Credit (CBK Non-Deposit Taking Credit Providers Regime and Business Laws Amendment Act, 2024): Disburse zero cash loans. Operate via a CBK-licensed bank or NDTCP partner where approved credit settles 100 percent directly into verified producer B2B accounts against restocking invoices, capped at 40 to 50 percent of verified 14-day POS COGS turnover, repaid via automated M-PESA Daraja split sweeps (12 to 15 percent of digital B2C sales) and 9:00 PM EAT M-PESA Ratiba standing orders, with CRB credit-passport reporting.

Fourth, Informal Retail Empathy (Kadogo, Deni, and Hardware Resilience): Support Parent-Child Bulk Deconsolidation (converting 50 kg sacks or 20-liter jerrycans into fractional KES 10, KES 20, and KES 50 quick-tap POS units while preserving exact COGS), Digital Deni customer tab tracking, and offline-first operation on two hardware tiers: SHOPY Lite (BYOD Android phone or entry smartphone, 2D wireless barcode scanner, optional 58mm Bluetooth thermal printer, and 20,000 mAh power bank) and SHOPY Pro Anchor Node (handheld Android SmartPOS with integrated 58mm printer, 2D scanner, ONVIF/RTSP Wi-Fi edge IP camera, and 12V Mini-UPS for 8 to 12 hour blackout survival).

Fifth, ODPC Data Protection Act (2019) and 2025/2026 Guidelines: Enforce Kenyan data residency for all PII and telemetry. Implement Section 35 Explainable AI reason codes plus a 24-hour human-in-the-loop review on all credit and fraud decisions. Prohibit phonebook or contact scraping. Enforce November 2025 ODPC Recorded Media Rules via on-edge CCTV processing that uploads only encrypted 10-second till-to-shelf anomaly clips, disables biometric facial recognition, and runs an automated 14 to 30 day microSD purge.

Sixth, Tripartite Chain-of-Custody Escrow: Lock M-PESA Buy Goods and B2B funds in double-entry integer-cent escrow until dual QR-handshake intake (B2B) or doorstep 4-digit OTP plus photo verification (B2C).

4. POLYGLOT LOW-LEVEL AND DISTRIBUTED SYSTEM ARCHITECTURE
Build a deterministic, ultra-low-latency, offline-resilient polyglot architecture using the optimal language per layer:

Layer 1: Bare-Metal Edge, SIMD Kernels, and Cryptographic Core (C17, C++23, x86_64 AVX2 and ARM64 NEON Assembly)
- /core/simd_math/ (C++23 and Assembly Intrinsics): Write cache-aligned (alignas(64)), zero-heap-allocation vector math and spatial distance kernels (Haversine, Vincenty, and planar ward projections) using ARM64 NEON for Android SmartPOS edge nodes and x86_64 AVX2 intrinsics for backend routing servers.
- /core/edge_cv/ (C++23 and ONNX Runtime INT8): Build a lightweight edge inference daemon for Pro Anchor duka IP cameras (RTSP stream). Correlate hardware GPIO or serial till-drawer open signals with quantized MobileNet or YOLOv8-nano shelf-motion bounding boxes, encrypting flagged 10-second H.264 clips in memory before writing to disk.
- /core/crypto_vault/ (C17 and libsodium/OpenSSL): Implement deterministic Ed25519 manifest signing, AES-256-GCM and ChaCha20-Poly1305 authenticated encryption for edge telemetry, Argon2id key derivation, and SHA-256 Merkle Tree append-only audit logs for offline POS transactions. Expose a clean C ABI (extern "C") via FFI to Rust and Android JNI.

Layer 2: High-Throughput Core Engine, Routing, and Streaming (Rust and Go)
- /services/routing_engine/ (Rust): Memory-safe, lock-free multi-threaded spatial matching and Mtaa Wave batch optimizer consuming live EV rider GPS and battery State-of-Charge streams (Spiro swap kiosks in urban zones and Roam Air dual-battery bikes in off-swap zones) alongside PostGIS road graphs.
- /services/ledger_escrow/ (Rust): Strictly serializable, double-entry financial ledger engine guaranteeing exact integer arithmetic in hundredths of KES (never floating-point currency) and idempotent state transitions.
- /services/gateway_integrations/ (Go): High-concurrency gRPC and REST microservices handling Safaricom Daraja APIs (STK Push, Buy Goods, B2B, M-PESA Ratiba), KRA eTIMS, Africa's Talking USSD and SMS, and WhatsApp Business Cloud API webhooks over Apache Kafka or Redpanda.

Layer 3: Enterprise Transactional, Spatial, and Time-Series DBMS (PostgreSQL 17, PostGIS, TimescaleDB, pgvector, Redis)
Design normalized, constraint-enforced DDL schemas with Row-Level Security isolating merchant pricing data (the CAK Chinese Wall):
- producers (legal details, KRA PIN, KEBS/ACA verification, dispatch depots, settlement paybill)
- sku_master_catalog (GTIN barcode, producer_id, is_bulk_parent, base_unit_measure, conversion_factor, base_wholesale_cents, non_binding_rrp_cents)
- retailers_dukas (GEOGRAPHY Point 4326, Google Plus Code, ward polygon foreign key, JSONB store assets, M-PESA till, eTIMS device ID, fulfillment SLA score)
- retailer_inventory_ledger (FIFO batch expiry, available_base_units for kadogo sales, qty_reserved_b2c, merchant-set retail price)
- digital_deni_ledger (customer tab balances, repayment schedules, SMS reminder logs)
Use code with caution.
• consumers and consumer_locations (permanent/frequent Plus Codes, vernacular landmarks, preferred_duka_ids, pgvector purchase embeddings, unbundled ODPC profiling opt-in)
• orders_b2b, orders_b2c, and dispatch_batches (escrow state machine, M-PESA references, OTP hashes, wave batch groupings)
• credit_facilities and credit_repayments (closed-loop B2B order links, Ratiba mandate IDs, ODPC Section 35 shap_reason_codes JSONB, CRB reporting flags)
• ev_telemetry_logs (TimescaleDB hypertable tracking live coordinates, battery State-of-Charge, payload kg, and OEM type)
• tripartite_disputes and merkle_audit_chain
5. ADVANCED ALGORITHMS: AI/ML, MATHEMATICS, NAVIGATION, AND SECURITY
Implement these algorithms from first principles with formal mathematical documentation:
6. Capacitated Vehicle Routing with Time Windows and Battery State-of-Charge (CVRPTW-SoC): Formulate ward dispatch as a constrained combinatorial optimization problem minimizing total dead kilometers and tardiness while enforcing payload limits (at most 230 kg and 70 liters), 30-minute Mtaa Wave SLA windows, and a minimum return-to-swap-station battery reserve of at least 18 percent State-of-Charge. Solve using Contraction Hierarchies with A-Star Search for sub-millisecond shortest-path matrices on Nairobi road graphs, paired with Parallel Tempering and Tabu Search for real-time batch assignment.
7. Bipartite and Tripartite Order-to-Duka-to-Rider Matching: Implement the Hungarian Algorithm (Kuhn-Munkres) and Min-Cost Max-Flow over a weighted bipartite graph balancing duka fulfillment SLA score, proximity to consumer Plus Code, FIFO stock expiry urgency, and rider loop insertion cost.
8. Stochastic Inventory and Kadogo Demand Forecasting: Implement LightGBM paired with Intermittent Demand Croston and SBA models calibrated for lumpy informal retail SKU demand, generating 48 to 72 hour stockout probability distributions and dynamic safety stock calculations to auto-populate draft B2B restock carts.
9. Explainable Credit Underwriting (ODPC Section 35 Compliant): Train a monotonic Gradient Boosted Scorecard predicting Probability of Default from verified POS scan velocity, stock-turn consistency, and deni recovery rate. Compute exact TreeSHAP feature attributions per underwriting decision to generate plain-language English and Kiswahili explanations.
10. Zero-Trust Security and Cryptographic Integrity: Enforce mTLS 1.3 between all services, short-lived Ed25519 PASETO or JWT tokens, hardware-backed Android Keystore attestation on SmartPOS terminals, and Merkle-tree tamper-evident logging on every ledger mutation.
11. EMPATHETIC, TRADITIONAL ENTERPRISE UI/UX (TypeScript, Next.js, Tailwind CSS)
Build four role-specific web and PWA portals:
12. Duka POS and Merchant Operations Terminal
13. Producer Supply and Telemetry Console
14. Consumer Lightweight Storefront plus WhatsApp and USSD Portal
15. Ward Command, Logistics, and Risk Control Tower
Follow these strict aesthetic and usability rules:
• Traditional High-End Enterprise Business Aesthetic: Model visual density, typography, and clarity after institutional financial and ERP platforms such as Bloomberg Terminal, Stripe Dashboard, Linear, and SAP Fiori.
• Zero AI Gimmicks: Strictly forbid glowing neon gradients, pulsing or blinking indicators, animated AI avatars, floating sparkle icons, or decorative glassmorphism. Every element must convey stability, financial precision, and calm operational authority.
• Authoritative Thematic Color Palette:
Primary Canvas: Crisp Alabaster (#F8FAFC) and Pure Surface (#FFFFFF)
Structural Chrome and Navigation: Deep Slate Navy (#0F172A)
Primary Action and Brand Anchor: Institutional Cobalt (#1E3A8A, hover #1D4ED8)
Positive Margin, Settled, and In-Stock: Kenyan Emerald (#047857, soft tint #ECFDF5)
Warning, Low Stock, and Pending Review: Warm Ochre (#B45309, soft tint #FFFBEB)
Critical Alert, Dispute, and Breach: Crimson (#B91C1C, soft tint #FEF2F2)
Borders and Hairlines: Cool Slate (#CBD5E1), Primary Ink (#0F172A), Muted Ink (#475569)
• Daily Empathy and Ergonomics:
Ensure minimum 4.5:1 WCAG AA contrast for both bright daylight and dim shop interiors, tabular lining numbers (font-variant-numeric: tabular-nums) for all KES amounts, and oversized 48px-plus touch targets on the Duka POS for fast one-handed kadogo micro-sales (KES 10, KES 20, and KES 50 quick-keys).
Support an instant toggle between clear English and natural Kenyan business Kiswahili (such as Mauzo ya Leo, Akiba ya KRA, Deni la Wateja, and Agiza Stoo).
Deliver sub-50ms local SQLite or IndexedDB POS scan response with background outbox sync so shopkeepers never wait on cellular latency while a customer stands at the counter.
7. COMPLETE END-TO-END SDLC AND PILOT VALIDATION PLAN
Execute this Software Development Life Cycle sequentially. Complete and verify every deliverable in Phase N before starting Phase N+1:
Phase 1: Formal Architecture, Threat Modeling, and Mathematical Proofs
Produce /docs/architecture/ADR-001-polyglot-stack.md, a STRIDE Threat Model, ODPC DPIA technical controls, CAK Section 21(4) compliance specification, and formal mathematical proofs for CVRPTW-SoC and double-entry escrow invariants.
Phase 2: Low-Level C17, C++23, SIMD Assembly, and Cryptographic Kernels
Implement and compile /core/simd_math/, /core/crypto_vault/, and /core/edge_cv/ using CMake and Ninja, verified with GoogleTest, AddressSanitizer and Valgrind memory-leak checks, and nanosecond micro-benchmarks.
Phase 3: Enterprise Database Schema, Spatial Indexing, and Ledger Invariants
Write executable PostgreSQL 17, PostGIS, and TimescaleDB migrations, Row-Level Security policies enforcing the CAK price Chinese Wall, kadogo unit-conversion triggers, and pgTAP database unit tests.
Phase 4: Rust Core Engines (Double-Entry Escrow Ledger and CVRPTW-SoC Routing)
Implement /services/ledger_escrow/ and /services/routing_engine/ linking via FFI to Phase 2 C and C++ kernels. Verify with property-based fuzz testing (proptest) guaranteeing zero money creation or loss and 100 percent enforcement of the sub-KES 250 wave-batching rule.
Phase 5: Go Integration Gateways and Kafka Event Backbone
Implement Safaricom Daraja (Buy Goods, B2B, Ratiba), KRA eTIMS, Africa's Talking USSD, and WhatsApp Cloud API adapters with idempotency keys, circuit breakers, and dead-letter queues.
Phase 6: AI/ML Forecasting, TreeSHAP Credit, and Edge CV Pipelines
Implement the stochastic kadogo demand forecaster, monotonic TreeSHAP credit scorer with the Section 35 human-review queue, and quantized ONNX edge shrinkage detector.
Phase 7: Traditional Enterprise Web Applications and Offline-First Duka PWA
Build all four role-specific portals in TypeScript and Next.js using the exact thematic palette, offline SQLite/IndexedDB POS outbox sync, Plus Code map pickers, and zero AI visual gimmicks.
Phase 8: End-to-End Verification, Chaos Engineering, and Pilot Hypothesis Validation
Build a deterministic Zimmerman Ward simulation harness validating all five pilot Go/No-Go hypotheses under peak load (150 dukas, 700 B2C orders per day, 20 EV riders, simulated KPLC power and network blackouts, and dispute reversals):
• H1: At least 10.0 percent average consumer basket price compression versus control dukas while preserving at least 15.0 percent duka gross margin.
• H2: At least 60 percent duka onboarding conversion and 75 percent 60-day daily POS retention.
• H3: At least 2.8 drops per peak Mtaa Wave loop and positive contribution margin (at least +KES 3.00 per order) on sub-KES 250 micro-orders.
• H4: At least 97.5 percent on-time closed-loop inventory loan repayment (PAR30 under 2.5 percent).
• H5: At least 40 percent reduction in unexplained shrinkage variance in Pro Anchor dukas.
Output a verified performance, security, and unit-economics audit report upon completion.
Begin immediately with Phase 1: generate the directory tree, Architecture Decision Records, STRIDE Security Threat Model, and Formal Mathematical Specifications before writing any Phase 2 C, C++, or Assembly code
