"""Ed25519 私钥/公钥文件解析与 PEM 导出。"""

from __future__ import annotations

import base64
from pathlib import Path
from typing import Tuple

from .ed25519 import ed25519_pubkey
from .errors import manifest_die as die

_PKCS8_PREFIX = bytes.fromhex("302e020100300506032b657004220420")
_SPKI_PREFIX = bytes.fromhex("302a300506032b6570032100")


def _pem_der_body(text: str) -> bytes:
    b64 = "".join(line for line in text.splitlines()
                  if not line.startswith("-----"))
    try:
        return base64.b64decode("".join(b64.split()))
    except Exception as exc:
        die(f"PEM 内容无法解码：{exc}")


def _decode_raw_key(text: str, decoder) -> bytes | None:
    try:
        decoded = decoder(text)
    except Exception:
        return None
    return decoded if len(decoded) == 32 else None


def load_private_seed(path: Path) -> bytes:
    """从 PEM（PKCS#8）或裸种子文件（base64 / hex / 二进制）读种子。"""
    raw = path.read_bytes()
    text = raw.decode("ascii", "ignore").strip()
    if "-----BEGIN" in text:
        der = _pem_der_body(text)
        if der.startswith(_PKCS8_PREFIX) and len(der) == len(_PKCS8_PREFIX) + 32:
            return der[-32:]
        die("私钥不是 Ed25519 PKCS#8 PEM（期望 32 字节种子结构）")
    if len(raw) == 32:
        return raw
    for decoder in (lambda value: base64.b64decode(value, validate=True),
                    bytes.fromhex):
        decoded = _decode_raw_key(text, decoder)
        if decoded is not None:
            return decoded
    die(f"私钥格式无法识别（需要 Ed25519 PKCS#8 PEM 或 32 字节种子）：{path}")


def load_public_bytes(path: Path) -> bytes:
    """从 PEM（SPKI）或裸公钥文件（base64 / hex / 二进制）读公钥。"""
    raw = path.read_bytes()
    text = raw.decode("ascii", "ignore").strip()
    if "-----BEGIN" in text:
        der = _pem_der_body(text)
        if der.startswith(_SPKI_PREFIX) and len(der) == len(_SPKI_PREFIX) + 32:
            return der[-32:]
        die("公钥不是 Ed25519 SPKI PEM（期望 32 字节公钥结构）")
    if len(raw) == 32:
        return raw
    for decoder in (lambda value: base64.b64decode(value, validate=True),
                    bytes.fromhex):
        decoded = _decode_raw_key(text, decoder)
        if decoded is not None:
            return decoded
    die(f"公钥格式无法识别（需要 Ed25519 SPKI PEM 或 32 字节公钥）：{path}")


def write_pem_pair(seed: bytes, dir_path: Path, stem: str) -> Tuple[Path, Path]:
    """把种子导出成标准 PKCS#8 / SPKI PEM（客户端编译 trust anchor 用）。"""
    def b64_lines(data: bytes) -> str:
        enc = base64.b64encode(data).decode("ascii")
        return "\n".join(enc[i:i + 64] for i in range(0, len(enc), 64))

    priv = dir_path / f"{stem}.pem"
    pub = dir_path / f"{stem}_pub.pem"
    priv_der = _PKCS8_PREFIX + seed
    pub_der = _SPKI_PREFIX + ed25519_pubkey(seed)
    priv.write_text(
        "-----BEGIN PRIVATE KEY-----\n" + b64_lines(priv_der)
        + "\n-----END PRIVATE KEY-----\n", encoding="ascii")
    pub.write_text(
        "-----BEGIN PUBLIC KEY-----\n" + b64_lines(pub_der)
        + "\n-----END PUBLIC KEY-----\n", encoding="ascii")
    return priv, pub
