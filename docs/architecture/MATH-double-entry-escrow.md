# Formal Mathematical Specification: Integer-Cent Double-Entry Escrow & Merkle Chain Invariants

- **Document ID:** `MATH-LEDGER-001`
- **Target Modules:** `/services/ledger_escrow/` (Rust), `/core/crypto_vault/` (C17), `/db/migrations/` (PostgreSQL 17)
- **Standing Invariant (`AGENTS.md`):** All KES currency values are stored and computed strictly as 64-bit signed integers (`i64` / `BIGINT`) in hundredths of KES (cents), where $1.00\text{ KES} = 100\text{ cents}$. Floating-point arithmetic (`f32`, `f64`, `NUMERIC` division without integer apportionment) is strictly forbidden in monetary computations.

---

## 1. Algebraic Structure of the Double-Entry Ledger

Let $\mathcal{A}$ be the finite set of ledger accounts partitioned by normal balance polarity:
$$\mathcal{A} = \mathcal{A}_{\text{Asset}} \sqcup \mathcal{A}_{\text{Liability}} \sqcup \mathcal{A}_{\text{Equity}} \sqcup \mathcal{A}_{\text{Revenue}} \sqcup \mathcal{A}_{\text{Expense}}$$
including, specifically:
- `CASH_MPESA_BUY_GOODS` (Asset)
- `ESCROW_B2C_LIABILITY` (Liability — locked consumer funds awaiting OTP+photo)
- `ESCROW_B2B_LIABILITY` (Liability — locked merchant/credit funds awaiting dual-QR)
- `DUKA_PAYABLE` (Liability — net merchant settlement)
- `PRODUCER_SETTLEMENT_PAYABLE` (Liability — closed-loop producer T+1 account)
- `KRA_TOT_PROVISION_LIABILITY` (Liability — merchant 1.5% Turnover Tax sub-wallet)
- `CREDIT_REPAYMENT_CLEARING` (Asset/Clearing — 12–15% Daraja split sweep & 9 PM Ratiba)
- `RIDER_PAYABLE` (Liability) and `PLATFORM_FEE_REVENUE` (Revenue)

Every posting $p$ is a tuple $(a, \delta, \tau)$ where $a \in \mathcal{A}$, $\delta \in \mathbb{Z} \setminus \{0\}$ (`i64` signed cents: positive = Debit, negative = Credit), and $\tau$ is the sequence timestamp.

### 1.1 Axiom 1 (Atomic Journal Balance)
Every ledger mutation occurs exclusively via an atomic journal entry $J = \{p_1, p_2, \dots, p_m\}$ ($m \ge 2$) satisfying:
$$\sum_{k=1}^{m} \delta_k = 0 \qquad \text{with } \delta_k \in [-2^{62}, 2^{62}] \text{ (overflow-safe `i64`)}.$$

### 1.2 Theorem 1 (Global Zero-Sum Conservation)
*Let $B_t(a) = \sum_{s \le t} \sum_{p \in J_s : p.a = a} p.\delta$ be the balance of account $a$ at logical sequence $t$, initialized at $B_0(a) = 0 \;\forall a \in \mathcal{A}$. Then for every $t \ge 0$:*
$$\sum_{a \in \mathcal{A}} B_t(a) = 0.$$

**Proof.** By induction on $t$.
- *Base case ($t=0$):* $\sum_{a \in \mathcal{A}} B_0(a) = \sum_{a \in \mathcal{A}} 0 = 0$.
- *Inductive step:* Assume $\sum_{a \in \mathcal{A}} B_{t-1}(a) = 0$. Journal entry $J_t$ updates balances by $B_t(a) = B_{t-1}(a) + \sum_{p \in J_t : p.a = a} p.\delta$. Summing over $\mathcal{A}$:
  $$\sum_{a \in \mathcal{A}} B_t(a) = \sum_{a \in \mathcal{A}} B_{t-1}(a) + \sum_{p \in J_t} p.\delta = 0 + 0 = 0$$
  by Axiom 1. Since checked `i64` arithmetic aborts any transaction where intermediate sums exceed `[i64::MIN, i64::MAX]`, wrap-around corruption is impossible. $\blacksquare$

---

## 2. Exact Integer Split Allocation (Hamilton / Largest-Remainder Theorem)

When an escrow settlement of $S \in \mathbb{Z}_{>0}$ cents is split across $n$ deterministic basis-point shares $w_1, \dots, w_n \in \mathbb{Z}_{\ge 0}$ (e.g., KRA 1.5% Turnover Tax provision = $150\text{ bps}$, Credit Sweep = $1200\text{–}1500\text{ bps}$, Platform Take, Rider Fee, Duka Net) with $\sum_{i=1}^n w_i = W = 10000\text{ bps}$ (computed over `i128` intermediates to prevent overflow):

1. Compute integer floor quotas and remainders for each $i \in \{1, \dots, n\}$:
   $$q_i = \left\lfloor \frac{S \cdot w_i}{W} \right\rfloor = (S \cdot w_i) \;\text{div}\; W, \qquad r_i = (S \cdot w_i) \;\text{mod}\; W.$$
2. Compute residual cents:
   $$\Delta = S - \sum_{i=1}^n q_i.$$
3. Sort indices deterministically by descending remainder $r_i$, breaking ties by canonical fixed account priority $\pi(i)$ (e.g., `KRA_TOT` < `CREDIT_REPAYMENT` < `PRODUCER` < `RIDER` < `PLATFORM` < `DUKA`), and allocate $+1\text{ cent}$ to the first $\Delta$ accounts:
   $$s_i = q_i + \mathbb{I}(\text{rank}(i) \le \Delta).$$

**Theorem 2 (Exact Partition & Bounded Rounding Error).**
*For all $S \in \mathbb{Z}_{>0}$ and non-negative weights summing to $W > 0$:*
1. *$0 \le \Delta < n$, so the assignment of $+1$ cents is always well-defined.*
2. *$\sum_{i=1}^n s_i = S$ (zero cents lost or created).*
3. *For every share $i$, $\left|s_i - \frac{S \cdot w_i}{W}\right| < 1\text{ cent}$.*

**Proof.**
Since $S \cdot w_i = q_i W + r_i$ with $0 \le r_i < W$:
$$S \cdot W = S \sum_{i=1}^n w_i = \sum_{i=1}^n (q_i W + r_i) = W \sum_{i=1}^n q_i + \sum_{i=1}^n r_i.$$
Dividing by $W$: $\Delta = S - \sum_{i=1}^n q_i = \frac{1}{W} \sum_{i=1}^n r_i$. Because $0 \le r_i \le W - 1$, $0 \le \Delta \le \frac{n(W-1)}{W} < n$, and since $S, q_i \in \mathbb{Z}$, $\Delta \in \{0, 1, \dots, n-1\}$. Adding $1$ to $\Delta$ shares yields $\sum_{i=1}^n s_i = \sum_{i=1}^n q_i + \Delta = S$. Furthermore, if $\text{rank}(i) \le \Delta$ and $r_i > 0$, $0 < s_i - \frac{S w_i}{W} = 1 - \frac{r_i}{W} < 1$; if $\text{rank}(i) > \Delta$, $-1 < -\frac{r_i}{W} \le s_i - \frac{S w_i}{W} \le 0$. $\blacksquare$

*(Note: When $r_i = 0$ for any account, its remainder is $0$, so it never receives a $+1$ adjustment unless $\Delta$ exceeds all strictly positive-remainder items—which is impossible since $\Delta = \sum (r_j / W) \le |\{j : r_j > 0\}| - \frac{1}{W}\sum_{r_j > 0}(W - r_j)$ implies $\Delta \le |\{j : r_j > 0\}|$.)*

---

## 3. Tripartite Chain-of-Custody Escrow State Machine

### 3.1 B2C Escrow Finite Automaton $\mathcal{M}_{\text{B2C}}$
States:
$$\Sigma_{\text{B2C}} = \{\texttt{CREATED}, \texttt{ESCROW\_LOCKED}, \texttt{WAVED\_DISPATCHED}, \texttt{SETTLED}, \texttt{DISPUTE\_30M}, \texttt{REFUNDED}, \texttt{CANCELLED}\}$$

Terminal states: $\{\texttt{SETTLED}, \texttt{REFUNDED}, \texttt{CANCELLED}\}$.

| Transition | Cryptographic / Operational Guard | Atomic Journal Posting |
|---|---|---|
| `CREATED -> ESCROW_LOCKED` | Verified Daraja Buy Goods / STK callback + out-of-band Transaction Status Query (`amount_cents == order.total_cents`) | `DEBIT CASH_MPESA (+S)`, `CREDIT ESCROW_B2C_LIABILITY (-S)` |
| `ESCROW_LOCKED -> WAVED_DISPATCHED` | Routing engine assigns rider + Mtaa Wave invariant satisfied ($\ge 3$ drops if $S < 25000$) | State transition only (funds remain locked) |
| `WAVED_DISPATCHED -> SETTLED` | Rider submits valid 4-digit OTP (`HMAC(salt, otp) == otp_hash`, attempts $\le 3$) **AND** doorstep photo SHA-256 hash | `DEBIT ESCROW_B2C (+S)`, `CREDIT KRA_TOT (-s_kra)`, `CREDIT CREDIT_REPAY (-s_sweep)`, `CREDIT RIDER (-s_rider)`, `CREDIT PLATFORM (-s_plat)`, `CREDIT DUKA (-s_duka)` |
| `SETTLED -> DISPUTE_30M` | Consumer opens photo-verified defect/counterfeit claim within $1800\text{ s}$ of delivery timestamp | Holds payout window / triggers reversal reserve |
| `DISPUTE_30M -> REFUNDED` | Ward Control Tower / automated counterfeit batch check approves refund | Compensating reversal postings debiting `DUKA` / `PLATFORM` / `PRODUCER_RECALL` and crediting `MPESA_REFUND_PAYABLE` |

### 3.2 B2B Closed-Loop Escrow Automaton $\mathcal{M}_{\text{B2B}}$
States:
$$\Sigma_{\text{B2B}} = \{\texttt{CREATED}, \texttt{ESCROW\_LOCKED}, \texttt{IN\_TRANSIT}, \texttt{SETTLED}, \texttt{DISPUTED}, \texttt{REFUNDED}\}$$

- **Closed-Loop Credit Guard:** If funding source is `NDTCP_INVENTORY_CREDIT`, transition `CREATED -> ESCROW_LOCKED` is permitted **iff**:
  1. Approved credit facility is active and $\text{drawn\_cents} + S \le 0.50 \cdot \text{COGS}_{14\text{d}}$, **and**
  2. Destination account `dest_account_id` belongs to a verified `producers.settlement_paybill` (`account_type == PRODUCER_SETTLEMENT`). Direct cash/merchant payout is **structurally unrepresentable**.
- **Release Guard (`IN_TRANSIT -> SETTLED`):** Requires **Dual QR-Handshake**: Producer/Dispatch Ed25519 QR challenge verified AND Merchant SmartPOS countersignature verified.

---

## 4. Idempotency & Merkle Audit Chain Integrity

### 4.1 Idempotency Theorem (Exactly-Once Under At-Least-Once Delivery)
Let every state transition request carry a client/gateway-generated `idempotency_key` $\kappa \in \text{UUIDv7}$ and payload digest $h_{\text{req}} = \text{SHA256}(\text{canonical\_bytes})$.
The `ledger_escrow` engine enforces a `UNIQUE(idempotency_key)` constraint inside the same `SERIALIZABLE` database transaction that commits journal entry $J$:
- If $\kappa$ is absent: execute transition, persist $(\kappa, h_{\text{req}}, \text{result\_snapshot}, J)$, commit.
- If $\kappa$ exists with $h' = h_{\text{req}}$: return cached `result_snapshot` with zero ledger mutation.
- If $\kappa$ exists with $h' \ne h_{\text{req}}$: reject with `409 Conflict` (`IDEMPOTENCY_PAYLOAD_MISMATCH`).
Therefore, arbitrary Daraja webhook retries or Kafka redeliveries mutate account balances **at most once** and **exactly once** upon valid receipt. $\blacksquare$

### 4.2 Append-Only SHA-256 Merkle Audit Chain
Every committed journal entry $J_t$ (and offline POS transaction) is hashed into leaf $L_t$:
$$L_t = \text{SHA256}\big(0\text{x}00 \;\|\; \text{seq}_t \;\|\; L_{t-1} \;\|\; \text{canonical\_json}(J_t)\big), \qquad L_0 = 0^{32}$$
and periodic batch roots $R_k = \text{MerkleRoot}(L_{kB+1}, \dots, L_{(k+1)B})$ are signed with Ed25519 via `/core/crypto_vault/`.

**Theorem 3 (Tamper Evident Detection):**
*Under collision resistance of SHA-256 and unforgeability of Ed25519, modifying, deleting, or reordering any historical journal entry $J_i$ ($i \le t$) invalidates $L_i$ and every subsequent chained hash $L_{i+1}, \dots, L_t$ and the signed root $R_k$ with overwhelming probability ($1 - 2^{-256}$).* $\blacksquare$
