"""manifest_v2 的 schema 常量、签名序列化与本地产物规则。"""

from __future__ import annotations

import argparse
import base64
import datetime as dt
import hashlib
import json
import re
from pathlib import Path
from typing import Any, Dict, Optional, Tuple

from .ed25519 import ed25519_sign, ed25519_verify
from .errors import manifest_die as die

SCHEMA_VERSION = 2
DEFAULT_BASE = "https://dl.xiaotu.online"
PRODUCTS = ("devcard", "xiaotu", "mote")
KEY_ID_DEFAULT = "2026-11"
MANDATORY_REASONS = ("SECURITY", "PROTOCOL", "REGULATORY", "MIN_SUPPORTED")

ROLE_EXT = {
    "dmg": "macos-arm64.dmg",
    # macOS 自动更新包：与 DMG 同源的 .app，顶层仅一个 .app，供 Fenestra 解包交换。
    "zip": "macos-arm64.zip",
    "setup": "win64-setup.exe",
    "portable": "win64-portable.zip",
    # 桌面壳单文件（relayup file 模式），远端命名为 <product>-shell-<ver>-win64.exe。
    "shell": "win64.exe",
    # 绿色版整树归档（relayup archive 模式），根目录即安装根内容。
    "shell-tree": "win64-tree.zip",
}
PLATFORM_ROLES = {
    "macos": ("dmg", "zip"),
    "windows": ("setup", "portable", "shell", "shell-tree"),
}
VERSION_RE = re.compile(r"^\d+\.\d+\.\d+$")
TOP_FIELDS = {"manifest_version", "product", "channel", "key_id", "updated_at",
              "platforms", "signature"}


def canonical_bytes(body: Dict[str, Any]) -> bytes:
    """去掉 signature 后按键排序、无空白、UTF-8（与 v1 小兔工具同一算法）。"""
    payload = {k: v for k, v in body.items() if k != "signature"}
    return json.dumps(payload, ensure_ascii=False, sort_keys=True,
                      separators=(",", ":")).encode("utf-8")


def sign_manifest(body: Dict[str, Any], seed: bytes) -> Dict[str, Any]:
    signed = dict(body)
    signed["signature"] = base64.b64encode(
        ed25519_sign(seed, canonical_bytes(body))).decode("ascii")
    return signed


def verify_manifest(body: Dict[str, Any], pub: bytes) -> None:
    signature = body.get("signature")
    if not isinstance(signature, str) or not signature:
        die("清单缺少 signature")
    missing = TOP_FIELDS - set(body)
    if missing:
        die(f"清单缺少字段：{', '.join(sorted(missing))}")
    if not ed25519_verify(pub, canonical_bytes(body), base64.b64decode(signature)):
        die("清单签名验证失败（公钥不匹配或清单被改动）")


def now_iso() -> str:
    return dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def v2_artifact_name(product: str, version: str, role: str) -> str:
    if role == "shell":
        return f"{product}-shell-{version}-win64.exe"
    if role == "shell-tree":
        return f"{product}-shell-{version}-win64-tree.zip"
    return f"{product}-{version}-{ROLE_EXT[role]}"


def check_artifact_name(name: str, product: str, version: str, role: str) -> None:
    want = v2_artifact_name(product, version, role)
    if name != want:
        die(f"{role} 远端文件名不符合 v2 命名规则：{name}\n    应为 {want}")


def check_artifact_entry(entry: Any, label: str) -> Tuple[str, int, str]:
    if not isinstance(entry, dict):
        die(f"artifacts.{label} 不是对象")
    url = str(entry.get("url", ""))
    size = entry.get("size")
    sha = str(entry.get("sha256", ""))
    if not url.startswith("https://"):
        die(f"artifacts.{label}.url 必须是 https：{url}")
    if not isinstance(size, int) or size <= 0:
        die(f"artifacts.{label}.size 非法：{size!r}")
    if not re.fullmatch(r"[0-9a-f]{64}", sha):
        die(f"artifacts.{label}.sha256 不是 64 位小写十六进制")
    return url, size, sha


def validate_rollout_and_notes(rollout: Any, notes_url: Optional[str]) -> None:
    if rollout is not None and not 1 <= int(rollout) <= 100:
        die("rollout 必须在 1–100 之间")
    if notes_url is not None and not re.match(r"^https?://", str(notes_url)):
        die(f"notes_url 必须是绝对 http(s) 地址：{notes_url}")
