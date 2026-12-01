#!/usr/bin/env bash
set -euo pipefail

CONTAINER_NAME="${SHOPY_PG_CONTAINER:-shopy-postgres-17}"
DB_USER="${SHOPY_PG_USER:-shopy_admin}"
DB_NAME="${SHOPY_PG_DB:-shopy_db}"

echo "==> Applying idempotent migrations to ${CONTAINER_NAME} (${DB_NAME})..."
for f in db/migrations/*.sql; do
    echo "  -> $f"
    docker exec -i "${CONTAINER_NAME}" psql -v ON_ERROR_STOP=1 -U "${DB_USER}" -d "${DB_NAME}" < "$f"
done

echo "==> Applying CAK Section 21(4) RLS policies..."
for f in db/rls/*.sql; do
    echo "  -> $f"
    docker exec -i "${CONTAINER_NAME}" psql -v ON_ERROR_STOP=1 -U "${DB_USER}" -d "${DB_NAME}" < "$f"
done

echo "==> Applying Zimmerman Ward seed data..."
for f in db/seeds/*.sql; do
    echo "  -> $f"
    docker exec -i "${CONTAINER_NAME}" psql -v ON_ERROR_STOP=1 -U "${DB_USER}" -d "${DB_NAME}" < "$f"
done

echo "==> Running pgTAP unit test suites via pg_prove..."
docker exec -i "${CONTAINER_NAME}" mkdir -p /tmp/shopy_pgtap
for f in db/tests/*.sql; do
    base="$(basename "$f")"
    docker cp "$f" "${CONTAINER_NAME}:/tmp/shopy_pgtap/${base}"
done

docker exec -i "${CONTAINER_NAME}" bash -c "pg_prove -v -U '${DB_USER}' -d '${DB_NAME}' /tmp/shopy_pgtap/*.sql"
