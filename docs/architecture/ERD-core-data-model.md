# Project SHOPY — Core Enterprise Database ERD & Schema Architecture

- **Document ID:** `ERD-DATA-001`
- **Target Engine:** PostgreSQL 17 + PostGIS + TimescaleDB + pgvector (Kenyan Residency)
- **Target Phase:** Phase 3 (`/db/migrations/`, `/db/rls/`, `/db/tests/`)

---

## 1. Entity-Relationship Diagram

```mermaid
erDiagram
    PRODUCERS ||--o{ SKU_MASTER_CATALOG : supplies
    PRODUCERS ||--o{ ORDERS_B2B : receives
    SKU_MASTER_CATALOG ||--o{ RETAILER_INVENTORY_LEDGER : stocked_as
    RETAILERS_DUKAS ||--o{ RETAILER_INVENTORY_LEDGER : holds_rls_isolated
    RETAILERS_DUKAS ||--o{ DIGITAL_DENI_LEDGER : extends_credit
    RETAILERS_DUKAS ||--o{ ORDERS_B2B : places
    RETAILERS_DUKAS ||--o{ ORDERS_B2C : fulfills
    RETAILERS_DUKAS ||--o{ CREDIT_FACILITIES : receives_closed_loop
    CONSUMERS ||--o{ CONSUMER_LOCATIONS : saves_plus_codes
    CONSUMERS ||--o{ DIGITAL_DENI_LEDGER : owes_tab
    CONSUMERS ||--o{ ORDERS_B2C : places
    DISPATCH_BATCHES ||--o{ ORDERS_B2C : groups_mtaa_wave
    EV_RIDERS ||--o{ DISPATCH_BATCHES : executes
    EV_RIDERS ||--o{ EV_TELEMETRY_LOGS : emits_timeseries
    CREDIT_FACILITIES ||--o{ ORDERS_B2B : funds_directly
    CREDIT_FACILITIES ||--o{ CREDIT_REPAYMENTS : repaid_via_ratiba
    ORDERS_B2C ||--o{ TRIPARTITE_DISPUTES : escalates_to
    ORDERS_B2B ||--o{ TRIPARTITE_DISPUTES : escalates_to
    LEDGER_JOURNALS ||--o{ LEDGER_POSTINGS : contains_zero_sum
    LEDGER_ACCOUNTS ||--o{ LEDGER_POSTINGS : balances
    LEDGER_JOURNALS ||--|| MERKLE_AUDIT_CHAIN : sealed_in
```

---

## 2. Domain Table Specifications & Integrity Constraints

All monetary columns use `BIGINT` (`i64` integer hundredths of KES, suffix `_cents`), never `FLOAT` or `DOUBLE PRECISION`.

### 2.1 Supply & Catalog
- **`producers`**
  - `id (UUID PK)`, `legal_name`, `onboarding_track` (`DIRECT_FACTORY_GATE` | `AUTHORIZED_DISTRIBUTOR`), `kra_pin (UNIQUE)`, `kebs_aca_verified (BOOL)`, `dispatch_depot_geog (GEOGRAPHY(Point, 4326))`, `settlement_paybill (TEXT NOT NULL)`, `kyb_verified_at (TIMESTAMPTZ)`.
- **`sku_master_catalog`**
  - `id (UUID PK)`, `gtin_barcode (TEXT UNIQUE)`, `producer_id (UUID FK -> producers)`, `is_bulk_parent (BOOL)`, `parent_sku_id (UUID NULL FK -> sku_master_catalog)`, `base_unit_measure (TEXT)` (e.g., `gram`, `ml`, `piece`), `conversion_factor (INTEGER CHECK > 0)` (e.g., `50000` grams per 50 kg sack), `base_wholesale_cents (BIGINT CHECK > 0)`, `non_binding_rrp_cents (BIGINT CHECK > 0)`, `unit_mass_grams (INTEGER)`, `unit_volume_ml (INTEGER)`.

### 2.2 Retailers, Kadogo Inventory & Digital Deni (CAK RLS Protected)
- **`retailers_dukas`**
  - `id (UUID PK)`, `ward_id (UUID FK -> wards)`, `hardware_tier` (`SHOPY_LITE` | `SHOPY_PRO_ANCHOR`), `location_geog (GEOGRAPHY(Point, 4326))`, `plus_code (TEXT NOT NULL)`, `store_assets (JSONB)`, `mpesa_till (TEXT)`, `kra_etims_device_id (TEXT)`, `fulfillment_sla_score (SMALLINT CHECK BETWEEN 0 AND 1000)`, `keystore_pubkey_ed25519 (BYTEA)`.
- **`retailer_inventory_ledger`** *(FORCE ROW LEVEL SECURITY — CAK Section 21(4) Chinese Wall)*
  - `id (UUID PK)`, `retailer_id (UUID FK -> retailers_dukas)`, `sku_id (UUID FK -> sku_master_catalog)`, `batch_code (TEXT)`, `expiry_date (DATE)`, `available_base_units (BIGINT CHECK >= 0)`, `qty_reserved_b2c (BIGINT CHECK >= 0)`, `unit_cogs_cents (BIGINT CHECK > 0)`, `retail_price_cents (BIGINT CHECK > 0)`.
  - **Parent-Child Bulk Deconsolidation Trigger:** Atomically decrements $1$ parent unit and increments `conversion_factor` child *kadogo* base units while preserving exact integer-cent COGS (`unit_cogs_cents = parent_cogs / conversion_factor` with remainder tracking).
  - **RLS Policy:** `USING (retailer_id = current_setting('app.current_retailer_id', true)::uuid)` for all `retailer` role sessions.
- **`digital_deni_ledger`** *(Append-only tab events)*
  - `id (UUID PK)`, `retailer_id (UUID FK)`, `consumer_id (UUID FK)`, `entry_type` (`CREDIT_EXTENDED` | `REPAYMENT` | `ADJUSTMENT`), `amount_cents (BIGINT CHECK <> 0)`, `running_balance_cents (BIGINT CHECK >= 0)`, `sms_reminder_status (TEXT)`, `merkle_leaf_hash (BYTEA)`.

### 2.3 Consumers & Geofenced Locations (ODPC Compliant)
- **`consumers`**
  - `id (UUID PK)`, `msisdn_hash (BYTEA UNIQUE)`, `subject_dek_id (UUID)` (enables DPA Sec. 40 crypto-shredding), `profiling_opt_in (BOOL NOT NULL DEFAULT FALSE)` (unbundled ODPC consent), `purchase_embedding (VECTOR(128) NULL)` (populated **only** when `profiling_opt_in = TRUE`).
- **`consumer_locations`**
  - `id (UUID PK)`, `consumer_id (UUID FK -> consumers)`, `plus_code (TEXT NOT NULL)`, `location_geog (GEOGRAPHY(Point, 4326))`, `vernacular_landmark (TEXT)`, `preferred_duka_ids (UUID[])`.

### 2.4 Orders, Mtaa Wave Dispatch & Tripartite Escrow
- **`dispatch_batches`**
  - `id (UUID PK)`, `ward_id (UUID)`, `rider_id (UUID FK -> ev_riders)`, `wave_window_start (TIMESTAMPTZ)`, `wave_window_end (TIMESTAMPTZ)`, `drop_count (INTEGER)`, `total_mass_grams (INTEGER CHECK <= 230000)`, `total_volume_ml (INTEGER CHECK <= 70000)`, `is_micro_order_wave (BOOL)`.
  - **Constraint:** If any attached `orders_b2c` has `total_cents < 25000`, `drop_count >= 3` at dispatch transition (`CHECK` / trigger enforcement of Anti-Subsidy Micro-Order Gate).
- **`orders_b2c`**
  - `id (UUID PK)`, `consumer_id (UUID FK)`, `retailer_id (UUID FK)`, `dispatch_batch_id (UUID NULL FK)`, `total_cents (BIGINT CHECK > 0)`, `escrow_state (TEXT)`, `mpesa_receipt (TEXT UNIQUE)`, `otp_hash (BYTEA)`, `otp_attempts (SMALLINT DEFAULT 0 CHECK <= 3)`, `delivery_photo_sha256 (BYTEA)`, `delivered_at (TIMESTAMPTZ)`, `idempotency_key (UUID UNIQUE)`.
- **`orders_b2b`**
  - `id (UUID PK)`, `retailer_id (UUID FK)`, `producer_id (UUID FK)`, `credit_facility_id (UUID NULL FK)`, `total_cents (BIGINT CHECK > 0)`, `escrow_state (TEXT)`, `producer_qr_sig (BYTEA)`, `retailer_qr_sig (BYTEA)`, `mpesa_b2b_ref (TEXT)`, `idempotency_key (UUID UNIQUE)`.

### 2.5 Closed-Loop Inventory Credit (CBK NDTCP & ODPC Section 35)
- **`credit_facilities`**
  - `id (UUID PK)`, `retailer_id (UUID FK)`, `ndtcp_partner_id (TEXT)`, `linked_b2b_order_id (UUID NOT NULL UNIQUE FK -> orders_b2b)` *(enforces zero cash loans)*, `principal_cents (BIGINT CHECK > 0)`, `verified_14d_cogs_cents (BIGINT)`, `ratiba_mandate_id (TEXT)`, `shap_reason_codes (JSONB NOT NULL)`, `explanation_en (TEXT NOT NULL)`, `explanation_sw (TEXT NOT NULL)`, `hitl_review_status (TEXT)` (`PENDING_24H` | `APPROVED` | `OVERRIDDEN` | `UPHELD`), `hitl_reviewer_id (UUID NULL)`, `hitl_reviewed_at (TIMESTAMPTZ NULL)`, `crb_reported_at (TIMESTAMPTZ NULL)`.
  - **Constraint:** `principal_cents <= (verified_14d_cogs_cents / 2)` (max 50% cap).
- **`credit_repayments`**
  - `id (UUID PK)`, `credit_facility_id (UUID FK)`, `channel` (`DARAJA_SPLIT_SWEEP` | `MPESA_RATIBA_2100` | `MANUAL_PAYBILL`), `amount_cents (BIGINT CHECK > 0)`, `daraja_tx_ref (TEXT UNIQUE)`, `settled_at (TIMESTAMPTZ)`.

### 2.6 Spatial Telemetry, Disputes & Double-Entry Merkle Ledger
- **`ev_telemetry_logs`** *(TimescaleDB Hypertable partitioned by `recorded_at`)*
  - `recorded_at (TIMESTAMPTZ NOT NULL)`, `rider_id (UUID NOT NULL)`, `location_geog (GEOGRAPHY(Point, 4326))`, `battery_soc_pct (NUMERIC(5,2) CHECK BETWEEN 0 AND 100)`, `payload_grams (INTEGER CHECK BETWEEN 0 AND 230000)`, `oem_type` (`SPIRO_SWAP` | `ROAM_DUAL`).
- **`tripartite_disputes`**
  - `id (UUID PK)`, `order_type` (`B2C` | `B2B`), `order_id (UUID NOT NULL)`, `claimant_role (TEXT)`, `reason_code (TEXT)`, `evidence_photo_sha256 (BYTEA)`, `edge_clip_manifest_hash (BYTEA NULL)`, `resolution_state (TEXT)`, `opened_at (TIMESTAMPTZ)`.
- **`ledger_accounts`**, **`ledger_journals`**, **`ledger_postings`**, **`merkle_audit_chain`**
  - `ledger_postings.amount_cents (BIGINT CHECK <> 0)` with deferred `CONSTRAINT TRIGGER` verifying `SUM(amount_cents) = 0` per `journal_id` at transaction commit.
  - `merkle_audit_chain`: `seq_no (BIGINT PK GENERATED ALWAYS AS IDENTITY)`, `prev_hash (BYTEA NOT NULL)`, `leaf_hash (BYTEA UNIQUE NOT NULL)`, `ed25519_sig (BYTEA NOT NULL)`.
