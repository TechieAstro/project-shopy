-- 001_schema_rls_kadogo_tests.sql
-- Comprehensive pgTAP unit test suite verifying extensions, spatial queries,
-- CAK Sec 21(4) RLS Chinese Wall, Kadogo integer-cent deconsolidation,
-- Hard Anti-Subsidy Micro-Order Gate, Escrow FSMs, Double-Entry zero-sum,
-- ODPC constraints, and TimescaleDB hypertable.

BEGIN;

SELECT plan(35);

-- 1. Required Extensions
SELECT has_extension('postgis', 'PostGIS extension must be installed');
SELECT has_extension('timescaledb', 'TimescaleDB extension must be installed');
SELECT has_extension('vector', 'pgvector extension must be installed');
SELECT has_extension('pgtap', 'pgTAP extension must be installed');

-- 2. Required Core Tables
SELECT has_table('producers');
SELECT has_table('sku_master_catalog');
SELECT has_table('retailers_dukas');
SELECT has_table('retailer_inventory_ledger');
SELECT has_table('digital_deni_ledger');
SELECT has_table('consumers');
SELECT has_table('consumer_locations');
SELECT has_table('orders_b2b');
SELECT has_table('orders_b2c');
SELECT has_table('dispatch_batches');
SELECT has_table('credit_facilities');
SELECT has_table('credit_repayments');
SELECT has_table('ev_telemetry_logs');
SELECT has_table('tripartite_disputes');
SELECT has_table('merkle_audit_chain');

-- 3. TimescaleDB Hypertable verification
SELECT is(
    (SELECT count(*)::int FROM timescaledb_information.hypertables WHERE hypertable_name = 'ev_telemetry_logs'),
    1,
    'ev_telemetry_logs must be registered as a TimescaleDB hypertable'
);

-- Setup deterministic fixture entities inside test transaction
INSERT INTO retailers_dukas (id, ward_id, shop_name, hardware_tier, location_geog, plus_code, mpesa_till)
VALUES
(
    '44444444-4444-4444-8444-444444444401',
    '11111111-1111-4111-8111-111111111111',
    'Mama Njeri Duka A',
    'SHOPY_PRO_ANCHOR',
    ST_GeogFromText('POINT(36.8920 -1.2140)'),
    '6GCRQVPQ+9R',
    '5100001'
),
(
    '44444444-4444-4444-8444-444444444402',
    '11111111-1111-4111-8111-111111111111',
    'Baba Kevin Duka B',
    'SHOPY_LITE',
    ST_GeogFromText('POINT(36.8950 -1.2130)'),
    '6GCRQVPR+PQ',
    '5100002'
);

-- 4. PostGIS Spatial Query: Duka A lies inside Zimmerman Ward polygon and distance to Duka B is ~350m
SELECT ok(
    (SELECT ST_Covers(w.boundary_geog, d.location_geog)
     FROM wards w, retailers_dukas d
     WHERE w.id = '11111111-1111-4111-8111-111111111111'
       AND d.id = '44444444-4444-4444-8444-444444444401'),
    'PostGIS ST_Covers verifies Duka A resides inside Zimmerman Ward polygon'
);

SELECT ok(
    (SELECT ST_Distance(a.location_geog, b.location_geog) BETWEEN 250.0 AND 450.0
     FROM retailers_dukas a, retailers_dukas b
     WHERE a.id = '44444444-4444-4444-8444-444444444401'
       AND b.id = '44444444-4444-4444-8444-444444444402'),
    'PostGIS ST_Distance computes accurate Zimmerman inter-duka distance (~350m)'
);

-- 5. ODPC Unbundled Profiling Constraint: Reject embedding when profiling_opt_in = FALSE
SELECT throws_ok(
    $$INSERT INTO consumers (id, msisdn_hash, subject_dek_id, profiling_opt_in, purchase_embedding)
      VALUES (
          '55555555-5555-4555-8555-555555555501',
          digest('254700000001', 'sha256'),
          gen_random_uuid(),
          FALSE,
          array_fill(0.1, ARRAY[128])::vector
      )$$,
    '23514',
    NULL,
    'ODPC constraint forbids storing pgvector embeddings when profiling_opt_in = FALSE'
);

INSERT INTO consumers (id, msisdn_hash, subject_dek_id, profiling_opt_in, purchase_embedding)
VALUES (
    '55555555-5555-4555-8555-555555555501',
    digest('254700000001', 'sha256'),
    gen_random_uuid(),
    TRUE,
    array_fill(0.1, ARRAY[128])::vector
);

-- 6. Parent-Child Kadogo Bulk Deconsolidation + Integer-Cent COGS Conservation
INSERT INTO retailer_inventory_ledger (
    id, retailer_id, sku_id, batch_code, expiry_date,
    available_base_units, qty_reserved_b2c, unit_cogs_cents, retail_price_cents
)
VALUES
(
    '66666666-6666-4666-8666-666666666601',
    '44444444-4444-4444-8444-444444444401',
    '33333333-3333-4333-8333-333333333301',
    'UNGA-2026-B1',
    CURRENT_DATE + 90,
    5,
    0,
    350003, -- KES 3,500.03 (non-divisible by 200 to test exact remainder conservation!)
    380000
),
(
    '66666666-6666-4666-8666-666666666602',
    '44444444-4444-4444-8444-444444444402',
    '33333333-3333-4333-8333-333333333302',
    'UNGA-2026-B2',
    CURRENT_DATE + 90,
    100,
    0,
    1750,
    2200 -- Duka B sets rival price KES 22.00
);

SELECT lives_ok(
    $$SELECT shopy_deconsolidate_bulk_pack(
        '44444444-4444-4444-8444-444444444401',
        '66666666-6666-4666-8666-666666666601',
        '33333333-3333-4333-8333-333333333302',
        2,
        2000
    )$$,
    'Kadogo deconsolidation converts 2 bulk sacks into 400 x 250g scoops'
);

SELECT is(
    (SELECT available_base_units FROM retailer_inventory_ledger WHERE id = '66666666-6666-4666-8666-666666666601'),
    3::bigint,
    'Parent bulk sack inventory decremented from 5 to 3'
);

SELECT is(
    (SELECT available_base_units * unit_cogs_cents + cogs_remainder_cents
     FROM retailer_inventory_ledger
     WHERE retailer_id = '44444444-4444-4444-8444-444444444401'
       AND batch_code = 'UNGA-2026-B1:KADOGO'),
    (2 * 350003)::bigint,
    'Kadogo integer-cent COGS (unit_cogs * units + remainder) conserved to the exact cent (700006)'
);

-- 7. CAK Section 21(4) Chinese Wall RLS Isolation
SELECT lives_ok(
    $$SET LOCAL ROLE shopy_retailer_app;
      SET LOCAL app.current_retailer_id = '44444444-4444-4444-8444-444444444401'$$,
    'Switch to Duka A merchant session'
);

SELECT is(
    (SELECT count(*)::int FROM retailer_inventory_ledger
     WHERE retailer_id = '44444444-4444-4444-8444-444444444402'),
    0,
    'CAK Chinese Wall: Duka A sees ZERO rows from rival Duka B inventory/prices'
);

SELECT throws_ok(
    $$INSERT INTO retailer_inventory_ledger (
        retailer_id, sku_id, batch_code, expiry_date,
        available_base_units, qty_reserved_b2c, unit_cogs_cents, retail_price_cents
      ) VALUES (
        '44444444-4444-4444-8444-444444444402',
        '33333333-3333-4333-8333-333333333302',
        'HIJACK-1', CURRENT_DATE + 30, 10, 0, 1750, 1900
      )$$,
    '42501',
    NULL,
    'CAK Chinese Wall: Duka A cannot INSERT/mutate rival Duka B inventory'
);

RESET ROLE;

-- 8. Hard Anti-Subsidy Micro-Order Gate (< KES 250 = 25000 cents) & B2C Escrow FSM
INSERT INTO ev_riders (id, ward_id, rider_code, oem_type)
VALUES ('77777777-7777-4777-8777-777777777701', '11111111-1111-4111-8111-111111111111', 'RIDER-ZIM-01', 'SPIRO_SWAP');

INSERT INTO dispatch_batches (id, ward_id, rider_id, wave_window_start, wave_window_end, drop_count, total_mass_grams, total_volume_ml, is_micro_order_wave)
VALUES
('88888888-8888-4888-8888-888888888801', '11111111-1111-4111-8111-111111111111', '77777777-7777-4777-8777-777777777701', now(), now() + INTERVAL '25 minutes', 1, 1000, 1000, FALSE),
('88888888-8888-4888-8888-888888888802', '11111111-1111-4111-8111-111111111111', '77777777-7777-4777-8777-777777777701', now(), now() + INTERVAL '25 minutes', 3, 4500, 5000, TRUE);

INSERT INTO orders_b2c (id, consumer_id, retailer_id, total_cents, escrow_state, idempotency_key)
VALUES ('99999999-9999-4999-8999-999999999901', '55555555-5555-4555-8555-555555555501', '44444444-4444-4444-8444-444444444401', 15000, 'CREATED', gen_random_uuid());

-- Illegal jump CREATED -> SETTLED blocked
SELECT throws_ok(
    $$UPDATE orders_b2c SET escrow_state = 'SETTLED' WHERE id = '99999999-9999-4999-8999-999999999901'$$,
    'P0001',
    NULL,
    'B2C Escrow FSM blocks illegal jump CREATED -> SETTLED'
);

UPDATE orders_b2c SET escrow_state = 'ESCROW_LOCKED', mpesa_receipt = 'UKE1234567' WHERE id = '99999999-9999-4999-8999-999999999901';

-- Sub-KES 250 solo dispatch (drop_count = 1) MUST be rejected
SELECT throws_ok(
    $$UPDATE orders_b2c
      SET escrow_state = 'WAVED_DISPATCHED', dispatch_batch_id = '88888888-8888-4888-8888-888888888801'
      WHERE id = '99999999-9999-4999-8999-999999999901'$$,
    'P0001',
    NULL,
    'Hard Anti-Subsidy Gate blocks solo dispatch of KES 150.00 basket (drop_count=1)'
);

-- Sub-KES 250 Mtaa Wave compound dispatch (drop_count = 3) succeeds
SELECT lives_ok(
    $$UPDATE orders_b2c
      SET escrow_state = 'WAVED_DISPATCHED', dispatch_batch_id = '88888888-8888-4888-8888-888888888802'
      WHERE id = '99999999-9999-4999-8999-999999999901'$$,
    'Mtaa Wave >= 3 drops admits sub-KES 250.00 basket'
);

-- 9. Double-Entry Zero-Sum Ledger Constraint Trigger
INSERT INTO ledger_accounts (id, account_code, account_type) VALUES
('aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1', 'CASH_MPESA', 'ASSET'),
('aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa2', 'ESCROW_B2C', 'LIABILITY');

INSERT INTO ledger_journals (id, idempotency_key, reference_type, reference_id) VALUES
('bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb1', gen_random_uuid(), 'B2C_LOCK', '99999999-9999-4999-8999-999999999901');

SELECT lives_ok(
    $$INSERT INTO ledger_postings (journal_id, account_id, amount_cents) VALUES
      ('bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb1', 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa1', 15000),
      ('bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb1', 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa2', -15000)$$,
    'Balanced double-entry journal postings succeed'
);

-- 10. Closed-Loop Credit 50% Cap Enforcement
INSERT INTO orders_b2b (id, retailer_id, producer_id, total_cents, escrow_state, idempotency_key)
VALUES ('cccccccc-cccc-4ccc-8ccc-ccccccccccc1', '44444444-4444-4444-8444-444444444401', '22222222-2222-4222-8222-222222222222', 350000, 'CREATED', gen_random_uuid());

SELECT throws_ok(
    $$INSERT INTO credit_facilities (
        retailer_id, ndtcp_partner_id, linked_b2b_order_id, principal_cents,
        verified_14d_cogs_cents, shap_reason_codes, explanation_en, explanation_sw
      ) VALUES (
        '44444444-4444-4444-8444-444444444401', 'NDTCP-KE-01',
        'cccccccc-cccc-4ccc-8ccc-ccccccccccc1', 600000, 1000000,
        '{"pos_velocity_14d": 0.42}'::jsonb,
        'Approved up to 50% cap', 'Imeidhinishwa hadi kikomo cha 50%'
      )$$,
    '23514',
    NULL,
    'Closed-loop inventory credit enforces <= 50% of verified 14-day COGS cap'
);

-- 11. TimescaleDB EV Telemetry Insert
SELECT lives_ok(
    $$INSERT INTO ev_telemetry_logs (recorded_at, rider_id, location_geog, battery_soc_pct, payload_grams, oem_type)
      VALUES (now(), '77777777-7777-4777-8777-777777777701', ST_GeogFromText('POINT(36.8935 -1.2135)'), 64.50, 18500, 'SPIRO_SWAP')$$,
    'TimescaleDB ev_telemetry_logs accepts spatial + SoC telemetry'
);

SELECT * FROM finish();

ROLLBACK;
