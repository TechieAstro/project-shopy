-- 001_extensions_and_roles.sql
-- Idempotent PostgreSQL 17 extension bootstrap and least-privilege RLS roles.

CREATE EXTENSION IF NOT EXISTS "uuid-ossp";
CREATE EXTENSION IF NOT EXISTS pgcrypto;
CREATE EXTENSION IF NOT EXISTS postgis;
CREATE EXTENSION IF NOT EXISTS timescaledb;
CREATE EXTENSION IF NOT EXISTS vector;
CREATE EXTENSION IF NOT EXISTS pgtap;

DO $$
BEGIN
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'shopy_retailer_app') THEN
        CREATE ROLE shopy_retailer_app NOLOGIN NOBYPASSRLS;
    END IF;
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'shopy_consumer_app') THEN
        CREATE ROLE shopy_consumer_app NOLOGIN NOBYPASSRLS;
    END IF;
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'shopy_producer_app') THEN
        CREATE ROLE shopy_producer_app NOLOGIN NOBYPASSRLS;
    END IF;
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'shopy_routing_engine') THEN
        CREATE ROLE shopy_routing_engine NOLOGIN NOBYPASSRLS;
    END IF;
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'shopy_ledger_engine') THEN
        CREATE ROLE shopy_ledger_engine NOLOGIN NOBYPASSRLS;
    END IF;
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'shopy_control_tower') THEN
        CREATE ROLE shopy_control_tower NOLOGIN NOBYPASSRLS;
    END IF;
END
$$;
