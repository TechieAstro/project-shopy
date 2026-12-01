-- 003_consumers_retailers_riders.sql
-- Consumers (ODPC unbundled profiling consent + pgvector), Retailers/Dukas, and EV Riders.

CREATE TABLE IF NOT EXISTS consumers (
    id                  UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    msisdn_hash         BYTEA NOT NULL UNIQUE CHECK (octet_length(msisdn_hash) = 32),
    subject_dek_id      UUID NOT NULL,
    profiling_opt_in    BOOLEAN NOT NULL DEFAULT FALSE,
    purchase_embedding  VECTOR(128),
    created_at          TIMESTAMPTZ NOT NULL DEFAULT now(),
    CONSTRAINT chk_odpc_unbundled_profiling CHECK (
        profiling_opt_in = TRUE OR purchase_embedding IS NULL
    )
);

CREATE INDEX IF NOT EXISTS idx_consumers_embedding_ivfflat
    ON consumers USING hnsw (purchase_embedding vector_cosine_ops)
    WHERE profiling_opt_in = TRUE AND purchase_embedding IS NOT NULL;

CREATE TABLE IF NOT EXISTS retailers_dukas (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    ward_id                 UUID NOT NULL REFERENCES wards(id) ON DELETE RESTRICT,
    shop_name               TEXT NOT NULL,
    hardware_tier           TEXT NOT NULL CHECK (hardware_tier IN ('SHOPY_LITE', 'SHOPY_PRO_ANCHOR')),
    location_geog           GEOGRAPHY(Point, 4326) NOT NULL,
    plus_code               TEXT NOT NULL CHECK (length(trim(plus_code)) >= 8),
    store_assets            JSONB NOT NULL DEFAULT '{}'::jsonb,
    mpesa_till              TEXT NOT NULL,
    kra_etims_device_id     TEXT,
    fulfillment_sla_score   SMALLINT NOT NULL DEFAULT 800 CHECK (fulfillment_sla_score BETWEEN 0 AND 1000),
    keystore_pubkey_ed25519 BYTEA CHECK (keystore_pubkey_ed25519 IS NULL OR octet_length(keystore_pubkey_ed25519) = 32),
    created_at              TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_dukas_location_gist ON retailers_dukas USING GIST (location_geog);
CREATE INDEX IF NOT EXISTS idx_dukas_ward ON retailers_dukas (ward_id);

CREATE TABLE IF NOT EXISTS consumer_locations (
    id                  UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    consumer_id         UUID NOT NULL REFERENCES consumers(id) ON DELETE CASCADE,
    plus_code           TEXT NOT NULL CHECK (length(trim(plus_code)) >= 8),
    location_geog       GEOGRAPHY(Point, 4326) NOT NULL,
    vernacular_landmark TEXT NOT NULL DEFAULT '',
    preferred_duka_ids  UUID[] NOT NULL DEFAULT ARRAY[]::UUID[],
    is_default          BOOLEAN NOT NULL DEFAULT FALSE,
    created_at          TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_consumer_loc_gist ON consumer_locations USING GIST (location_geog);
CREATE INDEX IF NOT EXISTS idx_consumer_loc_consumer ON consumer_locations (consumer_id);

CREATE TABLE IF NOT EXISTS ev_riders (
    id                  UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    ward_id             UUID NOT NULL REFERENCES wards(id) ON DELETE RESTRICT,
    rider_code          TEXT NOT NULL UNIQUE,
    oem_type            TEXT NOT NULL CHECK (oem_type IN ('SPIRO_SWAP', 'ROAM_DUAL')),
    max_payload_grams   INTEGER NOT NULL DEFAULT 230000 CHECK (max_payload_grams > 0 AND max_payload_grams <= 230000),
    max_volume_ml       INTEGER NOT NULL DEFAULT 70000 CHECK (max_volume_ml > 0 AND max_volume_ml <= 70000),
    min_soc_pct         NUMERIC(5,2) NOT NULL DEFAULT 18.00 CHECK (min_soc_pct >= 18.00),
    is_active           BOOLEAN NOT NULL DEFAULT TRUE,
    created_at          TIMESTAMPTZ NOT NULL DEFAULT now()
);
