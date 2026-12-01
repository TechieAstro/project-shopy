# Project SHOPY — STRIDE Security Threat Model

- **Document ID:** `SEC-STRIDE-001`
- **Status:** Baseline Approved (Phase 1)
- **Scope:** Edge Hardware (SHOPY Lite / Pro Anchor), Crypto Vault, Double-Entry Escrow, CVRPTW-SoC Routing, Daraja/eTIMS/USSD/WhatsApp Gateways, PostgreSQL 17 RLS Data Plane, and ML Credit Scoring.

---

## 1. System Trust Boundaries and Data Flow Diagram

```text
[TB-1: Untrusted Physical / Edge Zone]
  ├── Duka SmartPOS / BYOD PWA (Offline SQLite + crypto_vault JNI + Keystore)
  ├── Pro Anchor IP Camera (RTSP) + Till GPIO -> edge_cv daemon
  ├── EV Rider App (GPS, SoC, OTP/QR capture)
  └── Consumer Channels (PWA, WhatsApp, Africa's Talking USSD)
         |
         | TLS 1.3 + Ed25519 PASETO + Android Keystore Attestation + Idempotency Keys
         v
[TB-2: External Telecom / Fintech / Tax Boundary]
  ├── Safaricom Daraja (STK Push, Buy Goods, B2B, Ratiba)
  ├── KRA eTIMS / Africa's Talking / Meta WhatsApp Cloud API
         |
         | Webhook Signature / IP Allowlist / Mutual Auth -> gateway_integrations (Go)
         v
[TB-3: Internal Service Mesh (mTLS 1.3 + SPIFFE)]
  ├── Kafka / Redpanda Event Backbone (Signed envelopes, DLQ)
  ├── ledger_escrow (Rust) <---> crypto_vault (C17 FFI)
  ├── routing_engine (Rust) <--> simd_math (C++23 AVX2 FFI)
  └── ML Scorers (Python LightGBM / TreeSHAP)
         |
         | mTLS + Parameterized SQL + SET LOCAL app.current_retailer_id
         v
[TB-4: Core Data Plane (Kenyan Residency)]
  └── PostgreSQL 17 (RLS, PostGIS, TimescaleDB, pgvector) + Redis (Tenant-prefixed)
```

### Trust Boundaries
1. **TB-1 (Physical/Cellular Edge):** Devices operate unattended inside *dukas*, on motorbikes, or on consumer phones; attackers may root Android devices, intercept local Wi-Fi/RTSP streams, replay offline POS payloads, or spoof GPS.
2. **TB-2 (External Provider Webhooks):** Untrusted public internet ingress from Safaricom Daraja, Meta WhatsApp, and Africa's Talking subject to webhook forgery, replay, and out-of-order delivery.
3. **TB-3 (Internal Service Mesh):** Compromise of one microservice must not grant lateral movement or raw ledger mutation authority.
4. **TB-4 (Multi-Tenant Data Plane):** Competing merchants share the platform; cross-tenant price leakage violates Competition Act Cap. 504 Section 21(4).

---

## 2. Threat Enumeration by STRIDE Category

### 2.1 Spoofing Identity (`S`)

| ID | Asset / Boundary | Threat Scenario | Severity | Mitigations & Verification Controls |
|---|---|---|---|---|
| **S-01** | Daraja / WhatsApp / AT Webhooks (`TB-2`) | Attacker posts forged M-PESA C2B/B2B confirmation callbacks to `/daraja/callback` to release escrow without paying. | **Critical** | Verify Safaricom mTLS/allowlisted egress IPs + **out-of-band Transaction Status Query** to Daraja API before committing `ESCROW_LOCKED`; verify Meta `X-Hub-Signature-256` HMAC-SHA256; reject unsigned payloads at Go edge. |
| **S-02** | Offline Duka POS Terminal (`TB-1`) | Cloned or rooted Android device submits forged offline sales manifests to inflate 14-day COGS velocity and obtain larger closed-loop inventory credit. | **High** | **Hardware-backed Android Keystore Attestation** (Play Integrity / StrongBox key attestation) binding an Ed25519 device signing key inside `/core/crypto_vault/`. Every offline transaction is signed by the attested device key and chained into a SHA-256 Merkle log; server rejects unattested or revoked device keys. |
| **S-03** | B2B Dual-QR & B2C OTP Handshake (`TB-1`) | Malicious rider or bystander spoofs delivery confirmation to unlock escrow funds early. | **Critical** | B2B requires **Dual QR-Handshake** (ephemeral Ed25519-signed challenge from producer/dispatch + merchant SmartPOS countersignature). B2C requires **4-digit OTP** (stored salted SHA-256 hash in `orders_b2c`, rate-limited to 3 attempts, 15-min TTL) **plus** geotagged doorstep photo stored with EXIF/timestamp hash. |
| **S-04** | Service-to-Service RPC (`TB-3`) | Compromised pod impersonates `gateway_integrations` to invoke `ledger_escrow` settlement gRPC methods. | **Critical** | Mandatory **mTLS 1.3** with short-lived SPIFFE X.509 certificates + per-RPC **Ed25519 PASETO** capability tokens scoped strictly to caller role (`daraja_ingestor` cannot invoke `hitl_credit_approve`). |

### 2.2 Tampering with Data (`T`)

| ID | Asset / Boundary | Threat Scenario | Severity | Mitigations & Verification Controls |
|---|---|---|---|---|
| **T-01** | Offline POS Outbox & Inventory (`TB-1`) | Merchant tampers with local SQLite/IndexedDB sales logs or system clock to erase cash sales, hide shrinkage, or backdate *kadogo* stockouts. | **High** | `/core/crypto_vault/` maintains an **append-only SHA-256 Merkle Audit Chain** (`merkle_audit_chain`) linking `(prev_leaf_hash, monotonic_seq, device_clock, payload_hash)`. Gaps in `monotonic_seq` or Merkle root mismatches trigger automatic audit flags and freeze credit limit expansion. |
| **T-02** | Double-Entry Escrow Arithmetic (`TB-3`) | Integer overflow, floating-point rounding drift, or negative-amount injection creates money out of thin air or steals cents during 1.5% KRA / 12–15% Ratiba split sweeps. | **Critical** | All monetary values are strictly `i64` integer cents (`KesCents`). Rust `ledger_escrow` uses `checked_add/sub/mul` and `i128` Hamilton largest-remainder apportionment. PostgreSQL `CHECK` constraints enforce `amount_cents <> 0` and balanced journal sums ($\sum \text{postings} = 0$). |
| **T-03** | Pro Anchor Edge CCTV Clips (`TB-1`) | Shop employee disconnects camera, alters saved 10-second anomaly clips on microSD, or injects synthetic RTSP frames. | **Medium** | `/core/edge_cv/` computes SHA-256 + Ed25519 manifest over `(till_gpio_ts, frame_hashes, clip_ciphertext)` and encrypts the 10s H.264 clip **in RAM** via AES-256-GCM / ChaCha20-Poly1305 before disk write. Camera heartbeats & RTSP disconnect durations are logged to `merkle_audit_chain`. |
| **T-04** | EV Rider GPS & SoC Telemetry (`TB-1`) | Rider spoofs mock GPS locations or inflates battery State-of-Charge (`SoC`) to capture lucrative Mtaa Wave batches without range capacity. | **Medium** | Cross-validate telemetry against cell-tower/Wi-Fi BSSID hints, Spiro/Roam battery-swap kiosk API check-ins, and kinematic speed bounds (`<= 65 km/h` urban e-moto cap); anomalous jumps quarantine rider from automated dispatch. |

### 2.3 Repudiation (`R`)

| ID | Asset / Boundary | Threat Scenario | Severity | Mitigations & Verification Controls |
|---|---|---|---|---|
| **R-01** | Consumer 30-Minute Dispute & Refund (`TB-1`/`TB-3`) | Consumer claims goods were never delivered or expired after OTP release; or duka denies receiving B2B bulk consignment. | **High** | Immutable `merkle_audit_chain` links B2B dual-QR scan hashes, B2C OTP verification timestamp, delivery photo SHA-256 digest, and `tripartite_disputes` evidence. All ledger mutations emit immutable signed journal entries. |
| **R-02** | Automated Credit & Fraud Decisions (`TB-3`) | Borrower or regulator challenges an automated credit denial or fraud freeze under ODPC Section 35. | **High** | Persist immutable `shap_reason_codes` JSONB, model version hash, input feature snapshot hash, bilingual (EN/SW) explanation text, and 24-hour HITL reviewer identity + timestamp in `credit_facilities` / review audit tables. |
| **R-03** | Digital *Deni* Customer Tab (`TB-1`) | Customer disputes *deni* balance recorded by a duka; merchant alters historical tab entries. | **Medium** | Every *deni* debit/repayment sends an Africa's Talking SMS receipt with running balance in KES and appends a Merkle leaf signed by the duka's key; historical entries are append-only (adjustments require explicit credit/reversal entries). |

### 2.4 Information Disclosure (`I`)

| ID | Asset / Boundary | Threat Scenario | Severity | Mitigations & Verification Controls |
|---|---|---|---|---|
| **I-01** | Rival Duka Live Pricing (`TB-4`) | Merchant queries API, cache, or SQL view to inspect neighboring *dukas*' live retail prices or margins (violating CAK Cap. 504 Sec 21(4)). | **Critical** | **PostgreSQL 17 Row-Level Security (RLS)** on `retailer_inventory_ledger` restricts merchant sessions to `retailer_id = current_setting('app.current_retailer_id')::uuid`. Redis keys are strictly tenant-namespaced. Consumer storefront API enforces per-Plus-Code geolocation scoping, strict rate limits, and zero bulk Ward price-dump endpoints (see `COMPLIANCE-cak-section-21-4.md`). |
| **I-02** | Edge CCTV & Biometric Privacy (`TB-1`) | Leakage of continuous shop video or unauthorized facial recognition exposing customer/staff PII (violating ODPC Nov 2025 Recorded Media Rules). | **Critical** | Zero continuous cloud upload; **no facial recognition/biometric models** deployed. Only 10-second till-to-shelf anomaly clips are encrypted in memory with per-device ephemeral DEKs wrapped by the Ward Control Tower public key (X25519/sealed box), purged off microSD in 14–30 days. |
| **I-03** | Cross-Border PII / Telemetry Egress (`TB-4`) | Consumer phone numbers, M-PESA IDs, Plus Codes, or `pgvector` embeddings replicated outside Kenya. | **High** | Infrastructure pinned to Kenyan data residency; PII columns encrypted at rest (TDE + envelope encryption via Kenyan KMS); logs strip MSISDN/National IDs via structured PII redaction filters before observability export. |
| **I-04** | Edge Crypto Key Extraction (`TB-1`) | Attacker dumps RAM or flash of stolen SHOPY Pro Anchor Node to recover DEKs or merchant credentials. | **High** | Keys derived via **Argon2id** (`crypto_vault`), stored in Android StrongBox/Keystore where available, zeroized in C (`sodium_memzero` / `OPENSSL_cleanse`) immediately after use, and anomaly video DEKs use asymmetric sealed encryption so the edge node cannot decrypt clips once sealed. |

### 2.5 Denial of Service (`D`)

| ID | Asset / Boundary | Threat Scenario | Severity | Mitigations & Verification Controls |
|---|---|---|---|---|
| **D-01** | Routing Engine Exhaustion (`TB-3`) | Flood of sub-KES 250 orders or malformed Plus Codes spikes Parallel Tempering CPU usage and delays Mtaa Wave 30-min dispatch. | **High** | Hard **sub-KES 250 solo-express gate** rejects unbatched solver paths in $O(1)$; bounded solver wall-clock budget per 30-min wave tick (e.g., 2,000 ms cap returning best feasible solution); Kafka partition backpressure + rate limiting per consumer MSISDN. |
| **D-02** | Daraja / eTIMS Upstream Outage (`TB-2`) | Safaricom Daraja or KRA eTIMS downtime stalls B2C checkout or B2B settlement queues. | **High** | Go gateways implement **circuit breakers**, exponential backoff with jitter, Kafka **Dead-Letter Queues (DLQs)**, and idempotency keys (`idempotency_key` UUIDv7). Local POS cash/M-PESA Till fallback continues sub-50ms offline operation. |
| **D-03** | KPLC Blackout & Cellular Drop (`TB-1`) | Extended 8–12 hour ward power/network outage halts *duka* sales. | **High** | Pro Anchor 12V Mini-UPS + Lite 20,000 mAh power bank + offline SQLite/IndexedDB POS outbox sync + Africa's Talking **USSD fallback** (`*xxx#`) for low-connectivity orders and *deni* confirmations. |

### 2.6 Elevation of Privilege (`E`)

| ID | Asset / Boundary | Threat Scenario | Severity | Mitigations & Verification Controls |
|---|---|---|---|---|
| **E-01** | Closed-Loop Credit Hijack (`TB-3`/`TB-4`) | Compromised merchant or insider alters `credit_facilities` disbursement destination from a verified producer B2B paybill to a personal M-PESA number (violating CBK NDTCP closed-loop invariant). | **Critical** | `orders_b2b` and `credit_facilities` enforce foreign-key linkage to `producers.settlement_paybill` (verified by KYB/KEBS/KRA PIN dual-control approval). `ledger_escrow` structurally forbids credit-facility transfers to any account type other than `PRODUCER_SETTLEMENT`. |
| **E-02** | RLS Policy Bypass (`TB-4`) | SQL injection or connection-pool session leak preserves `app.current_retailer_id` from a previous tenant's request. | **Critical** | All queries use parameterized prepared statements; PgBouncer/pooler runs `DISCARD ALL` or transaction-scoped `SET LOCAL app.current_retailer_id` inside `BEGIN ... COMMIT` blocks; PostgreSQL `FORCE ROW LEVEL SECURITY` enabled even for table owner roles used by app services. |
| **E-03** | C/C++ Memory Corruption in FFI (`TB-3`) | Buffer overflow in `simd_math`, `edge_cv` RTSP parser, or `crypto_vault` yields RCE or privilege escalation into Rust core processes. | **Critical** | Strict bounds-checked `extern "C"` slice APIs (`ptr, len`), zero dynamic heap allocation in `simd_math`, mandatory **AddressSanitizer (ASan)**, **UndefinedBehaviorSanitizer (UBSan)**, **Valgrind**, and **libFuzzer** harnesses in Phase 2 before any Phase 4 Rust linkage. |

---

## 3. Cryptographic Standards & Key Management Summary

- **Symmetric Authenticated Encryption:** AES-256-GCM (hardware AES-NI / ARMv8 Crypto) and ChaCha20-Poly1305 (fallback/mobile edge) via `/core/crypto_vault/`.
- **Signatures & Service Tokens:** Ed25519 (deterministic RFC 8032) for manifests, Merkle checkpoints, and PASETO v4.public tokens (TTL $\le 15\text{ min}$ for access tokens).
- **Password & PIN KDF:** Argon2id ($m \ge 64\text{ MiB}$, $t \ge 3$, $p \ge 1$) for merchant/operator local unlock; salted SHA-256 / HMAC-SHA256 for 4-digit B2C delivery OTPs (short TTL, 3-attempt lock).
- **Transport:** TLS 1.3 (public edge) and **mTLS 1.3** (all internal Go $\leftrightarrow$ Rust $\leftrightarrow$ PostgreSQL/Kafka links).
- **Tamper Evidence:** Append-only SHA-256 Merkle Tree (`merkle_audit_chain`) covering all financial postings, offline POS manifests, and edge CV purge/anomaly logs.
