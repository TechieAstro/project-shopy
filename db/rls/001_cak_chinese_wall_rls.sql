-- 001_cak_chinese_wall_rls.sql
-- Row-Level Security (RLS) enforcing the CAK Cap. 504 Section 21(4) Chinese Wall
-- and tenant isolation across merchant, consumer, producer, and internal engine roles.

-- Grant base schema usage
GRANT USAGE ON SCHEMA public TO
    shopy_retailer_app, shopy_consumer_app, shopy_producer_app,
    shopy_routing_engine, shopy_ledger_engine, shopy_control_tower;

-- Reference/catalog read grants
GRANT SELECT ON wards, producers, sku_master_catalog, retailers_dukas TO
    shopy_retailer_app, shopy_consumer_app, shopy_producer_app,
    shopy_routing_engine, shopy_ledger_engine, shopy_control_tower;

-- Merchant role grants (strictly scoped by FORCE RLS below)
GRANT SELECT, INSERT, UPDATE, DELETE ON retailer_inventory_ledger TO shopy_retailer_app;
GRANT EXECUTE ON FUNCTION shopy_deconsolidate_bulk_pack(UUID, UUID, UUID, BIGINT, BIGINT) TO shopy_retailer_app;
GRANT SELECT, INSERT ON digital_deni_ledger TO shopy_retailer_app;
GRANT SELECT ON orders_b2c, orders_b2b, credit_facilities TO shopy_retailer_app;

-- Consumer & Routing read access (never exposed back to rival merchant sessions)
GRANT SELECT ON retailer_inventory_ledger TO shopy_consumer_app, shopy_routing_engine, shopy_control_tower;
GRANT SELECT ON consumers, consumer_locations, orders_b2c, dispatch_batches TO shopy_consumer_app, shopy_routing_engine, shopy_control_tower;

-- Producer role: explicitly DENIED direct access to retailer_inventory_ledger (cannot police duka retail prices)
REVOKE ALL ON retailer_inventory_ledger FROM shopy_producer_app;
GRANT SELECT ON orders_b2b TO shopy_producer_app;

-- Safe ward-level aggregate view for Producers (volume & stockout count only, ZERO retail prices)
CREATE OR REPLACE VIEW v_producer_ward_sellthrough AS
SELECT
    o.producer_id,
    d.ward_id,
    date_trunc('day', o.created_at) AS order_day,
    COUNT(o.id) AS b2b_order_count,
    SUM(o.total_cents) AS wholesale_volume_cents
FROM orders_b2b o
JOIN retailers_dukas d ON d.id = o.retailer_id
WHERE o.escrow_state IN ('ESCROW_LOCKED', 'IN_TRANSIT', 'SETTLED')
GROUP BY o.producer_id, d.ward_id, date_trunc('day', o.created_at);

GRANT SELECT ON v_producer_ward_sellthrough TO shopy_producer_app;

-- Enable & FORCE RLS on merchant-sensitive tables
ALTER TABLE retailer_inventory_ledger ENABLE ROW LEVEL SECURITY;
ALTER TABLE retailer_inventory_ledger FORCE ROW LEVEL SECURITY;

ALTER TABLE digital_deni_ledger ENABLE ROW LEVEL SECURITY;
ALTER TABLE digital_deni_ledger FORCE ROW LEVEL SECURITY;

ALTER TABLE orders_b2c ENABLE ROW LEVEL SECURITY;
ALTER TABLE orders_b2c FORCE ROW LEVEL SECURITY;

ALTER TABLE orders_b2b ENABLE ROW LEVEL SECURITY;
ALTER TABLE orders_b2b FORCE ROW LEVEL SECURITY;

ALTER TABLE credit_facilities ENABLE ROW LEVEL SECURITY;
ALTER TABLE credit_facilities FORCE ROW LEVEL SECURITY;

-- CAK Section 21(4) Chinese Wall: Merchant can ONLY see/mutate their own retailer_id rows.
-- Fail-closed when app.current_retailer_id is unset or empty.
DROP POLICY IF EXISTS p_inv_retailer_isolation ON retailer_inventory_ledger;
CREATE POLICY p_inv_retailer_isolation ON retailer_inventory_ledger
    FOR ALL
    TO shopy_retailer_app
    USING (retailer_id = NULLIF(current_setting('app.current_retailer_id', true), '')::uuid)
    WITH CHECK (retailer_id = NULLIF(current_setting('app.current_retailer_id', true), '')::uuid);

DROP POLICY IF EXISTS p_inv_platform_read ON retailer_inventory_ledger;
CREATE POLICY p_inv_platform_read ON retailer_inventory_ledger
    FOR SELECT
    TO shopy_consumer_app, shopy_routing_engine, shopy_control_tower
    USING (TRUE);

DROP POLICY IF EXISTS p_deni_retailer_isolation ON digital_deni_ledger;
CREATE POLICY p_deni_retailer_isolation ON digital_deni_ledger
    FOR ALL
    TO shopy_retailer_app
    USING (retailer_id = NULLIF(current_setting('app.current_retailer_id', true), '')::uuid)
    WITH CHECK (retailer_id = NULLIF(current_setting('app.current_retailer_id', true), '')::uuid);

DROP POLICY IF EXISTS p_orders_b2c_retailer_isolation ON orders_b2c;
CREATE POLICY p_orders_b2c_retailer_isolation ON orders_b2c
    FOR SELECT
    TO shopy_retailer_app
    USING (retailer_id = NULLIF(current_setting('app.current_retailer_id', true), '')::uuid);

DROP POLICY IF EXISTS p_orders_b2c_platform ON orders_b2c;
CREATE POLICY p_orders_b2c_platform ON orders_b2c
    FOR SELECT
    TO shopy_consumer_app, shopy_routing_engine, shopy_control_tower
    USING (TRUE);

DROP POLICY IF EXISTS p_orders_b2b_retailer_isolation ON orders_b2b;
CREATE POLICY p_orders_b2b_retailer_isolation ON orders_b2b
    FOR SELECT
    TO shopy_retailer_app
    USING (retailer_id = NULLIF(current_setting('app.current_retailer_id', true), '')::uuid);

DROP POLICY IF EXISTS p_orders_b2b_producer_isolation ON orders_b2b;
CREATE POLICY p_orders_b2b_producer_isolation ON orders_b2b
    FOR SELECT
    TO shopy_producer_app
    USING (producer_id = NULLIF(current_setting('app.current_producer_id', true), '')::uuid);

DROP POLICY IF EXISTS p_credit_retailer_isolation ON credit_facilities;
CREATE POLICY p_credit_retailer_isolation ON credit_facilities
    FOR SELECT
    TO shopy_retailer_app
    USING (retailer_id = NULLIF(current_setting('app.current_retailer_id', true), '')::uuid);
