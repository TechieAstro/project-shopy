-- 002_wards_producers_catalog.sql
-- Wards (PostGIS polygons), Producers (KYB/KRA/KEBS), and Master SKU Catalog (Parent-Child Kadogo).

CREATE TABLE IF NOT EXISTS wards (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    ward_code       TEXT NOT NULL UNIQUE,
    ward_name       TEXT NOT NULL,
    county_name     TEXT NOT NULL DEFAULT 'Nairobi',
    boundary_geog   GEOGRAPHY(Polygon, 4326) NOT NULL,
    centroid_geog   GEOGRAPHY(Point, 4326) NOT NULL,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_wards_boundary_gist ON wards USING GIST (boundary_geog);

CREATE TABLE IF NOT EXISTS producers (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    legal_name              TEXT NOT NULL,
    onboarding_track        TEXT NOT NULL CHECK (onboarding_track IN ('DIRECT_FACTORY_GATE', 'AUTHORIZED_DISTRIBUTOR')),
    kra_pin                 TEXT NOT NULL UNIQUE,
    kebs_aca_verified       BOOLEAN NOT NULL DEFAULT FALSE,
    dispatch_depot_geog     GEOGRAPHY(Point, 4326) NOT NULL,
    settlement_paybill      TEXT NOT NULL CHECK (length(trim(settlement_paybill)) >= 5),
    kyb_verified_at         TIMESTAMPTZ,
    created_at              TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_producers_depot_gist ON producers USING GIST (dispatch_depot_geog);

CREATE TABLE IF NOT EXISTS sku_master_catalog (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    gtin_barcode            TEXT NOT NULL UNIQUE,
    sku_name                TEXT NOT NULL,
    producer_id             UUID NOT NULL REFERENCES producers(id) ON DELETE RESTRICT,
    is_bulk_parent          BOOLEAN NOT NULL DEFAULT FALSE,
    parent_sku_id           UUID REFERENCES sku_master_catalog(id) ON DELETE RESTRICT,
    base_unit_measure       TEXT NOT NULL CHECK (base_unit_measure IN ('gram', 'ml', 'piece', 'pack')),
    conversion_factor       INTEGER NOT NULL CHECK (conversion_factor > 0),
    base_wholesale_cents    BIGINT NOT NULL CHECK (base_wholesale_cents > 0),
    non_binding_rrp_cents   BIGINT NOT NULL CHECK (non_binding_rrp_cents > 0),
    unit_mass_grams         INTEGER NOT NULL CHECK (unit_mass_grams > 0),
    unit_volume_ml          INTEGER NOT NULL CHECK (unit_volume_ml > 0),
    created_at              TIMESTAMPTZ NOT NULL DEFAULT now(),
    CONSTRAINT chk_bulk_parent_hierarchy CHECK (
        (is_bulk_parent = TRUE AND parent_sku_id IS NULL) OR
        (is_bulk_parent = FALSE)
    )
);

CREATE INDEX IF NOT EXISTS idx_sku_producer ON sku_master_catalog (producer_id);
CREATE INDEX IF NOT EXISTS idx_sku_parent ON sku_master_catalog (parent_sku_id) WHERE parent_sku_id IS NOT NULL;
