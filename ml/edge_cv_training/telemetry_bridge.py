"""Encrypted Edge CV Clip Metadata Ingestion & November 2025 ODPC Retention Enforcer.

Aligns byte-for-byte with core/edge_cv/src/odpc_clip_vault.cpp ('SHOPYEC1' format)
and core/crypto_vault/src/vault_ed25519.c (Ed25519ph SHOPY-MANIFEST-V1 domain 4).
"""

from __future__ import annotations

from dataclasses import dataclass, field
import hashlib
import os
import struct
from typing import Iterable, Sequence

from cryptography.hazmat.primitives.ciphers.aead import AESGCM, ChaCha20Poly1305
from nacl import bindings, exceptions as nacl_exceptions

SHOPY_CLIP_MAGIC: bytes = b"SHOPYEC1"
SHOPY_CLIP_FIXED_HEADER_LEN: int = 56
SHOPY_NONCE_LEN: int = 12
SHOPY_TAG_LEN: int = 16
SHOPY_SIG_LEN: int = 64

CIPHER_AES_256_GCM: int = 1
CIPHER_CHACHA20_POLY1305: int = 2

SHOPY_DOMAIN_EDGE_CV_CLIP: int = 4
SHOPY_MANIFEST_PREFIX: bytes = b"SHOPY-MANIFEST-V1\x00"

MIN_RETENTION_DAYS: int = 14
MAX_RETENTION_DAYS: int = 30
MAX_CLIP_DURATION_MS: int = 10_000
MS_PER_DAY: int = 86_400_000

FACE_BIOMETRIC_CLASS_ID: int = 99
ALLOWED_CLASS_IDS: frozenset[int] = frozenset({1, 2, 3})


class ODPCComplianceError(ValueError):
    """Raised on any violation of ODPC November 2025 Recorded Media rules."""


class ClipVerificationError(ValueError):
    """Raised when clip binary envelope, AEAD structure, or Ed25519ph signature is invalid."""


def verify_ed25519_manifest_signature(
    domain: int,
    manifest: bytes,
    pubkey: bytes,
    signature: bytes,
) -> None:
    """Verify domain-separated Ed25519ph signature compatible with vault_ed25519.c."""
    if len(pubkey) != 32 or len(signature) != 64:
        raise ClipVerificationError("Invalid Ed25519 pubkey or signature length")

    state = bindings.crypto_sign_ed25519ph_state()
    bindings.crypto_sign_ed25519ph_update(state, SHOPY_MANIFEST_PREFIX)
    bindings.crypto_sign_ed25519ph_update(state, struct.pack("<I", domain))
    bindings.crypto_sign_ed25519ph_update(state, struct.pack("<Q", len(manifest)))
    bindings.crypto_sign_ed25519ph_update(
        state, manifest if len(manifest) > 0 else b"\x00"
    )
    try:
        bindings.crypto_sign_ed25519ph_final_verify(state, signature, pubkey)
    except nacl_exceptions.BadSignatureError as exc:
        raise ClipVerificationError("Ed25519ph clip manifest signature verification failed") from exc


def sign_ed25519_manifest(domain: int, manifest: bytes, sk_64: bytes) -> bytes:
    """Sign domain-separated Ed25519ph manifest compatible with vault_ed25519.c."""
    if len(sk_64) != 64:
        raise ValueError("Ed25519 secret key must be 64 bytes")
    state = bindings.crypto_sign_ed25519ph_state()
    bindings.crypto_sign_ed25519ph_update(state, SHOPY_MANIFEST_PREFIX)
    bindings.crypto_sign_ed25519ph_update(state, struct.pack("<I", domain))
    bindings.crypto_sign_ed25519ph_update(state, struct.pack("<Q", len(manifest)))
    bindings.crypto_sign_ed25519ph_update(
        state, manifest if len(manifest) > 0 else b"\x00"
    )
    return bindings.crypto_sign_ed25519ph_final_create(state, sk_64)


def seal_synthetic_clip_envelope(
    *,
    duka_id: str,
    camera_id: str,
    event_id: int,
    clip_start_ms: int,
    clip_end_ms: int,
    created_at_ms: int,
    plaintext_h264: bytes,
    enc_key: bytes,
    ed25519_seckey_64: bytes,
    use_chacha20: bool = False,
) -> bytes:
    """Create a sealed SHOPYEC1 envelope matching odpc_clip_vault.cpp byte-for-byte."""
    if len(enc_key) != 32:
        raise ValueError("enc_key must be 32 bytes")
    if not plaintext_h264:
        raise ValueError("plaintext_h264 must be non-empty")

    duka_b = duka_id.encode("utf-8")
    cam_b = camera_id.encode("utf-8")
    cipher_id = CIPHER_CHACHA20_POLY1305 if use_chacha20 else CIPHER_AES_256_GCM

    aad = bytearray(SHOPY_CLIP_MAGIC)
    aad.extend(struct.pack("<II", 1, cipher_id))
    aad.extend(struct.pack("<QQQQ", event_id, clip_start_ms, clip_end_ms, created_at_ms))
    aad.extend(struct.pack("<HHI", len(duka_b), len(cam_b), len(plaintext_h264)))
    aad.extend(duka_b)
    aad.extend(cam_b)

    nonce = os.urandom(SHOPY_NONCE_LEN)
    aead = ChaCha20Poly1305(enc_key) if use_chacha20 else AESGCM(enc_key)
    ct_and_tag = aead.encrypt(nonce, plaintext_h264, bytes(aad))
    ct = ct_and_tag[:-SHOPY_TAG_LEN]
    tag = ct_and_tag[-SHOPY_TAG_LEN:]

    signed_body = bytes(aad) + nonce + tag + ct
    sig = sign_ed25519_manifest(SHOPY_DOMAIN_EDGE_CV_CLIP, signed_body, ed25519_seckey_64)
    return signed_body + sig


@dataclass(frozen=True)
class ParsedClipMetadata:
    duka_id: str
    camera_id: str
    event_id: int
    cipher_id: int
    clip_start_ms: int
    clip_end_ms: int
    created_at_ms: int
    ciphertext_len: int
    envelope_sha256_hex: str
    retention_days: int
    purge_due_at_ms: int
    detected_class_ids: tuple[int, ...]


def parse_and_verify_clip_envelope(
    envelope: bytes,
    *,
    expected_pubkey: bytes,
    retention_days: int = MIN_RETENTION_DAYS,
    detected_class_ids: Sequence[int] = (1,),
) -> ParsedClipMetadata:
    """Validate ODPC Nov 2025 compliance, SHOPYEC1 framing, and Ed25519ph signature."""
    if not (MIN_RETENTION_DAYS <= retention_days <= MAX_RETENTION_DAYS):
        raise ODPCComplianceError(
            f"retention_days={retention_days} outside ODPC [14, 30] days mandate"
        )
    if not detected_class_ids:
        raise ODPCComplianceError("At least one non-biometric motion class_id is required")
    for cid in detected_class_ids:
        if cid == FACE_BIOMETRIC_CLASS_ID or cid not in ALLOWED_CLASS_IDS:
            raise ODPCComplianceError(
                f"Detected class_id={cid} forbidden by ODPC zero-biometric ban"
            )

    min_len = SHOPY_CLIP_FIXED_HEADER_LEN + SHOPY_NONCE_LEN + SHOPY_TAG_LEN + SHOPY_SIG_LEN + 1
    if len(envelope) < min_len:
        raise ClipVerificationError(
            f"Clip envelope too small ({len(envelope)} bytes); unencrypted video rejected"
        )
    if envelope[:4] == b"\x00\x00\x00\x01" or envelope[:3] == b"\x00\x00\x01":
        raise ODPCComplianceError("Plaintext Annex-B H.264 stream rejected under ODPC rules")
    if envelope[:8] != SHOPY_CLIP_MAGIC:
        raise ClipVerificationError("Invalid SHOPYEC1 magic header (unencrypted upload rejected)")

    version, cipher_id = struct.unpack_from("<II", envelope, 8)
    if version != 1 or cipher_id not in (CIPHER_AES_256_GCM, CIPHER_CHACHA20_POLY1305):
        raise ClipVerificationError(f"Unsupported clip version={version} or cipher_id={cipher_id}")

    event_id, clip_start_ms, clip_end_ms, created_at_ms = struct.unpack_from("<QQQQ", envelope, 16)
    duka_len, cam_len, ct_len = struct.unpack_from("<HHI", envelope, 48)

    if clip_end_ms < clip_start_ms or (clip_end_ms - clip_start_ms) > MAX_CLIP_DURATION_MS:
        raise ODPCComplianceError(
            f"Clip duration {(clip_end_ms - clip_start_ms)} ms exceeds ODPC 10,000 ms cap"
        )

    aad_len = SHOPY_CLIP_FIXED_HEADER_LEN + duka_len + cam_len
    expected_total = aad_len + SHOPY_NONCE_LEN + SHOPY_TAG_LEN + ct_len + SHOPY_SIG_LEN
    if len(envelope) != expected_total:
        raise ClipVerificationError(
            f"Envelope length {len(envelope)} != expected {expected_total}"
        )

    duka_id = envelope[SHOPY_CLIP_FIXED_HEADER_LEN : SHOPY_CLIP_FIXED_HEADER_LEN + duka_len].decode(
        "utf-8"
    )
    camera_id = envelope[
        SHOPY_CLIP_FIXED_HEADER_LEN + duka_len : aad_len
    ].decode("utf-8")

    signed_body = envelope[:-SHOPY_SIG_LEN]
    signature = envelope[-SHOPY_SIG_LEN:]
    verify_ed25519_manifest_signature(SHOPY_DOMAIN_EDGE_CV_CLIP, signed_body, expected_pubkey, signature)

    purge_due_at_ms = created_at_ms + retention_days * MS_PER_DAY
    return ParsedClipMetadata(
        duka_id=duka_id,
        camera_id=camera_id,
        event_id=event_id,
        cipher_id=cipher_id,
        clip_start_ms=clip_start_ms,
        clip_end_ms=clip_end_ms,
        created_at_ms=created_at_ms,
        ciphertext_len=ct_len,
        envelope_sha256_hex=hashlib.sha256(envelope).hexdigest(),
        retention_days=retention_days,
        purge_due_at_ms=purge_due_at_ms,
        detected_class_ids=tuple(int(c) for c in detected_class_ids),
    )


def decrypt_clip_in_ram_for_audit(
    envelope: bytes,
    *,
    enc_key: bytes,
    expected_pubkey: bytes,
) -> bytes:
    """Verify Ed25519ph + decrypt AEAD clip strictly in RAM for Control Tower dispute audits."""
    meta = parse_and_verify_clip_envelope(envelope, expected_pubkey=expected_pubkey)
    duka_b = meta.duka_id.encode("utf-8")
    cam_b = meta.camera_id.encode("utf-8")
    aad_len = SHOPY_CLIP_FIXED_HEADER_LEN + len(duka_b) + len(cam_b)

    aad = envelope[:aad_len]
    nonce = envelope[aad_len : aad_len + SHOPY_NONCE_LEN]
    tag = envelope[aad_len + SHOPY_NONCE_LEN : aad_len + SHOPY_NONCE_LEN + SHOPY_TAG_LEN]
    ct = envelope[aad_len + SHOPY_NONCE_LEN + SHOPY_TAG_LEN : -SHOPY_SIG_LEN]

    aead = (
        ChaCha20Poly1305(enc_key)
        if meta.cipher_id == CIPHER_CHACHA20_POLY1305
        else AESGCM(enc_key)
    )
    return aead.decrypt(nonce, ct + tag, aad)


@dataclass
class ClipMetadataRegistry:
    """In-memory / bridge registry enforcing allowlisted models & 14-30 day ODPC purge."""

    trusted_model_sha256: set[str] = field(default_factory=set)
    _records: dict[tuple[str, int], ParsedClipMetadata] = field(default_factory=dict)

    def ingest_encrypted_clip(
        self,
        envelope: bytes,
        *,
        expected_pubkey: bytes,
        model_sha256_hex: str,
        retention_days: int = MIN_RETENTION_DAYS,
        detected_class_ids: Sequence[int] = (1,),
    ) -> ParsedClipMetadata:
        if model_sha256_hex not in self.trusted_model_sha256:
            raise ODPCComplianceError(
                f"Untrusted or unverified edge model hash rejected: {model_sha256_hex}"
            )
        meta = parse_and_verify_clip_envelope(
            envelope,
            expected_pubkey=expected_pubkey,
            retention_days=retention_days,
            detected_class_ids=detected_class_ids,
        )
        self._records[(meta.duka_id, meta.event_id)] = meta
        return meta

    def sweep_expired_clips(
        self,
        now_ms: int,
        *,
        pinned_dispute_event_ids: Iterable[int] = (),
    ) -> list[ParsedClipMetadata]:
        pinned = set(int(e) for e in pinned_dispute_event_ids)
        purged: list[ParsedClipMetadata] = []
        keep: dict[tuple[str, int], ParsedClipMetadata] = {}
        for key, meta in self._records.items():
            if meta.event_id not in pinned and now_ms >= meta.purge_due_at_ms:
                purged.append(meta)
            else:
                keep[key] = meta
        self._records = keep
        return purged

    @property
    def active_count(self) -> int:
        return len(self._records)
