-- 002_escrow_ledger_deni_audit_tests.sql
-- Additional pgTAP tests for B2C OTP+photo settlement, B2B Dual-QR settlement,
-- Digital Deni & Merkle append-only immutability, imbalanced ledger rejection,
-- and Producer retail-price blindness (CAK Sec 21(4)).

BEGIN;

SELECT plan(13);

-- Fixtures
INSERT INTO retailers_dukas (id, ward_id, shop_name, hardware_tier, location_geog, plus_code, mpesa_till)
VALUES ('44444444-4444-4444-8444-444444444411', '11111111-1111-4111-8111-111111111111', 'Escrow Test Duka', 'SHOPY_PRO_ANCHOR', ST_GeogFromText('POINT(36.8935 -1.2135)'), '6GCRQVPQ+9R', '5100011');

INSERT INTO consumers (id, msisdn_hash, subject_dek_id, profiling_opt_in)
VALUES ('55555555-5555-4555-8555-555555555511', digest('254700000011', 'sha256'), gen_random_uuid(), FALSE);

INSERT INTO ev_riders (id, ward_id, rider_code, oem_type)
VALUES ('77777777-7777-4777-8777-777777777711', '11111111-1111-4111-8111-111111111111', 'RIDER-ZIM-11', 'ROAM_DUAL');

INSERT INTO dispatch_batches (id, ward_id, rider_id, wave_window_start, wave_window_end, drop_count, total_mass_grams, total_volume_ml, is_micro_order_wave)
VALUES ('88888888-8888-4888-8888-888888888811', '11111111-1111-4111-8111-111111111111', '77777777-7777-4777-8777-777777777711', now(), now() + INTERVAL '20 minutes', 3, 5000, 5000, TRUE);

-- 1. B2C OTP + Photo Settlement Guard
INSERT INTO orders_b2c (id, consumer_id, retailer_id, total_cents, escrow_state, idempotency_key)
VALUES ('99999999-9999-4999-8999-999999999911', '55555555-5555-4555-8555-555555555511', '44444444-4444-4444-8444-444444444411', 35000, 'CREATED', gen_random_uuid());

UPDATE orders_b2c SET escrow_state = 'ESCROW_LOCKED', mpesa_receipt = 'UKE999111' WHERE id = '99999999-9999-4999-8999-999999999911';
UPDATE orders_b2c SET escrow_state = 'WAVED_DISPATCHED', dispatch_batch_id = '88888888-8888-4888-8888-888888888811' WHERE id = '99999999-9999-4999-8999-999999999911';

SELECT throws_ok(
    $$UPDATE orders_b2c SET escrow_state = 'SETTLED' WHERE id = '99999999-9999-4999-8999-999999999911'$$,
    'P0001',
    NULL,
    'B2C settlement blocked without OTP hash and delivery photo SHA-256'
);

SELECT lives_ok(
    $$UPDATE orders_b2c
      SET escrow_state = 'SETTLED',
          otp_hash = digest('4821', 'sha256'),
          delivery_photo_sha256 = digest('photo-bytes', 'sha256'),
          delivered_at = now()
      WHERE id = '99999999-9999-4999-8999-999999999911'$$,
    'B2C settlement succeeds when OTP hash, photo digest, and timestamp are provided'
);

-- 2. B2B Dual-QR Handshake Settlement Guard
INSERT INTO orders_b2b (id, retailer_id, producer_id, total_cents, escrow_state, idempotency_key)
VALUES ('cccccccc-cccc-4ccc-8ccc-ccccccccccc2', '44444444-4444-4444-8444-444444444411', '22222222-2222-4222-8222-222222222222', 350000, 'CREATED', gen_random_uuid());

UPDATE orders_b2b SET escrow_state = 'ESCROW_LOCKED', mpesa_b2b_ref = 'MPB2B0002' WHERE id = 'cccccccc-cccc-4ccc-8ccc-ccccccccccc2';
UPDATE orders_b2b SET escrow_state = 'IN_TRANSIT' WHERE id = 'cccccccc-cccc-4ccc-8ccc-ccccccccccc2';

SELECT throws_ok(
    $$UPDATE orders_b2b
      SET escrow_state = 'SETTLED', producer_qr_sig = decode(repeat('aa', 64), 'hex')
      WHERE id = 'cccccccc-cccc-4ccc-8ccc-ccccccccccc2'$$,
    'P0001',
    NULL,
    'B2B settlement blocked when retailer QR signature is missing'
);

SELECT lives_ok(
    $$UPDATE orders_b2b
      SET escrow_state = 'SETTLED',
          producer_qr_sig = decode(repeat('aa', 64), 'hex'),
          retailer_qr_sig = decode(repeat('bb', 64), 'hex')
      WHERE id = 'cccccccc-cccc-4ccc-8ccc-ccccccccccc2'$$,
    'B2B settlement succeeds with verified Dual QR-Handshake'
);

-- 3. Digital Deni Append-Only Immutability
INSERT INTO digital_deni_ledger (id, retailer_id, consumer_id, entry_type, amount_cents, running_balance_cents, merkle_leaf_hash)
VALUES ('dddddddd-dddd-4ddd-8ddd-ddddddddddd1', '44444444-4444-4444-8444-444444444411', '55555555-5555-4555-8555-555555555511', 'CREDIT_EXTENDED', 5000, 5000, digest('deni-1', 'sha256'));

SELECT throws_ok(
    $$UPDATE digital_deni_ledger SET amount_cents = 100 WHERE id = 'dddddddd-dddd-4ddd-8ddd-ddddddddddd1'$$,
    'P0001',
    NULL,
    'digital_deni_ledger forbids UPDATE on historical tab entries'
);

SELECT throws_ok(
    $$DELETE FROM digital_deni_ledger WHERE id = 'dddddddd-dddd-4ddd-8ddd-ddddddddddd1'$$,
    'P0001',
    NULL,
    'digital_deni_ledger forbids DELETE on historical tab entries'
);

-- 4. Merkle Audit Chain Append-Only Immutability
INSERT INTO merkle_audit_chain (prev_hash, leaf_hash, ed25519_sig)
VALUES (decode(repeat('00', 32), 'hex'), digest('leaf-1', 'sha256'), decode(repeat('cc', 64), 'hex'));

SELECT throws_ok(
    $$UPDATE merkle_audit_chain SET leaf_hash = digest('tampered', 'sha256')$$,
    'P0001',
    NULL,
    'merkle_audit_chain forbids UPDATE'
);

SELECT throws_ok(
    $$DELETE FROM merkle_audit_chain$$,
    'P0001',
    NULL,
    'merkle_audit_chain forbids DELETE'
);

-- 5. Imbalanced Double-Entry Ledger Rejection
INSERT INTO ledger_accounts (id, account_code, account_type) VALUES
('aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa3', 'CASH_MPESA_T2', 'ASSET'),
('aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa4', 'ESCROW_B2C_T2', 'LIABILITY');

INSERT INTO ledger_journals (id, idempotency_key, reference_type, reference_id) VALUES
('bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb2', gen_random_uuid(), 'B2C_IMBALANCE_TEST', '99999999-9999-4999-8999-999999999911');

SELECT throws_ok(
    $$SET CONSTRAINTS trg_ledger_postings_zero_sum IMMEDIATE;
      INSERT INTO ledger_postings (journal_id, account_id, amount_cents) VALUES
      ('bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb2', 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa3', 15000),
      ('bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb2', 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa4', -14999)$$,
    'P0001',
    NULL,
    'Double-entry trigger rejects imbalanced journal (+15000 vs -14999 cents)'
);

-- Reset deferred constraint mode
SET CONSTRAINTS trg_ledger_postings_zero_sum DEFERRED;

-- 6. Producer Role Blindness to Individual Duka Retail Prices (CAK Sec 21(4))
SELECT lives_ok(
    $$SET LOCAL ROLE shopy_producer_app;
      SET LOCAL app.current_producer_id = '22222222-2222-4222-8222-222222222222'$$,
    'Switch to Producer session'
);

SELECT throws_ok(
    $$SELECT retail_price_cents FROM retailer_inventory_ledger$$,
    '42501',
    NULL,
    'Producer session is denied direct SELECT on retailer_inventory_ledger retail prices'
);

SELECT is(
    (SELECT b2b_order_count::int FROM v_producer_ward_sellthrough
     WHERE producer_id = '22222222-2222-4222-8222-222222222222' LIMIT 1),
    1,
    'Producer sees ward-level sellthrough aggregates without per-duka retail prices'
);

RESET ROLE;

-- 7. Integer-Cent Check Constraint (zero/negative retail price rejected)
SELECT throws_ok(
    $$INSERT INTO retailer_inventory_ledger (
        retailer_id, sku_id, batch_code, expiry_date,
        available_base_units, qty_reserved_b2c, unit_cogs_cents, retail_price_cents
      ) VALUES (
        '44444444-4444-4444-8444-444444444411', '33333333-3333-4333-8333-333333333302',
        'BAD-PRICE', CURRENT_DATE + 10, 10, 0, 1750, 0
      )$$,
    '23514',
    NULL,
    'Inventory ledger rejects non-positive retail_price_cents'
);

SELECT * FROM finish();

ROLLBACK;
