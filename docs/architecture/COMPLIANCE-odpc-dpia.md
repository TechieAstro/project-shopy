# Project SHOPY — ODPC Data Protection Impact Assessment (DPIA) & Technical Controls

- **Document ID:** `COMP-ODPC-DPIA-001`
- **Governing Frameworks:**
  - Data Protection Act, 2019 (Laws of Kenya) — Sections 25, 26, 30, 35, 37, 48–50
  - Data Protection (General) Regulations, 2021
  - ODPC 2025/2026 Guidelines & **November 2025 ODPC Recorded Media Rules**
- **Pilot Scope:** Zimmerman Ward, Nairobi ($1.9\text{ km}^2$, $49,533$ population, $\approx 15,770$ households, $150$ *dukas*, $18\text{–}20$ EV riders)

---

## 1. DPIA Threshold Triggers

Under Section 31 of the Data Protection Act (2019), a formal DPIA is mandatory for Project SHOPY because processing involves:
1. **Automated Individual Decision-Making (Section 35):** Creditworthiness scoring for closed-loop inventory credit and automated fraud/anomaly flags.
2. **Systematic Monitoring of Publicly Accessible / Semi-Public Spaces:** Pro Anchor on-edge RTSP CCTV monitoring *duka* till-to-shelf zones.
3. **Large-Scale Geolocation & Behavioral Telemetry:** Consumer Plus Codes, vernacular landmarks, `pgvector` preference embeddings, and EV rider GPS streams.

---

## 2. Data Inventory, Lawful Basis, and Minimization Matrix

| Data Subject | Personal Data Elements | Purpose | Lawful Basis (DPA Sec. 30) | Storage & Minimization Control |
|---|---|---|---|---|
| **Consumers** | MSISDN (hashed/encrypted), Plus Code, vernacular landmark, order history | Delivery routing, 4-digit OTP escrow, 30-min refund dispute | **Contract performance** (order fulfillment) | **Zero phonebook/contact scraping** (strictly forbidden in app manifest & permissions). |
| **Consumers (Profiling)** | `pgvector` purchase preference embeddings | Personalized restock/deal ranking | **Explicit Unbundled Consent** (`profiling_opt_in = TRUE`) | Disabled by default; revocable in 1 tap via PWA or USSD; zero dark patterns. |
| **Retailers / Dukas** | Merchant KRA PIN, Business Permit, M-PESA Till, POS scan velocity, *Deni* tabs | eTIMS/TOT tax provisioning, inventory credit underwriting, B2B settlement | **Contract performance** & **Legal obligation** (KRA/CBK) | Strict tenant isolation via PostgreSQL RLS; *deni* customer records limited to MSISDN + balance + SMS log. |
| **EV Riders** | National ID/License (KYB), live GPS, battery SoC, payload kg | Mtaa Wave dispatch & safety SLA | **Contract performance** | `ev_telemetry_logs` TimescaleDB retention compressed & purged after operational dispute window (90 days). |
| **Shop Staff / Visitors (CCTV)** | 10-second low-res H.264 till-to-shelf anomaly clip | Shrinkage anomaly detection (Pro Anchor) | **Legitimate interest** (shrinkage prevention) with strict ODPC safeguards | **No facial recognition / zero biometric templates.** On-edge only; encrypted in RAM; 14–30 day rolling microSD purge. |

---

## 3. Kenyan Data Residency & Cross-Border Controls

1. **Primary & Disaster Recovery Hosting:** All PostgreSQL 17 databases, TimescaleDB hypertables, Redis caches, Kafka/Redpanda brokers, and S3-compatible encrypted evidence buckets (doorstep photos, anomaly clips) **MUST** reside physically within Kenyan data centers (Nairobi region).
2. **Zero Cross-Border PII Replication:** Outbound telemetry to non-Kenyan analytics or observability endpoints is technically blocked at egress firewalls. Any aggregate model-evaluation metrics exported for engineering debugging undergo k-anonymization and strip all MSISDNs, KRA PINs, exact GPS coordinates, and Plus Codes.
3. **Crypto-Shredding for Erasure vs. Financial Immutability:** Under Kenyan tax (KRA) and CBK accounting mandates, financial ledger rows (`ledger_escrow`) cannot be deleted for 7 years. To satisfy DPA Section 40 Right to Erasure without breaking double-entry sums or Merkle chains:
   - PII (`consumers.full_name`, `msisdn`, `landmark`) is stored in a segregated identity vault keyed per subject (`subject_dek`).
   - Ledger entries reference an opaque `subject_uuid`. Upon valid erasure request (after active escrow/credit closure), `subject_dek` is destroyed (crypto-shredded), rendering PII permanently unrecoverable while preserving integer-cent ledger integrity.

---

## 4. ODPC Section 35 Controls: Explainable Credit & Fraud Decisions

Section 35 of the Data Protection Act grants data subjects the right not to be subject to a decision based solely on automated processing producing legal or similarly significant effects (including inventory credit denial or account suspension).

### 4.1 Technical Architecture (Phase 6 & Phase 7)
1. **Monotonic Gradient Boosted Scorecard (`/ml/credit_underwriting/`):**
   - Enforces domain monotonicity constraints (e.g., higher verified 14-day POS scan consistency and higher *deni* recovery rate never reduce creditworthiness).
   - **Prohibited Features:** Never ingest phonebook contacts, social-graph scrapes, gender, ethnicity, religion, or rival duka pricing behavior.
2. **Exact TreeSHAP Reason Codes (`shap_reason_codes` JSONB):**
   - For every credit limit calculation, rejection, or fraud anomaly flag, `shap.TreeExplainer` computes exact additive feature contributions $\phi_j$ summing to $f(x) - \mathbb{E}[f(X)]$.
   - Top positive and negative drivers are mapped deterministically to standardized reason codes and stored in `credit_facilities.shap_reason_codes`.
3. **Bilingual English & Kiswahili Plain-Language Explanations:**
   - Every automated decision renders human-readable explanations in both English and natural Kenyan business Kiswahili (e.g., *"Sababu kuu: Mauzo ya siku 14 zilizopita yalishuka kwa 22%"* / *"Primary factor: Verified 14-day POS sales volume declined by 22%"*), plus actionable remediation steps.
4. **Mandatory 24-Hour Human-in-the-Loop (HITL) Review Queue:**
   - Every adverse credit decision, limit reduction, or automated fraud freeze automatically enters the **Ward Control Tower HITL Review Queue** (`apps/ward_control_tower/`).
   - The merchant is notified immediately via POS terminal & SMS of their right to contest and provide context.
   - A designated Kenyan Credit/Risk Reviewer **must** inspect the `shap_reason_codes`, underlying POS/Merkle telemetry, and any merchant appeal within **24 hours**, logging an explicit `HITL_APPROVED`, `HITL_OVERRIDDEN`, or `HITL_UPHELD` disposition with reviewer ID and rationale.

---

## 5. November 2025 ODPC Recorded Media Rules (Pro Anchor Edge CCTV)

SHOPY Pro Anchor Nodes integrate an ONVIF/RTSP Wi-Fi edge IP camera inside the *duka*. Compliance is enforced in C++23 firmware (`/core/edge_cv/`) rather than policy alone:

1. **Physical Notice & Consent Signage:** Standardized EN/SW CCTV notice placards (*"Eneo hili lina kamera ya usalama ya SHOPY — Hakuna utambuzi wa uso"* / *"SHOPY security camera active — No facial recognition"*) are required at shop entry during Pro Anchor onboarding.
2. **Zero Biometric / Facial Recognition Ban:**
   - `/core/edge_cv/` permits **only** quantized `YOLOv8-nano` / `MobileNet` person-hand-to-shelf bounding-box motion classifiers.
   - Face-detection, face-landmark, and biometric embedding models are **architecturally excluded** from the runtime binary and verified by SHA-256 model-allowlist checks in `/core/crypto_vault/`.
3. **On-Edge Processing & Hardware Triggering:**
   - Continuous RTSP frames live strictly in a volatile RAM ring buffer ($\le 15\text{ seconds}$) and are overwritten continuously.
   - Only when a hardware **GPIO/serial till-drawer open signal** (or authorized shelf-zone trigger) correlates with a shelf-motion anomaly score exceeding threshold $\tau$ does the daemon extract a **10-second H.264 clip** (`[-3s, +7s]` around event).
4. **In-Memory Encryption Before Disk Write:**
   - The 10-second H.264 buffer is encrypted **in RAM** using AES-256-GCM / ChaCha20-Poly1305 with a per-clip ephemeral DEK sealed to the Control Tower X25519 public key before touching the microSD card. Plaintext anomaly video **never** hits disk.
5. **Automated 14-to-30-Day MicroSD Purge:**
   - A hardware-watchdog scheduler deletes expired microSD clip segments strictly within the configured `14` to `30` day TTL window (default `14 days` unless frozen by an open `tripartite_disputes` ticket) and writes a cryptographic purge proof to `merkle_audit_chain`.

---

## 6. Explicit Ban on Contact Scraping

- **Mobile/PWA Manifest Enforcement:** `apps/duka_pos_pwa` and `apps/consumer_portal` **MUST NOT** declare `READ_CONTACTS`, `GET_ACCOUNTS`, or Web Contacts Picker API permissions for background harvesting.
- **Digital *Deni* Entry:** Customers on a merchant's *deni* tab are added only via explicit point-of-sale manual phone entry or consumer-initiated opt-in QR/USSD confirmation.
