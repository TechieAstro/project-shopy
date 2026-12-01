"""24-Hour Human-in-the-Loop (HITL) Compliance Review Queue (ODPC Section 35).

Matches PostgreSQL credit_facilities.hitl_review_status states:
  PENDING_24H -> APPROVED | OVERRIDDEN | UPHELD
"""

from __future__ import annotations

from dataclasses import dataclass, replace
from enum import Enum
import sqlite3
import json
import time
from typing import Any
import uuid


class HITLStatus(str, Enum):
    PENDING_24H = "PENDING_24H"
    APPROVED = "APPROVED"
    OVERRIDDEN = "OVERRIDDEN"
    UPHELD = "UPHELD"


@dataclass(frozen=True)
class HITLReviewTicket:
    ticket_id: str
    duka_id: str
    linked_b2b_order_id: str
    decision_outcome: str
    recommended_principal_cents: int
    verified_14d_cogs_cents: int
    predicted_pd: float
    shap_reason_codes: dict[str, Any]
    explanation_en: str
    explanation_sw: str
    status: HITLStatus
    created_at_epoch_s: int
    sla_deadline_epoch_s: int
    merchant_appeal_note: str | None = None
    reviewer_id: str | None = None
    reviewer_rationale: str | None = None
    reviewed_at_epoch_s: int | None = None

    def is_overdue(self, now_epoch_s: int) -> bool:
        return self.status == HITLStatus.PENDING_24H and now_epoch_s > self.sla_deadline_epoch_s


class HITLComplianceQueue:
    """Thread/process-safe SQLite-backed (default ':memory:') 24h HITL review queue."""

    SLA_SECONDS: int = 24 * 3600

    def __init__(self, db_path: str = ":memory:") -> None:
        self._conn = sqlite3.connect(db_path, check_same_thread=False)
        self._conn.execute(
            """
            CREATE TABLE IF NOT EXISTS hitl_review_queue (
                ticket_id TEXT PRIMARY KEY,
                duka_id TEXT NOT NULL,
                linked_b2b_order_id TEXT NOT NULL,
                decision_outcome TEXT NOT NULL,
                recommended_principal_cents INTEGER NOT NULL,
                verified_14d_cogs_cents INTEGER NOT NULL,
                predicted_pd REAL NOT NULL,
                shap_reason_codes_json TEXT NOT NULL,
                explanation_en TEXT NOT NULL,
                explanation_sw TEXT NOT NULL,
                status TEXT NOT NULL,
                created_at_epoch_s INTEGER NOT NULL,
                sla_deadline_epoch_s INTEGER NOT NULL,
                merchant_appeal_note TEXT,
                reviewer_id TEXT,
                reviewer_rationale TEXT,
                reviewed_at_epoch_s INTEGER
            )
            """
        )
        self._conn.commit()

    def close(self) -> None:
        self._conn.close()

    def enqueue(
        self,
        *,
        duka_id: str,
        linked_b2b_order_id: str,
        decision_outcome: str,
        recommended_principal_cents: int,
        verified_14d_cogs_cents: int,
        predicted_pd: float,
        shap_reason_codes: dict[str, Any],
        explanation_en: str,
        explanation_sw: str,
        now_epoch_s: int | None = None,
    ) -> HITLReviewTicket:
        ts = int(time.time()) if now_epoch_s is None else int(now_epoch_s)
        ticket = HITLReviewTicket(
            ticket_id=str(uuid.uuid4()),
            duka_id=duka_id,
            linked_b2b_order_id=linked_b2b_order_id,
            decision_outcome=decision_outcome,
            recommended_principal_cents=int(recommended_principal_cents),
            verified_14d_cogs_cents=int(verified_14d_cogs_cents),
            predicted_pd=float(predicted_pd),
            shap_reason_codes=shap_reason_codes,
            explanation_en=explanation_en,
            explanation_sw=explanation_sw,
            status=HITLStatus.PENDING_24H,
            created_at_epoch_s=ts,
            sla_deadline_epoch_s=ts + self.SLA_SECONDS,
        )
        self._conn.execute(
            """
            INSERT INTO hitl_review_queue (
                ticket_id, duka_id, linked_b2b_order_id, decision_outcome,
                recommended_principal_cents, verified_14d_cogs_cents, predicted_pd,
                shap_reason_codes_json, explanation_en, explanation_sw, status,
                created_at_epoch_s, sla_deadline_epoch_s
            ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            """,
            (
                ticket.ticket_id,
                ticket.duka_id,
                ticket.linked_b2b_order_id,
                ticket.decision_outcome,
                ticket.recommended_principal_cents,
                ticket.verified_14d_cogs_cents,
                ticket.predicted_pd,
                json.dumps(ticket.shap_reason_codes, sort_keys=True),
                ticket.explanation_en,
                ticket.explanation_sw,
                ticket.status.value,
                ticket.created_at_epoch_s,
                ticket.sla_deadline_epoch_s,
            ),
        )
        self._conn.commit()
        return ticket

    def record_merchant_appeal(self, ticket_id: str, appeal_note: str) -> HITLReviewTicket:
        if not appeal_note.strip():
            raise ValueError("appeal_note must not be empty")
        self._conn.execute(
            "UPDATE hitl_review_queue SET merchant_appeal_note = ? WHERE ticket_id = ?",
            (appeal_note.strip(), ticket_id),
        )
        self._conn.commit()
        return self.get_ticket(ticket_id)

    def resolve(
        self,
        ticket_id: str,
        *,
        disposition: HITLStatus,
        reviewer_id: str,
        rationale: str,
        now_epoch_s: int | None = None,
    ) -> HITLReviewTicket:
        if disposition not in (HITLStatus.APPROVED, HITLStatus.OVERRIDDEN, HITLStatus.UPHELD):
            raise ValueError(f"Invalid HITL disposition: {disposition}")
        if not reviewer_id.strip() or not rationale.strip():
            raise ValueError("reviewer_id and rationale are mandatory under ODPC Section 35")
        existing = self.get_ticket(ticket_id)
        if existing.status != HITLStatus.PENDING_24H:
            raise ValueError(f"Ticket {ticket_id} already resolved with status {existing.status}")

        ts = int(time.time()) if now_epoch_s is None else int(now_epoch_s)
        self._conn.execute(
            """
            UPDATE hitl_review_queue
            SET status = ?, reviewer_id = ?, reviewer_rationale = ?, reviewed_at_epoch_s = ?
            WHERE ticket_id = ?
            """,
            (disposition.value, reviewer_id.strip(), rationale.strip(), ts, ticket_id),
        )
        self._conn.commit()
        return self.get_ticket(ticket_id)

    def get_ticket(self, ticket_id: str) -> HITLReviewTicket:
        row = self._conn.execute(
            "SELECT * FROM hitl_review_queue WHERE ticket_id = ?", (ticket_id,)
        ).fetchone()
        if row is None:
            raise KeyError(f"Unknown HITL ticket_id: {ticket_id}")
        return self._row_to_ticket(row)

    def list_pending(self, now_epoch_s: int | None = None) -> list[HITLReviewTicket]:
        rows = self._conn.execute(
            "SELECT * FROM hitl_review_queue WHERE status = 'PENDING_24H' ORDER BY sla_deadline_epoch_s ASC"
        ).fetchall()
        tickets = [self._row_to_ticket(r) for r in rows]
        if now_epoch_s is not None:
            # Ensure overdue tickets surface first cleanly (already ordered ascending)
            return tickets
        return tickets

    def list_overdue(self, now_epoch_s: int) -> list[HITLReviewTicket]:
        rows = self._conn.execute(
            "SELECT * FROM hitl_review_queue WHERE status = 'PENDING_24H' AND sla_deadline_epoch_s < ? ORDER BY sla_deadline_epoch_s ASC",
            (int(now_epoch_s),),
        ).fetchall()
        return [self._row_to_ticket(r) for r in rows]

    @staticmethod
    def _row_to_ticket(row: tuple[Any, ...]) -> HITLReviewTicket:
        return HITLReviewTicket(
            ticket_id=row[0],
            duka_id=row[1],
            linked_b2b_order_id=row[2],
            decision_outcome=row[3],
            recommended_principal_cents=row[4],
            verified_14d_cogs_cents=row[5],
            predicted_pd=row[6],
            shap_reason_codes=json.loads(row[7]),
            explanation_en=row[8],
            explanation_sw=row[9],
            status=HITLStatus(row[10]),
            created_at_epoch_s=row[11],
            sla_deadline_epoch_s=row[12],
            merchant_appeal_note=row[13],
            reviewer_id=row[14],
            reviewer_rationale=row[15],
            reviewed_at_epoch_s=row[16],
        )
