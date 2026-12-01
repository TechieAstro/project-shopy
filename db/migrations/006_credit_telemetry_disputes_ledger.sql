-- 006_credit_telemetry_disputes_ledger.sql
-- Closed-Loop Inventory Credit (ODPC Sec 35), TimescaleDB EV Telemetry, Disputes, and Double-Entry Merkle Ledger.

CREATE TABLE IF NOT EXISTS credit_facilities (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    retailer_id             UUID NOT NULL REFERENCES retailers_dukas(id) ON DELETE RESTRICT,
    ndtcp_partner_id        TEXT NOT NULL,
    linked_b2b_order_id     UUID NOT NULL UNIQUE REFERENCES orders_b2b(id) ON DELETE RESTRICT,
    principal_cents         BIGINT NOT NULL CHECK (principal_cents > 0),
    verified_14d_cogs_cents BIGINT NOT NULL CHECK (verified_14d_cogs_cents > 0),
    ratiba_mandate_id       TEXT,
    shap_reason_codes       JSONB NOT NULL,
    explanation_en          TEXT NOT NULL CHECK (length(trim(explanation_en)) > 0),
    explanation_sw          TEXT NOT NULL CHECK (length(trim(explanation_sw)) > 0),
    hitl_review_status      TEXT NOT NULL DEFAULT 'PENDING_24H' CHECK (
        hitl_review_status IN ('PENDING_24H', 'APPROVED', 'OVERRIDDEN', 'UPHELD')
    ),
    hitl_reviewer_id        UUID,
    hitl_reviewed_at        TIMESTAMPTZ,
    crb_reported_at         TIMESTAMPTZ,
    created_at              TIMESTAMPTZ NOT NULL DEFAULT now(),
    CONSTRAINT chk_closed_loop_50pct_cap CHECK (
        principal_cents <= (verified_14d_cogs_cents / 2)
    ),
    CONSTRAINT chk_shap_is_object CHECK (jsonb_typeof(shap_reason_codes) = 'object')
);

DO $$
BEGIN
    IF NOT EXISTS (
        SELECT 1 FROM pg_constraint WHERE conname = 'fk_orders_b2b_credit_facility'
    ) THEN
        ALTER TABLE orders_b2b
            ADD CONSTRAINT fk_orders_b2b_credit_facility
            FOREIGN KEY (credit_facility_id) REFERENCES credit_facilities(id) ON DELETE RESTRICT;
    END IF;
END
$$;

CREATE TABLE IF NOT EXISTS credit_repayments (
    id                  UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    credit_facility_id  UUID NOT NULL REFERENCES credit_facilities(id) ON DELETE RESTRICT,
    channel             TEXT NOT NULL CHECK (channel IN ('DARAJA_SPLIT_SWEEP', 'MPESA_RATIBA_2100', 'MANUAL_PAYBILL')),
    amount_cents        BIGINT NOT NULL CHECK (amount_cents > 0),
    daraja_tx_ref       TEXT NOT NULL UNIQUE,
    settled_at          TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- TimescaleDB Hypertable for EV Telemetry
CREATE TABLE IF NOT EXISTS ev_telemetry_logs (
    recorded_at     TIMESTAMPTZ NOT NULL,
    rider_id        UUID NOT NULL REFERENCES ev_riders(id) ON DELETE RESTRICT,
    location_geog   GEOGRAPHY(Point, 4326) NOT NULL,
    battery_soc_pct NUMERIC(5,2) NOT NULL CHECK (battery_soc_pct >= 0.00 AND battery_soc_pct <= 100.00),
    payload_grams   INTEGER NOT NULL CHECK (payload_grams >= 0 AND payload_grams <= 230000),
    oem_type        TEXT NOT NULL CHECK (oem_type IN ('SPIRO_SWAP', 'ROAM_DUAL'))
);

SELECT create_hypertable('ev_telemetry_logs', 'recorded_at', if_not_exists => TRUE);
CREATE INDEX IF NOT EXISTS idx_ev_telemetry_rider_time ON ev_telemetry_logs (rider_id, recorded_at DESC);

CREATE TABLE IF NOT EXISTS tripartite_disputes (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    order_type              TEXT NOT NULL CHECK (order_type IN ('B2C', 'B2B')),
    order_id                UUID NOT NULL,
    claimant_role           TEXT NOT NULL CHECK (claimant_role IN ('CONSUMER', 'RETAILER', 'PRODUCER', 'RIDER')),
    reason_code             TEXT NOT NULL,
    evidence_photo_sha256   BYTEA NOT NULL CHECK (octet_length(evidence_photo_sha256) = 32),
    edge_clip_manifest_hash BYTEA CHECK (edge_clip_manifest_hash IS NULL OR octet_length(edge_clip_manifest_hash) = 32),
    resolution_state        TEXT NOT NULL DEFAULT 'OPEN' CHECK (
        resolution_state IN ('OPEN', 'UNDER_REVIEW', 'REFUND_APPROVED', 'REJECTED', 'CLOSED')
    ),
    opened_at               TIMESTAMPTZ NOT NULL DEFAULT now(),
    resolved_at             TIMESTAMPTZ
);

-- Double-Entry Integer-Cent Financial Ledger & Merkle Audit Chain
CREATE TABLE IF NOT EXISTS ledger_accounts (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    account_code    TEXT NOT NULL UNIQUE,
    account_type    TEXT NOT NULL CHECK (account_type IN ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'EXPENSE')),
    owner_entity_id UUID,
    is_producer_settlement BOOLEAN NOT NULL DEFAULT FALSE,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE IF NOT EXISTS ledger_journals (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    idempotency_key UUID NOT NULL UNIQUE,
    reference_type  TEXT NOT NULL,
    reference_id    UUID NOT NULL,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE IF NOT EXISTS ledger_postings (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    journal_id      UUID NOT NULL REFERENCES ledger_journals(id) ON DELETE RESTRICT,
    account_id      UUID NOT NULL REFERENCES ledger_accounts(id) ON DELETE RESTRICT,
    amount_cents    BIGINT NOT NULL CHECK (amount_cents <> 0),
    created_at      TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_ledger_postings_journal ON ledger_postings (journal_id);
CREATE INDEX IF NOT EXISTS idx_ledger_postings_account ON ledger_postings (account_id);

-- Deferred constraint trigger enforcing SUM(amount_cents) = 0 per journal at COMMIT
CREATE OR REPLACE FUNCTION shopy_verify_journal_zero_sum()
RETURNS TRIGGER
LANGUAGE plpgsql
AS $$
DECLARE
    v_jid       UUID;
    v_sum       BIGINT;
    v_cnt       BIGINT;
BEGIN
    v_jid := COALESCE(NEW.journal_id, OLD.journal_id);
    SELECT COALESCE(SUM(amount_cents), 0), COUNT(*)
    INTO v_sum, v_cnt
    FROM ledger_postings
    WHERE journal_id = v_jid;

    IF v_cnt < 2 OR v_sum <> 0 THEN
        RAISE EXCEPTION 'Double-entry invariant violated for journal %: count=%, sum_cents=%',
            v_jid, v_cnt, v_sum;
    END IF;
    RETURN NULL;
END;
$$;

DROP TRIGGER IF EXISTS trg_ledger_postings_zero_sum ON ledger_postings;
CREATE CONSTRAINT TRIGGER trg_ledger_postings_zero_sum
    AFTER INSERT OR UPDATE OR DELETE ON ledger_postings
    DEFERRABLE INITIALLY DEFERRED
    FOR EACH ROW EXECUTE FUNCTION shopy_verify_journal_zero_sum();

CREATE TABLE IF NOT EXISTS merkle_audit_chain (
    seq_no      BIGINT PRIMARY KEY GENERATED ALWAYS AS IDENTITY,
    prev_hash   BYTEA NOT NULL CHECK (octet_length(prev_hash) = 32),
    leaf_hash   BYTEA NOT NULL UNIQUE CHECK (octet_length(leaf_hash) = 32),
    ed25519_sig BYTEA NOT NULL CHECK (octet_length(ed25519_sig) = 64),
    payload_ref UUID,
    recorded_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

DROP TRIGGER IF EXISTS trg_merkle_audit_append_only ON merkle_audit_chain;
CREATE TRIGGER trg_merkle_audit_append_only
    BEFORE UPDATE OR DELETE ON merkle_audit_chain
    FOR EACH ROW EXECUTE FUNCTION shopy_forbid_append_only_mutation();
