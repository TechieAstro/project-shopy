#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MODE="${1:-start}" # 'start' (production next start) or 'dev' (next dev)

# Load nvm cleanly or fallback to nvm Node 22 installation
export NVM_DIR="${NVM_DIR:-$HOME/.nvm}"
if [[ -s "$NVM_DIR/nvm.sh" ]]; then
  # shellcheck disable=SC1091
  source "$NVM_DIR/nvm.sh"
  nvm use 22 >/dev/null 2>&1 || nvm use default >/dev/null 2>&1 || true
fi
if ! command -v node >/dev/null 2>&1 && [[ -d "$HOME/.nvm/versions/node/v22.12.0/bin" ]]; then
  export PATH="$HOME/.nvm/versions/node/v22.12.0/bin:$PATH"
fi

if ! command -v node >/dev/null 2>&1 || ! command -v npm >/dev/null 2>&1; then
  echo "ERROR: node / npm not found. Install Node.js v22 via nvm first." >&2
  exit 1
fi

PIDS=()
cleanup() {
  echo "Stopping Project SHOPY portals..."
  for pid in "${PIDS[@]}"; do
    kill "$pid" 2>/dev/null || true
  done
  wait 2>/dev/null || true
}
trap cleanup INT TERM EXIT

launch_portal() {
  local app_dir="$1"
  local port="$2"
  local label="$3"

  echo "[$label] Launching ($MODE) inside $app_dir on http://0.0.0.0:$port ..."
  if [[ "$MODE" == "dev" ]]; then
    (
      cd "$app_dir"
      exec npx next dev -H 0.0.0.0 -p "$port"
    ) &
  else
    if [[ ! -f "$app_dir/.next/BUILD_ID" ]]; then
      echo "[$label] Production build missing — running next build inside $app_dir..."
      npm --prefix "$app_dir" run build
    fi
    (
      cd "$app_dir"
      exec npx next start -H 0.0.0.0 -p "$port"
    ) &
  fi
  PIDS+=($!)
}

launch_portal "$ROOT_DIR/apps/duka_pos_pwa"         3000 "Portal 1: Duka POS PWA"
launch_portal "$ROOT_DIR/apps/ward_control_tower"   3001 "Portal 2: Ward Control Tower"
launch_portal "$ROOT_DIR/apps/producer_console"     3002 "Portal 3: Producer Console"
launch_portal "$ROOT_DIR/apps/consumer_portal"      3003 "Portal 4: Consumer Storefront"

echo "All 4 SHOPY portals active:"
echo "  Portal 1 (Duka POS):            http://0.0.0.0:3000"
echo "  Portal 2 (Ward Control Tower):  http://0.0.0.0:3001"
echo "  Portal 3 (Producer Console):    http://0.0.0.0:3002"
echo "  Portal 4 (Consumer Storefront): http://0.0.0.0:3003"

wait
