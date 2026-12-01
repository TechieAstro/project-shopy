-- 004_inventory_kadogo_and_deni.sql
-- Retailer Inventory Ledger (FIFO expiry + Kadogo Parent-Child Deconsolidation) and Digital Deni Ledger.

CREATE TABLE IF NOT EXISTS retailer_inventory_ledger (
    id                          UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    retailer_id                 UUID NOT NULL REFERENCES retailers_dukas(id) ON DELETE RESTRICT,
    sku_id                      UUID NOT NULL REFERENCES sku_master_catalog(id) ON DELETE RESTRICT,
    batch_code                  TEXT NOT NULL,
    expiry_date                 DATE NOT NULL,
    available_base_units        BIGINT NOT NULL DEFAULT 0 CHECK (available_base_units >= 0),
    qty_reserved_b2c            BIGINT NOT NULL DEFAULT 0 CHECK (qty_reserved_b2c >= 0),
    unit_cogs_cents             BIGINT NOT NULL CHECK (unit_cogs_cents > 0),
    cogs_remainder_cents        BIGINT NOT NULL DEFAULT 0 CHECK (cogs_remainder_cents >= 0),
    retail_price_cents          BIGINT NOT NULL CHECK (retail_price_cents > 0),
    updated_at                  TIMESTAMPTZ NOT NULL DEFAULT now(),
    CONSTRAINT chk_reserved_le_available CHECK (qty_reserved_b2c <= available_base_units),
    CONSTRAINT uq_retailer_sku_batch UNIQUE (retailer_id, sku_id, batch_code)
);

CREATE INDEX IF NOT EXISTS idx_inv_fifo
    ON retailer_inventory_ledger (retailer_id, sku_id, expiry_date ASC)
    WHERE available_base_units > qty_reserved_b2c;

-- Atomic Parent-Child Kadogo Deconsolidation Function:
-- Converts p_parent_packs of a bulk parent SKU into (p_parent_packs * conversion_factor)
-- fractional child base units while conserving integer-cent COGS (unit_cogs_cents + remainder).
CREATE OR REPLACE FUNCTION shopy_deconsolidate_bulk_pack(
    p_retailer_id       UUID,
    p_parent_ledger_id  UUID,
    p_child_sku_id      UUID,
    p_parent_packs      BIGINT,
    p_child_retail_cents BIGINT
)
RETURNS UUID
LANGUAGE plpgsql
SECURITY INVOKER
AS $$
DECLARE
    v_parent_row        retailer_inventory_ledger%ROWTYPE;
    v_parent_sku        sku_master_catalog%ROWTYPE;
    v_child_sku         sku_master_catalog%ROWTYPE;
    v_total_parent_cogs BIGINT;
    v_total_child_units BIGINT;
    v_child_unit_cogs   BIGINT;
    v_remainder_cents   BIGINT;
    v_child_ledger_id   UUID;
BEGIN
    IF p_parent_packs <= 0 OR p_child_retail_cents <= 0 THEN
        RAISE EXCEPTION 'Invalid pack count or retail price: packs=%, price=%',
            p_parent_packs, p_child_retail_cents;
    END IF;

    SELECT * INTO v_parent_row
    FROM retailer_inventory_ledger
    WHERE id = p_parent_ledger_id AND retailer_id = p_retailer_id
    FOR UPDATE;

    IF NOT FOUND THEN
        RAISE EXCEPTION 'Parent inventory batch % not found for retailer %',
            p_parent_ledger_id, p_retailer_id;
    END IF;

    IF (v_parent_row.available_base_units - v_parent_row.qty_reserved_b2c) < p_parent_packs THEN
        RAISE EXCEPTION 'Insufficient unreserved bulk parent units: available=%, reserved=%, requested=%',
            v_parent_row.available_base_units, v_parent_row.qty_reserved_b2c, p_parent_packs;
    END IF;

    SELECT * INTO v_parent_sku FROM sku_master_catalog WHERE id = v_parent_row.sku_id;
    SELECT * INTO v_child_sku  FROM sku_master_catalog WHERE id = p_child_sku_id;

    IF NOT FOUND OR v_parent_sku.is_bulk_parent IS NOT TRUE OR v_child_sku.parent_sku_id IS DISTINCT FROM v_parent_sku.id THEN
        RAISE EXCEPTION 'Invalid parent-child SKU hierarchy: parent_sku=%, child_sku=%',
            v_parent_row.sku_id, p_child_sku_id;
    END IF;

    v_total_parent_cogs := p_parent_packs * v_parent_row.unit_cogs_cents;
    v_total_child_units := p_parent_packs * v_child_sku.conversion_factor::BIGINT;
    v_child_unit_cogs   := v_total_parent_cogs / v_total_child_units;
    v_remainder_cents   := v_total_parent_cogs % v_total_child_units;

    IF v_child_unit_cogs <= 0 THEN
        RAISE EXCEPTION 'Deconsolidated child integer-cent COGS underflow (< 1 cent): total_cogs=%, child_units=%',
            v_total_parent_cogs, v_total_child_units;
    END IF;

    UPDATE retailer_inventory_ledger
    SET available_base_units = available_base_units - p_parent_packs,
        updated_at = now()
    WHERE id = v_parent_row.id;

    INSERT INTO retailer_inventory_ledger (
        retailer_id,
        sku_id,
        batch_code,
        expiry_date,
        available_base_units,
        qty_reserved_b2c,
        unit_cogs_cents,
        cogs_remainder_cents,
        retail_price_cents
    )
    VALUES (
        p_retailer_id,
        p_child_sku_id,
        v_parent_row.batch_code || ':KADOGO',
        v_parent_row.expiry_date,
        v_total_child_units,
        0,
        v_child_unit_cogs,
        v_remainder_cents,
        p_child_retail_cents
    )
    ON CONFLICT (retailer_id, sku_id, batch_code) DO UPDATE
    SET available_base_units = retailer_inventory_ledger.available_base_units + EXCLUDED.available_base_units,
        cogs_remainder_cents = retailer_inventory_ledger.cogs_remainder_cents + EXCLUDED.cogs_remainder_cents,
        retail_price_cents = EXCLUDED.retail_price_cents,
        updated_at = now()
    RETURNING id INTO v_child_ledger_id;

    RETURN v_child_ledger_id;
END;
$$;

-- Digital Deni Customer Tab Ledger (Append-Only)
CREATE TABLE IF NOT EXISTS digital_deni_ledger (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    retailer_id             UUID NOT NULL REFERENCES retailers_dukas(id) ON DELETE RESTRICT,
    consumer_id             UUID NOT NULL REFERENCES consumers(id) ON DELETE RESTRICT,
    entry_type              TEXT NOT NULL CHECK (entry_type IN ('CREDIT_EXTENDED', 'REPAYMENT', 'ADJUSTMENT')),
    amount_cents            BIGINT NOT NULL CHECK (amount_cents <> 0),
    running_balance_cents   BIGINT NOT NULL CHECK (running_balance_cents >= 0),
    sms_reminder_status     TEXT NOT NULL DEFAULT 'PENDING',
    merkle_leaf_hash        BYTEA NOT NULL CHECK (octet_length(merkle_leaf_hash) = 32),
    created_at              TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_deni_retailer_consumer
    ON digital_deni_ledger (retailer_id, consumer_id, created_at DESC);

CREATE OR REPLACE FUNCTION shopy_forbid_append_only_mutation()
RETURNS TRIGGER
LANGUAGE plpgsql
AS $$
BEGIN
    RAISE EXCEPTION 'Table % is strictly append-only; UPDATE and DELETE are forbidden', TG_TABLE_NAME;
END;
$$;

DROP TRIGGER IF EXISTS trg_digital_deni_append_only ON digital_deni_ledger;
CREATE TRIGGER trg_digital_deni_append_only
    BEFORE UPDATE OR DELETE ON digital_deni_ledger
    FOR EACH ROW EXECUTE FUNCTION shopy_forbid_append_only_mutation();
