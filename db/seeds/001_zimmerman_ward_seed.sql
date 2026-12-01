-- 001_zimmerman_ward_seed.sql
-- Idempotent seed data for Zimmerman Ward, Nairobi (1.9 sq km pilot anchor).

INSERT INTO wards (id, ward_code, ward_name, county_name, boundary_geog, centroid_geog)
VALUES (
    '11111111-1111-4111-8111-111111111111',
    'KE-NBO-ZIM-01',
    'Zimmerman Ward',
    'Nairobi',
    ST_GeogFromText('POLYGON((36.8860 -1.2200, 36.9010 -1.2200, 36.9010 -1.2070, 36.8860 -1.2070, 36.8860 -1.2200))'),
    ST_GeogFromText('POINT(36.8935 -1.2135)')
)
ON CONFLICT (ward_code) DO NOTHING;

INSERT INTO producers (id, legal_name, onboarding_track, kra_pin, kebs_aca_verified, dispatch_depot_geog, settlement_paybill, kyb_verified_at)
VALUES (
    '22222222-2222-4222-8222-222222222222',
    'Unga Challenger Millers Ltd',
    'DIRECT_FACTORY_GATE',
    'P051234567A',
    TRUE,
    ST_GeogFromText('POINT(36.8650 -1.2980)'),
    '522522',
    now()
)
ON CONFLICT (kra_pin) DO NOTHING;

INSERT INTO sku_master_catalog (
    id, gtin_barcode, sku_name, producer_id, is_bulk_parent, parent_sku_id,
    base_unit_measure, conversion_factor, base_wholesale_cents, non_binding_rrp_cents,
    unit_mass_grams, unit_volume_ml
)
VALUES
(
    '33333333-3333-4333-8333-333333333301',
    '6161100000010',
    'Maize Flour 50kg Bulk Sack',
    '22222222-2222-4222-8222-222222222222',
    TRUE,
    NULL,
    'pack',
    1,
    350000, -- KES 3,500.00
    380000, -- Non-binding RRP KES 3,800.00
    50000,
    60000
),
(
    '33333333-3333-4333-8333-333333333302',
    '6161100000027',
    'Maize Flour Kadogo 250g Scoop',
    '22222222-2222-4222-8222-222222222222',
    FALSE,
    '33333333-3333-4333-8333-333333333301',
    'pack',
    200,    -- 50kg / 250g = 200 kadogo scoops per sack
    1750,   -- KES 17.50 wholesale equivalent
    2000,   -- Non-binding RRP KES 20.00
    250,
    300
)
ON CONFLICT (gtin_barcode) DO NOTHING;
