# Project SHOPY — Competition Act (Cap. 504) Section 21(4) Compliance Specification

- **Document ID:** `COMP-CAK-21-4-001`
- **Governing Law:** Competition Act of Kenya (Cap. 504), Section 21(4) (Prohibition of restrictive trade practices, horizontal price fixing, algorithmic hub-and-spoke price coordination, and Resale Price Maintenance)
- **Scope:** Database RLS, Consumer Storefront APIs, Producer Consoles, Routing/Matching Objectives, and Credit Underwriting

---

## 1. Legal Risk & Architectural Mandate

A B2B2C platform connecting competing neighborhood *dukas* and upstream FMCG producers faces two acute antitrust hazards under Section 21(4) of the Competition Act:
1. **Hub-and-Spoke Horizontal Price Coordination:** If SHOPY displays Merchant A's live retail prices or margin strategies to Merchant B (or recommends "match Merchant A at KES 115"), the platform acts as an unlawful cartel coordinator.
2. **Resale Price Maintenance (RPM):** If producers or SHOPY punish *dukas* (via search demotion, order diversion, or credit-limit cuts) for deviating from a producer's suggested price, the suggested price ceases to be a non-binding recommendation and becomes illegal RPM.

Project SHOPY mitigates both risks through **hard architectural, database, and algorithmic isolation** ("The CAK Chinese Wall").

---

## 2. The Four Pillars of the CAK Chinese Wall

### Pillar 1: Database-Enforced Merchant Isolation (PostgreSQL 17 RLS)
- On `retailer_inventory_ledger`, **Row-Level Security (`ENABLE ROW LEVEL SECURITY` + `FORCE ROW LEVEL SECURITY`)** is mandatory.
- Any database connection serving `duka_pos_pwa` or merchant APIs executes inside a transaction scoped with:
  ```sql
  SET LOCAL app.actor_role = 'retailer';
  SET LOCAL app.current_retailer_id = '<uuid>';
  ```
- The RLS policy permits `SELECT`, `INSERT`, `UPDATE` **strictly** where `retailer_id = current_setting('app.current_retailer_id', true)::uuid`.
- **Prohibition on Cross-Merchant Price Views:** No merchant-facing SQL view, materialized view, Redis cache key, or GraphQL/REST endpoint may compute or expose competitor min/max/median retail prices, competitor promo flags, or competitor shelf-price distributions.

### Pillar 2: Consumer Storefront Isolation & Anti-Harvesting
Consumers *must* see live prices across nearby *dukas* in order to achieve **H1** ($\ge 10\%$ neighborhood basket price compression) and eliminate arbitrary price dispersion. To prevent merchants from abusing the consumer storefront to surveil rivals:
1. **Strict Geofence Scoping:** `consumer_portal` queries require a valid consumer Plus Code and return only active offers for *dukas* within the consumer's immediate delivery geofence ($\le 2.0\text{ km}$) for the specific searched SKU/basket.
2. **No Bulk Price-Dump Endpoints:** Paginated catalog dumps, CSV exports, and unauthenticated ward-wide price matrix APIs are forbidden.
3. **Merchant-Session Segregation & Rate Limiting:** Authenticated merchant accounts/devices are blocked from querying multi-duka price comparison endpoints; consumer endpoints enforce per-IP/MSISDN/device token rate limits and behavioral anomaly detection against automated scraping.

### Pillar 3: Non-Binding Producer RRP Enforcement
1. **Canonical Naming & UI Labeling:**
   - Database column: `sku_master_catalog.non_binding_rrp_cents` (`BIGINT`).
   - All Producer Console, Duka POS, and Consumer Storefront UI labels **MUST** render the exact phrase:
     - English: **"Non-Binding Recommended Retail Price (RRP)"**
     - Kiswahili: **"Bei Elekezi Isiyolazimisha (RRP)"**
2. **Absolute Merchant Pricing Autonomy:**
   - Inside `duka_pos_pwa`, merchants freely type or adjust `retail_price_cents` (`> 0`).
   - Pre-filling `non_binding_rrp_cents` as an optional default during initial SKU intake is allowed only if clearly editable with zero warning modals when deviated upward or downward.
3. **Producer Blindness to Specific Duka Retail Prices:**
   - In `producer_console`, producers receive ward-level **sell-through volume** (units sold), **stockout alerts**, and **batch provenance telemetry** to eliminate their 65–70% informal market blind spot—**never** per-duka retail price enforcement reports or "non-compliant price" alerts.

### Pillar 4: Algorithmic Neutrality in Routing, Matching & Credit
1. **Order-to-Duka-to-Rider Matching (`/services/routing_engine/`):**
   - When a consumer selects a specific *duka* directly, matching assigns only the EV rider.
   - When a consumer places an unanchored basket or fallback item, the Hungarian / Min-Cost Max-Flow cost function $c_{ij}$ balances consumer total price, duka fulfillment SLA score, proximity to consumer Plus Code, FIFO stock expiry urgency, and rider loop insertion cost.
   - **Invariant:** $|p_{duka} - \text{RRP}|$ (price deviation from RRP) **MUST HAVE WEIGHT ZERO** ($w_{\text{RRP}} \equiv 0$) in all ranking, matching, and routing objective functions.
2. **Closed-Loop Credit Underwriting (`/ml/credit_underwriting/`):**
   - Feature engineering strictly excludes `retail_price_cents / non_binding_rrp_cents` ratios and RRP variance features. Underwriting depends solely on verified POS scan velocity, stock-turn consistency, *deni* recovery rate, and dispute history.

---

## 3. Automated Compliance Verification Gates

| Gate | Phase | Automated Verification Mechanism |
|---|---|---|
| **RLS Cross-Tenant Read Denial** | Phase 3 | `pgTAP` test suite authenticates as `retailer_A`, attempts `SELECT` on `retailer_B`'s `retailer_inventory_ledger` rows, and asserts `0 rows returned` and `UPDATE/DELETE` failure. |
| **Algorithmic RRP Neutrality** | Phase 4 & 6 | `proptest` / unit tests mutate `non_binding_rrp_cents` across $\pm 50\%$ while holding `retail_price_cents` fixed and assert **bit-identical** routing scores, duka SLA scores, and credit underwriting outputs. |
| **UI Terminology Lint** | Phase 7 | Static integration test asserts every RRP badge in `apps/` renders `"Non-Binding Recommended Retail Price (RRP)"` (or Kiswahili equivalent) and allows arbitrary price edits without blocking modals. |
