# Formal Mathematical Specification: CVRPTW-SoC, Anti-Subsidy Gate, and Tripartite Matching

- **Document ID:** `MATH-ROUTING-001`
- **Target Modules:** `/core/simd_math/` (C++23 AVX2/NEON), `/services/routing_engine/` (Rust)
- **Pilot Domain:** Zimmerman Ward, Nairobi ($1.9\text{ km}^2$, $150$ *dukas*, $18\text{–}20$ EV riders, $\approx 700$ daily B2C orders)

---

## 1. Graph & Network Formulation

Let the ward transportation network be a directed weighted graph $G = (V, E)$, where:
- $V = \{0\} \cup V_{\text{duka}} \cup V_{\text{cons}} \cup V_{\text{swap}}$:
  - $0$: Dispatch hub / anchor origin.
  - $V_{\text{duka}}$: Pickup micro-fulfillment nodes ($|V_{\text{duka}}| \le 150$).
  - $V_{\text{cons}}$: Consumer Plus Code delivery centroids.
  - $V_{\text{swap}}$: Battery swap stations (Spiro urban swap kiosks; $\emptyset$ for self-contained Roam Air dual-battery swaps when operating in off-swap zones).
- Each arc $(i, j) \in E$ carries precomputed Contraction Hierarchies shortest-path metrics:
  - $d_{ij} \in \mathbb{R}_{\ge 0}$: road distance in meters.
  - $\tau_{ij} \in \mathbb{R}_{\ge 0}$: expected travel time in seconds.
  - $\Delta e_{ij}(m) \in [0, 1]$: normalized battery State-of-Charge (SoC) fraction consumed traversing $(i,j)$ with cumulative payload mass $m \in [0, 230]\text{ kg}$, modeled monotonically as:
    $$\Delta e_{ij}(m) = \frac{d_{ij}}{R_{\text{oem}}} \left(1 + \alpha_{\text{load}} \frac{m}{230} + \alpha_{\text{grade}} \max(0, \text{grade}_{ij})\right)$$
    where $R_{\text{oem}}$ is the OEM nominal range in meters (e.g., dual-battery Roam Air vs single-pack Spiro) and $\alpha_{\text{load}}, \alpha_{\text{grade}} \ge 0$.

### 1.1 Fleet & Order Parameters
- **Fleet $\mathcal{K}$:** $|\mathcal{K}| \in [18, 20]$ EV riders. Each rider $k \in \mathcal{K}$ has:
  - Maximum payload mass: $Q_{\max} = 230.0\text{ kg}$
  - Maximum cargo volume: $V_{\max} = 70.0\text{ L}$
  - Minimum return-to-swap reserve: $SoC_{\min} = 0.18$ ($18\%$)
  - OEM battery architecture $\text{oem}(k) \in \{\text{SPIRO\_SWAP}, \text{ROAM\_DUAL}\}$
- **Orders $\mathcal{O}$:** Each B2C order $o \in \mathcal{O}$ has:
  - Basket value in integer cents: $P_o \in \mathbb{Z}_{>0}$ (`KesCents`)
  - Pickup node $p(o) \in V_{\text{duka}}$, dropoff node $c(o) \in V_{\text{cons}}$
  - Mass $q_o > 0$ ($\text{kg}$), volume $v_o > 0$ ($\text{L}$)
  - Mtaa Wave 30-minute SLA window $[a_{c(o)}, b_{c(o)}]$ with $b_{c(o)} - a_{c(o)} \le 1800\text{ s}$.

---

## 2. MILP Formulation of CVRPTW-SoC

Let binary decision variable $x_{ijk} \in \{0, 1\}$ equal $1$ iff rider $k \in \mathcal{K}$ traverses arc $(i,j)$ directly.
Let $t_{ik} \ge 0$ be arrival time at node $i$, $q_{ik} \ge 0$ cumulative mass after serving $i$, $v_{ik} \ge 0$ cumulative volume after serving $i$, and $SoC_{ik} \in [0, 1]$ battery State-of-Charge upon arriving at $i$. Let $s_i \ge 0$ be service dwell time (QR/OTP handover), and $T_i = \max(0, t_{ik} - b_i)$ be soft tardiness (hard cutoff at grace bound $b_i + \Delta_{\text{grace}}$).

### 2.1 Objective Function
Minimize total dead kilometers (empty repositioning distance) plus weighted travel distance and SLA tardiness:
$$\min \quad \lambda_{\text{dead}} \sum_{k \in \mathcal{K}} \sum_{(i,j) \in E} d_{ij} \cdot \mathbb{I}(q_{ik} = 0)\, x_{ijk} + \lambda_{\text{dist}} \sum_{k \in \mathcal{K}} \sum_{(i,j) \in E} d_{ij}\, x_{ijk} + \lambda_{\text{tardy}} \sum_{i \in V_{\text{cons}}} T_i$$
with weights $\lambda_{\text{dead}}, \lambda_{\text{dist}}, \lambda_{\text{tardy}} > 0$.

### 2.2 Structural Constraints
1. **Flow Conservation & Precedence (Pickup-Before-Delivery):**
   $$\sum_{j} x_{p(o)jk} = \sum_{j} x_{c(o)jk}, \qquad t_{p(o)k} + s_{p(o)} + \tau_{p(o),c(o)} \le t_{c(o)k}$$
2. **Payload Mass & Volume Limits:**
   $$0 \le q_{ik} \le 230.0\text{ kg}, \qquad 0 \le v_{ik} \le 70.0\text{ L} \qquad \forall i \in V, \, k \in \mathcal{K}$$
3. **Time Windows & Mtaa Wave 30-Minute SLA:**
   $$a_i \le t_{ik} \le b_i + T_i, \qquad t_{ik} + s_i + \tau_{ij} - M(1 - x_{ijk}) \le t_{jk}$$
4. **Battery State-of-Charge (SoC) & 18% Return-to-Swap Reserve:**
   - For non-swap nodes $j \notin V_{\text{swap}}$:
     $$SoC_{jk} \le SoC_{ik} - \Delta e_{ij}(q_{ik}) + (1 - x_{ijk})$$
   - For swap nodes $j \in V_{\text{swap}}$ (Spiro kiosk exchange or Roam Air dual-pack switch):
     $$SoC_{jk} = 1.00 \quad (\text{upon swap dwell } s_{\text{swap}})$$
   - **Hard Safety Reserve Invariant:** At every consumer/duka node $i$ along route $k$, the rider must retain sufficient charge to reach the nearest feasible swap/depot node $w^*(i) \in V_{\text{swap}} \cup \{0\}$ with at least $18\%$ SoC remaining:
     $$SoC_{ik} \ge 0.18 + \min_{w \in V_{\text{swap}} \cup \{0\}} \Delta e_{i,w}(0) \qquad \forall i \text{ visited by } k$$

---

## 3. Hard Anti-Subsidy Micro-Order Gate Theorem

Let $C_{\text{rider}} \in \mathbb{Z}_{>0}$ be the rider marginal dispatch cost per standalone trip (in integer cents), $F_{\text{deliv}}(P)$ be the consumer delivery fee + micro-fulfillment take-rate revenue on a basket of value $P$, and $\text{GM}_{\text{platform}}(P)$ be the gross platform revenue before rider dispatch cost.

**Theorem 1 (Unbatched Sub-KES 250 Negative Margin & Mtaa Wave Viability).**
*Suppose a standalone unbatched express trip incurs baseline dispatch cost $C_{\text{solo}}$ (amortized rider wage, energy, and insurance per dedicated trip) and platform B2C take-rate + fee $\gamma P + f_0$ exceeds $C_{\text{solo}}$ only when $P \ge P_{\min} = 25000$ cents ($\text{KES } 250.00$). Then:*
1. *Any standalone express delivery with $P < 25000$ has strictly negative contribution margin:*
   $$\text{CM}_{\text{solo}}(P) = \gamma P + f_0 - C_{\text{solo}} < 0 \quad \forall P < 25000.$$
2. *Routing sub-KES 250 baskets exclusively into a Mtaa Wave compound loop $B$ within a $1\text{–}2\text{ km}$ estate geofence of cardinality $|B| \ge 3$ drops over a $30\text{-minute}$ batch window reduces per-order marginal rider cost to $C_{\text{wave}}(B) = \frac{C_{\text{loop}} + (|B|-1)c_{\text{stop}}}{|B|}$. Whenever $\gamma P + f_0 - C_{\text{wave}}(B) \ge 300$ cents ($\text{KES } 3.00$), every order in $B$ achieves strictly positive contribution margin.*

**Proof (Constructive Enforcement in Routing Engine).**
1. In Zimmerman Ward ($1.9\text{ km}^2$), a dedicated point-to-point trip averages $d_{\text{solo}} \approx 1.4\text{ km}$ round-trip plus pickup/drop dwell ($\approx 12\text{ min}$). With rider time + EV energy cost $C_{\text{solo}} \approx 4500\text{ cents}$ ($\text{KES } 45.00$) and blended platform take + consumer micro-fee $\approx 18\%$ of basket, break-even requires $0.18 P \ge 4500 \iff P \ge 25000\text{ cents}$ ($\text{KES } 250.00$). Thus any solo dispatch with $P < 25000$ guarantees $\text{CM}_{\text{solo}}(P) < 0$.
2. In a Mtaa Wave compound loop of $|B| \ge 3$ stops inside a $1\text{–}2\text{ km}$ estate geofence, the marginal inter-stop distance between nearby households is $\delta \approx 250\text{–}350\text{ m}$ ($\approx 2.5\text{ min}$ per incremental stop). Total loop cost $C_{\text{loop}}(3) \approx C_{\text{solo}} + 2 c_{\text{stop}}$ yields per-order cost $C_{\text{wave}}(3) \approx \frac{4500 + 2(1200)}{3} = 2300\text{ cents}$ ($\text{KES } 23.00$). Even on a $\text{KES } 150.00$ ($15000$ cent) micro-basket with $\text{KES } 29.00$ ($2900$ cent) blended revenue, $\text{CM}_{\text{wave}} = 2900 - 2300 = +600\text{ cents} \ge +300\text{ cents}$ ($\text{H3}$ target).
3. **Hard Gate Rule:** The routing engine enforces the domain invariant:
   $$\text{eligible\_for\_solo\_express}(o) \iff P_o \ge 25000.$$
   For $P_o < 25000$, solo route generation is forbidden in the feasible set $\mathcal{X}$; $o$ enters Mtaa Wave buffer $\mathcal{B}_w$ and is dispatched only inside a route containing $\ge 3$ drops (or upgraded upon merchant/consumer batch completion within the 30-min wave timer). $\blacksquare$

---

## 4. Exact Shortest Paths (Contraction Hierarchies + $A^*$) & Metaheuristic Solver

### 4.1 Contraction Hierarchies (CH) + Bidirectional $A^*$ Optimality
For sub-millisecond $N \times M$ distance/time matrix generation over the Nairobi/Zimmerman road graph $G=(V,E)$:
- **Offline Preprocessing:** Assign total vertex ordering $\pi: V \to \{1, \dots, |V|\}$ by edge-difference + deleted-neighbors heuristic. Contract vertices $u$ in order $\pi$: whenever a shortest path $v \to u \to w$ is unique, insert shortcut arc $(v, w)$ with weight $w(v,w) = w(v,u) + w(u,w)$.
- **Query Correctness:** Run bidirectional Dijkstra / $A^*$ on the upward CH graph $G^{\uparrow} = \{(u,v) \in E^+ : \pi(u) < \pi(v)\}$ from source $s$ and downward graph $G^{\downarrow} = \{(u,v) \in E^+ : \pi(v) < \pi(u)\}$ from target $t$, using Euclidean planar projection (computed in `simd_math` via AVX2/NEON) as a consistent heuristic lower bound $h(u) \le d^*(u, t)$.
- **Theorem 2 (CH Exactness):** *For any $(s,t)$, let $P^*$ be a shortest path in $G$ and $u^* = \arg\max_{u \in P^*} \pi(u)$. By induction on contracted vertices below $u^*$, every subpath of $P^*$ before $u^*$ has a shortcut representation in $G^\uparrow$ of equal weight, and every subpath after $u^*$ has a shortcut representation in $G^\downarrow$ of equal weight. Thus $\min_{u \in V} (d^\uparrow(s,u) + d^\downarrow(u,t)) = d_G^*(s,t)$.* $\blacksquare$

### 4.2 Parallel Tempering + Tabu Search
Given the NP-hard CVRPTW-SoC combinatorial assignment across 30-minute Mtaa Waves:
- **Replicas:** Maintain $R$ parallel Markov chains at inverse temperatures $\beta_1 > \beta_2 > \dots > \beta_R$ (with $\beta_1$ near-greedy exploitation and $\beta_R$ exploratory).
- **Feasibility-Preserving Move Operators:**
  1. `IntraRoute-2Opt*`: Reverses sub-chains within a rider's loop; accepted only if capacity ($230\text{ kg}, 70\text{ L}$), time-window precedence, and $\ge 18\%$ SoC invariants hold in $O(1)$ prefix/suffix checks.
  2. `InterRoute-Relocate / Swap`: Moves or exchanges an entire `(pickup, dropoff)` order pair between riders.
  3. `Wave-Merge`: Combines two under-filled Mtaa Wave clusters ($\ge 3$ drops invariant maintained).
  4. `SwapStation-Insert`: Inserts $w \in V_{\text{swap}}$ ahead of the earliest node violating the $18\%$ return reserve.
- **Tabu Tenure & Replica Swap:** Maintain a short-term Tabu list over recently moved `(order_id, rider_id)` pairs (aspiration criterion overrides Tabu if a new global incumbent is found). Periodically propose replica exchange $(r, r+1)$ with Metropolis acceptance probability:
  $$p_{\text{swap}} = \min\left(1, \exp\big((\beta_r - \beta_{r+1})(E(x_r) - E(x_{r+1}))\big)\right).$$

---

## 5. Bipartite & Tripartite Order-to-Duka-to-Rider Matching

For unanchored consumer orders (where the consumer requests a SKU basket rather than locking a specific shop), SHOPY solves a **Min-Cost Max-Flow** / **Hungarian (Kuhn-Munkres)** assignment over a weighted bipartite graph $\mathcal{G} = (\mathcal{O}_u \cup \mathcal{D}, \mathcal{E})$ (and tripartite extension with rider insertion cost $\Delta C_{\text{ins}}$).

### 5.1 CAK-Compliant Edge Cost Function
For order $o \in \mathcal{O}_u$ and eligible *duka* $d \in \mathcal{D}$ (having `available_base_units >= qty(o)`):
$$c(o, d, k) = w_1 \cdot \text{SLA\_penalty}(d) + w_2 \cdot \text{dist}(d, c(o)) + w_3 \cdot \text{FIFO\_urgency}(d, o) + w_4 \cdot \Delta C_{\text{ins}}(k, d, c(o)) + w_5 \cdot P_{o,d}$$
where:
- $\text{FIFO\_urgency}(d, o) = -\exp(-\Delta t_{\text{expiry}}(d, o) / \tau_{\text{exp}})$ prioritizes clearing near-expiry stock safely before spoilage.
- $P_{o,d}$ is the merchant's own basket total in cents.
- **CAK Section 21(4) Zero-RRP-Bias Invariant:**
  $$\frac{\partial c(o, d, k)}{\partial \,\text{non\_binding\_rrp\_cents}} \equiv 0.$$
  Merchant deviation above or below producer RRP **never** enters $c(o,d,k)$ or $\text{SLA\_penalty}(d)$.

### 5.2 Kuhn-Munkres Optimality
Padding the cost matrix to square dimension $n = \max(|\mathcal{O}_u|, |\mathcal{D}_{\text{slots}}|)$ with dummy sinks of cost $M_{\infty}$, the Hungarian algorithm maintains dual node potentials $(u_i, v_j)$ satisfying $u_i + v_j \le c_{ij}$ and augments along zero-reduced-cost alternating trees until a perfect matching is found in $O(n^3)$ time. By LP strong duality, $\sum_{(i,j)\in M^*} c_{ij} = \sum_i u_i + \sum_j v_j$, guaranteeing global minimum total matching cost. $\blacksquare$
