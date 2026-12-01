-- 005_orders_dispatch_escrow_state_machines.sql
-- Mtaa Wave Dispatch Batches, B2C/B2B Orders, Hard Anti-Subsidy Gate, and Escrow FSM Triggers.

CREATE TABLE IF NOT EXISTS dispatch_batches (
    id                  UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    ward_id             UUID NOT NULL REFERENCES wards(id) ON DELETE RESTRICT,
    rider_id            UUID NOT NULL REFERENCES ev_riders(id) ON DELETE RESTRICT,
    wave_window_start   TIMESTAMPTZ NOT NULL,
    wave_window_end     TIMESTAMPTZ NOT NULL,
    drop_count          INTEGER NOT NULL DEFAULT 0 CHECK (drop_count >= 0),
    total_mass_grams    INTEGER NOT NULL DEFAULT 0 CHECK (total_mass_grams >= 0 AND total_mass_grams <= 230000),
    total_volume_ml     INTEGER NOT NULL DEFAULT 0 CHECK (total_volume_ml >= 0 AND total_volume_ml <= 70000),
    is_micro_order_wave BOOLEAN NOT NULL DEFAULT FALSE,
    created_at          TIMESTAMPTZ NOT NULL DEFAULT now(),
    CONSTRAINT chk_wave_window_30m CHECK (
        wave_window_end > wave_window_start AND
        (wave_window_end - wave_window_start) <= INTERVAL '30 minutes'
    )
);

CREATE TABLE IF NOT EXISTS orders_b2c (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    consumer_id             UUID NOT NULL REFERENCES consumers(id) ON DELETE RESTRICT,
    retailer_id             UUID NOT NULL REFERENCES retailers_dukas(id) ON DELETE RESTRICT,
    dispatch_batch_id       UUID REFERENCES dispatch_batches(id) ON DELETE RESTRICT,
    total_cents             BIGINT NOT NULL CHECK (total_cents > 0),
    escrow_state            TEXT NOT NULL DEFAULT 'CREATED' CHECK (
        escrow_state IN ('CREATED', 'ESCROW_LOCKED', 'WAVED_DISPATCHED', 'SETTLED', 'DISPUTE_30M', 'REFUNDED', 'CANCELLED')
    ),
    mpesa_receipt           TEXT UNIQUE,
    otp_hash                BYTEA CHECK (otp_hash IS NULL OR octet_length(otp_hash) = 32),
    otp_attempts            SMALLINT NOT NULL DEFAULT 0 CHECK (otp_attempts BETWEEN 0 AND 3),
    delivery_photo_sha256   BYTEA CHECK (delivery_photo_sha256 IS NULL OR octet_length(delivery_photo_sha256) = 32),
    delivered_at            TIMESTAMPTZ,
    idempotency_key         UUID NOT NULL UNIQUE,
    created_at              TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at              TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_orders_b2c_retailer ON orders_b2c (retailer_id, escrow_state);
CREATE INDEX IF NOT EXISTS idx_orders_b2c_batch ON orders_b2c (dispatch_batch_id) WHERE dispatch_batch_id IS NOT NULL;

CREATE TABLE IF NOT EXISTS orders_b2b (
    id                  UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    retailer_id         UUID NOT NULL REFERENCES retailers_dukas(id) ON DELETE RESTRICT,
    producer_id         UUID NOT NULL REFERENCES producers(id) ON DELETE RESTRICT,
    credit_facility_id  UUID, -- FK added in 006 after credit_facilities creation
    total_cents         BIGINT NOT NULL CHECK (total_cents > 0),
    escrow_state        TEXT NOT NULL DEFAULT 'CREATED' CHECK (
        escrow_state IN ('CREATED', 'ESCROW_LOCKED', 'IN_TRANSIT', 'SETTLED', 'DISPUTED', 'REFUNDED', 'CANCELLED')
    ),
    producer_qr_sig     BYTEA CHECK (producer_qr_sig IS NULL OR octet_length(producer_qr_sig) = 64),
    retailer_qr_sig     BYTEA CHECK (retailer_qr_sig IS NULL OR octet_length(retailer_qr_sig) = 64),
    mpesa_b2b_ref       TEXT UNIQUE,
    idempotency_key     UUID NOT NULL UNIQUE,
    created_at          TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at          TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- B2C Escrow Finite State Machine & Hard Anti-Subsidy Micro-Order Gate Trigger
CREATE OR REPLACE FUNCTION shopy_enforce_b2c_escrow_fsm()
RETURNS TRIGGER
LANGUAGE plpgsql
AS $$
DECLARE
    v_batch dispatch_batches%ROWTYPE;
BEGIN
    IF TG_OP = 'INSERT' THEN
        IF NEW.escrow_state <> 'CREATED' THEN
            RAISE EXCEPTION 'New B2C order must start in CREATED state, got %', NEW.escrow_state;
        END IF;
        RETURN NEW;
    END IF;

    IF NEW.total_cents <> OLD.total_cents THEN
        RAISE EXCEPTION 'B2C order total_cents is immutable once created';
    END IF;

    IF NEW.escrow_state = OLD.escrow_state THEN
        NEW.updated_at := now();
        RETURN NEW;
    END IF;

    -- Allowed transitions
    IF OLD.escrow_state = 'CREATED' AND NEW.escrow_state IN ('ESCROW_LOCKED', 'CANCELLED') THEN
        IF NEW.escrow_state = 'ESCROW_LOCKED' AND NEW.mpesa_receipt IS NULL THEN
            RAISE EXCEPTION 'Cannot lock B2C escrow without verified mpesa_receipt';
        END IF;
    ELSIF OLD.escrow_state = 'ESCROW_LOCKED' AND NEW.escrow_state IN ('WAVED_DISPATCHED', 'CANCELLED') THEN
        IF NEW.escrow_state = 'WAVED_DISPATCHED' THEN
            IF NEW.dispatch_batch_id IS NULL THEN
                RAISE EXCEPTION 'Cannot dispatch B2C order without dispatch_batch_id';
            END IF;
            SELECT * INTO v_batch FROM dispatch_batches WHERE id = NEW.dispatch_batch_id;
            IF NOT FOUND THEN
                RAISE EXCEPTION 'Dispatch batch % not found', NEW.dispatch_batch_id;
            END IF;
            -- Hard Anti-Subsidy Micro-Order Gate (< KES 250.00 = 25000 integer cents)
            IF NEW.total_cents < 25000 THEN
                IF v_batch.is_micro_order_wave IS NOT TRUE OR v_batch.drop_count < 3 THEN
                    RAISE EXCEPTION 'Hard Anti-Subsidy Gate violation: sub-KES 250 order (% cents) requires Mtaa Wave batch with >= 3 drops (got drop_count=%, wave=%)',
                        NEW.total_cents, v_batch.drop_count, v_batch.is_micro_order_wave;
                END IF;
            END IF;
        END IF;
    ELSIF OLD.escrow_state = 'WAVED_DISPATCHED' AND NEW.escrow_state = 'SETTLED' THEN
        IF NEW.otp_hash IS NULL OR NEW.delivery_photo_sha256 IS NULL OR NEW.delivered_at IS NULL THEN
            RAISE EXCEPTION 'B2C settlement requires verified 4-digit OTP hash, delivery photo SHA-256, and timestamp';
        END IF;
    ELSIF OLD.escrow_state = 'SETTLED' AND NEW.escrow_state = 'DISPUTE_30M' THEN
        IF NEW.delivered_at IS NULL OR (now() - NEW.delivered_at) > INTERVAL '30 minutes' THEN
            RAISE EXCEPTION 'B2C 30-minute dispute window expired';
        END IF;
    ELSIF OLD.escrow_state = 'DISPUTE_30M' AND NEW.escrow_state IN ('REFUNDED', 'SETTLED') THEN
        NULL;
    ELSE
        RAISE EXCEPTION 'Illegal B2C escrow transition: % -> %', OLD.escrow_state, NEW.escrow_state;
    END IF;

    NEW.updated_at := now();
    RETURN NEW;
END;
$$;

DROP TRIGGER IF EXISTS trg_orders_b2c_escrow_fsm ON orders_b2c;
CREATE TRIGGER trg_orders_b2c_escrow_fsm
    BEFORE INSERT OR UPDATE ON orders_b2c
    FOR EACH ROW EXECUTE FUNCTION shopy_enforce_b2c_escrow_fsm();

-- B2B Escrow Finite State Machine & Dual-QR Handshake Trigger
CREATE OR REPLACE FUNCTION shopy_enforce_b2b_escrow_fsm()
RETURNS TRIGGER
LANGUAGE plpgsql
AS $$
BEGIN
    IF TG_OP = 'INSERT' THEN
        IF NEW.escrow_state <> 'CREATED' THEN
            RAISE EXCEPTION 'New B2B order must start in CREATED state, got %', NEW.escrow_state;
        END IF;
        RETURN NEW;
    END IF;

    IF NEW.total_cents <> OLD.total_cents THEN
        RAISE EXCEPTION 'B2B order total_cents is immutable once created';
    END IF;

    IF NEW.escrow_state = OLD.escrow_state THEN
        NEW.updated_at := now();
        RETURN NEW;
    END IF;

    IF OLD.escrow_state = 'CREATED' AND NEW.escrow_state IN ('ESCROW_LOCKED', 'CANCELLED') THEN
        IF NEW.escrow_state = 'ESCROW_LOCKED' AND NEW.credit_facility_id IS NULL AND NEW.mpesa_b2b_ref IS NULL THEN
            RAISE EXCEPTION 'B2B escrow lock requires verified M-PESA B2B ref or approved closed-loop credit_facility_id';
        END IF;
    ELSIF OLD.escrow_state = 'ESCROW_LOCKED' AND NEW.escrow_state IN ('IN_TRANSIT', 'CANCELLED') THEN
        NULL;
    ELSIF OLD.escrow_state = 'IN_TRANSIT' AND NEW.escrow_state IN ('SETTLED', 'DISPUTED') THEN
        IF NEW.escrow_state = 'SETTLED' AND (NEW.producer_qr_sig IS NULL OR NEW.retailer_qr_sig IS NULL) THEN
            RAISE EXCEPTION 'B2B settlement requires Dual QR-Handshake (both producer_qr_sig and retailer_qr_sig)';
        END IF;
    ELSIF OLD.escrow_state = 'DISPUTED' AND NEW.escrow_state IN ('REFUNDED', 'SETTLED') THEN
        NULL;
    ELSE
        RAISE EXCEPTION 'Illegal B2B escrow transition: % -> %', OLD.escrow_state, NEW.escrow_state;
    END IF;

    NEW.updated_at := now();
    RETURN NEW;
END;
$$;

DROP TRIGGER IF EXISTS trg_orders_b2b_escrow_fsm ON orders_b2b;
CREATE TRIGGER trg_orders_b2b_escrow_fsm
    BEFORE INSERT OR UPDATE ON orders_b2b
    FOR EACH ROW EXECUTE FUNCTION shopy_enforce_b2b_escrow_fsm();
