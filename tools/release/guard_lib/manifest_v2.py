"""Schema v2 清单的签名、版本、构建号与产物一致性规则。"""

from __future__ import annotations

import base64
import json
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from .artifacts import Artifact
from .config import (
    V2_ISO_RE,
    V2_PLATFORM,
    V2_ROLE_EXT,
    V2_ROLE_MAP,
    check_url,
    manifest_v2_key,
)
from .ed25519 import ed25519_verify
from .errors import die, ok, warn
from .http import get_json


def v2_canonical_bytes(body: Dict[str, Any]) -> bytes:
    payload = {k: v for k, v in body.items() if k != "signature"}
    return json.dumps(payload, ensure_ascii=False, sort_keys=True,
                      separators=(",", ":")).encode("utf-8")


def live_version_v2(product: str, channel: str, base: str,
                    kind: str) -> Optional[Tuple[str, int]]:
    """线上 manifest.json 中本平台当前的 (version, build)；不存在返回 None。"""
    data = get_json(f"{base}/{manifest_v2_key(product, channel)}", bust=True)
    if not data:
        return None
    section = (data.get("platforms") or {}).get(V2_PLATFORM[kind])
    if not section:
        return None
    return str(section.get("version", "")), int(section.get("build", 0))


def _verify_signature(data: Dict[str, Any], pub: Optional[bytes]) -> None:
    if pub is None:
        return
    signature = str(data.get("signature", ""))
    if not signature:
        die("清单缺少 signature")
    try:
        raw_signature = base64.b64decode(signature)
    except Exception as exc:
        die(f"signature 不是合法 base64：{exc}")
    if not ed25519_verify(pub, v2_canonical_bytes(data), raw_signature):
        die("清单签名验证失败（公钥不匹配或清单被改动）")
    ok("清单签名验证通过")


def _validate_header(data: Dict[str, Any], product: str,
                     channel: str, pub: Optional[bytes]) -> None:
    if data.get("manifest_version") != 2:
        die(f"manifest_version={data.get('manifest_version')}，应为 2")
    if data.get("product") != product:
        die(f"清单 product={data.get('product')}，应为 {product}")
    if data.get("channel") != channel:
        die(f"清单 channel={data.get('channel')}，应为 {channel}")
    if not data.get("key_id"):
        die("清单缺少 key_id")
    if not V2_ISO_RE.fullmatch(str(data.get("updated_at", ""))):
        die(f"updated_at 不是 ISO 8601 UTC 格式：{data.get('updated_at')!r}")
    _verify_signature(data, pub)


def _validate_devcard_platforms(platforms: Any) -> None:
    # DevCard 当前阶段 macOS + Windows 同步发布，v2 manifest.json 必须同时含
    # platforms.macos + platforms.windows；发布脚本应从线上 --prev 合并后整体重签。
    missing = [name for name in ("macos", "windows")
               if not (isinstance(platforms, dict) and name in platforms)]
    if missing:
        die(f"DevCard v2 清单 platforms 缺少：{missing}（两平台必须同时存在）")
    ok("manifest.json 同时含 macos + windows 平台段（DevCard 要求）")


def _validate_build_alignment(platform: str, platforms: Dict[str, Any],
                              version: str, build: Optional[int],
                              allow_build_drift: bool) -> None:
    other_key = "windows" if platform == "macos" else "macos"
    other = platforms.get(other_key)
    if not isinstance(other, dict):
        return
    other_version = str(other.get("version", ""))
    other_build = int(other.get("build", 0) or 0)
    if other_version != version:
        return
    if other_build == 0:
        warn(f"{other_key}.build=0（历史清单未写构建号），该平台下次发布后自动纠正")
        return
    if build is None or other_build <= 0 or other_build == build:
        return
    message = (f"同版本 {version} 两平台 build 不同源："
               f"{platform}={build}，{other_key}={other_build}"
               "（build 取发布 tag 序号，应一致）")
    if allow_build_drift:
        warn(message + "；已用 --allow-build-drift 放行")
    else:
        die(message + "\n    单平台热修请显式加 --allow-build-drift，"
            "并在发布记录写明原因。")


def _validate_artifact_entry(entry: Any, role: str, art: Artifact,
                             product: str, version: str, base: str,
                             platform: str) -> None:
    if not isinstance(entry, dict):
        die(f"清单 {platform}.artifacts 缺少 {role}")
    if entry.get("size") != art.size:
        die(f"清单 {role}.size={entry.get('size')}，实际 {art.size}")
    if entry.get("sha256") != art.sha256:
        die(f"清单 {role}.sha256 与本地 SHA256 不一致")
    url = str(entry.get("url", ""))
    check_url(url, product, base)
    remote = f"{product}-{version}-{V2_ROLE_EXT[role]}"
    if not url.endswith(f"/{product}/{remote}"):
        die(f"清单 {role}.url 与 v2 命名不一致：{url}\n    应为 …/{product}/{remote}")


def _validate_artifacts(section: Dict[str, Any], platform: str,
                        artifacts: List[Artifact], product: str,
                        version: str, base: str) -> None:
    entries = section.get("artifacts")
    if not isinstance(entries, dict) or not entries:
        die(f"清单 {platform}.artifacts 为空")
    for art in artifacts:
        role = V2_ROLE_MAP[art.role]
        _validate_artifact_entry(entries.get(role), role, art,
                                  product, version, base, platform)
    notes = section.get("notes_url")
    if notes and not str(notes).startswith("https://"):
        die(f"notes_url 必须是 https：{notes}")


def check_manifest_v2(data: Dict[str, Any], product: str, kind: str,
                      artifacts: List[Artifact], version: str, base: str,
                      channel: str, build: Optional[int] = None,
                      pub: Optional[bytes] = None,
                      allow_build_drift: bool = False) -> None:
    _validate_header(data, product, channel, pub)
    platforms = data.get("platforms")
    if product == "devcard":
        _validate_devcard_platforms(platforms)
    platform = V2_PLATFORM[kind]
    if not isinstance(platforms, dict) or platform not in platforms:
        die(f"清单 platforms 缺少 {platform}")
    section = platforms[platform]
    if section.get("version") != version:
        die(f"清单 {platform}.version={section.get('version')} 与产物 {version} 不一致")
    if build is not None and int(section.get("build", 0)) != build:
        die(f"清单 {platform}.build={section.get('build')} 与产物构建号 {build} 不一致")
    _validate_build_alignment(platform, platforms, version, build, allow_build_drift)
    _validate_artifacts(section, platform, artifacts, product, version, base)
    ok(f"manifest.json（{platform}）字段与产物一致")


def load_pub_bytes_arg(pub_hex: str, pub_path: Optional[str]) -> Optional[bytes]:
    if pub_hex:
        try:
            data = bytes.fromhex(pub_hex)
        except Exception as exc:
            die(f"--pub-hex 不是合法十六进制：{exc}")
        if len(data) != 32:
            die(f"--pub-hex 必须是 32 字节公钥，收到 {len(data)} 字节")
        return data
    if pub_path:
        return _load_public_file(Path(pub_path))
    return None


def _load_public_file(path: Path) -> bytes:
    if not path.is_file():
        die(f"公钥文件不存在：{path}")
    raw = path.read_bytes()
    text = raw.decode("ascii", "ignore").strip()
    if "-----BEGIN" in text:
        b64 = "".join(line for line in text.splitlines() if not line.startswith("-----"))
        try:
            der = base64.b64decode("".join(b64.split()))
        except Exception as exc:
            die(f"公钥 PEM 解码失败：{exc}")
        spki = bytes.fromhex("302a300506032b6570032100")
        if der.startswith(spki) and len(der) == len(spki) + 32:
            return der[-32:]
        die("公钥不是 Ed25519 SPKI PEM")
    if len(raw) == 32:
        return raw
    for decoder in (bytes.fromhex, lambda value: base64.b64decode(value, validate=True)):
        try:
            data = decoder(text)
            if len(data) == 32:
                return data
        except Exception:
            pass
    die(f"公钥格式无法识别（PEM / hex / base64 / 32 字节二进制）：{path}")
