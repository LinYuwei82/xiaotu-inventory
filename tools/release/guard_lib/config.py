"""产品规则、远端 key 与基础版本比较。"""

from __future__ import annotations

import re
from typing import Any, Dict, Optional, Tuple

from .errors import die

GUARD_VERSION = "1.3.0"
DEFAULT_BASE = "https://dl.xiaotu.online"

PRODUCTS: Dict[str, Dict[str, Any]] = {
    "xiaotu": {
        "dmg": r"xiaotu-inventory-(?P<v>\d+\.\d+\.\d+)\.dmg",
        "setup": r"xiaotu-inventory-(?P<v>\d+\.\d+\.\d+)-win64-setup\.exe",
        "zip": r"xiaotu-inventory-(?P<v>\d+\.\d+\.\d+)-win64\.zip",
        "win_embed_exe": "xiaotu-shell.exe",
        "mac_extra": {"XiaotuUpdateManifestURL": "latest.json"},
    },
    "devcard": {
        "dmg": r"DevCard-(?P<v>\d+\.\d+\.\d+)-macos-(?:arm64|x64)\.dmg",
        "setup": r"DevCard-(?P<v>\d+\.\d+\.\d+)-setup\.exe",
        "zip": r"DevCard-(?P<v>\d+\.\d+\.\d+)-win64-portable\.zip",
        "win_embed_exe": "DevCard.exe",
        "mac_extra": {},
        "mac_sidecar": True,
    },
    "mote": {
        "dmg": r"Mote-macOS-native-(?P<v>\d+\.\d+\.\d+)\.dmg",
        "setup": r"Mote-Setup-(?P<v>\d+\.\d+\.\d+)\.exe",
        "zip": r"Mote-(?P<v>\d+\.\d+\.\d+)-win64-portable\.zip",
        "win_embed_exe": "Mote.exe",
        "mac_extra": {},
    },
}

HEADERS = {
    "dmg": ("application/octet-stream", "immutable"),
    "setup": ("application/octet-stream", "immutable"),
    "zip": ("application/zip", "immutable"),
    "app-zip": ("application/zip", "immutable"),
    "manifest.json": ("application/json", "max-age=60"),
    "appcast.xml": (("application/xml", "application/rss+xml"), "max-age=60"),
    "edSignature": ("text/plain", "max-age=300"),
}

V2_ROLE_EXT = {
    "dmg": "macos-arm64.dmg",
    "zip": "macos-arm64.zip",
    "app-zip": "macos-arm64.zip",
    "setup": "win64-setup.exe",
    "portable": "win64-portable.zip",
}
V2_ROLE_MAP = {"dmg": "dmg", "setup": "setup", "zip": "portable",
               "app-zip": "zip"}
V2_PLATFORM = {"mac": "macos", "win": "windows"}
V2_ISO_RE = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")


def product_spec(product: str) -> Dict[str, Any]:
    if product not in PRODUCTS:
        die(f"product 必须是 {sorted(PRODUCTS)}，收到 {product!r}")
    return PRODUCTS[product]


def check_channel(channel: str) -> str:
    if channel not in ("stable", "beta"):
        die(f"channel 必须是 stable/beta，收到 {channel!r}")
    return channel


def parse_version(filename: str, kind: str, product: str) -> str:
    spec = product_spec(product)
    pattern = spec.get(kind)
    if not pattern:
        die(f"{product} 不支持类型 {kind}")
    match = re.fullmatch(pattern, filename)
    if not match:
        die(f"{filename} 不符合 {product}/{kind} 命名规则：{pattern}")
    return match.group("v")


def vtuple(v: str) -> Tuple[int, ...]:
    parts = [int(x) for x in re.findall(r"\d+", v)]
    while len(parts) < 3:
        parts.append(0)
    return tuple(parts[:3])


def version_cmp(a: str, b: str) -> int:
    ta, tb = vtuple(a), vtuple(b)
    return (ta > tb) - (ta < tb)


def artifact_key(product: str, filename: str) -> str:
    return f"{product}/{filename}"


def manifest_key(product: str, channel: str, kind: str) -> str:
    name = "latest.json" if kind == "mac" else "windows.json"
    return f"{product}/updates/{channel}/{name}"


def appcast_key(product: str, channel: str) -> str:
    return f"{product}/updates/{channel}/appcast.xml"


def manifest_v2_key(product: str, channel: str) -> str:
    return f"{product}/updates/{channel}/manifest.json"


def parse_version_v2(filename: str, role: str, product: str) -> str:
    ext = V2_ROLE_EXT[V2_ROLE_MAP.get(role, role)]
    match = re.fullmatch(
        rf"{re.escape(product)}-(\d+\.\d+\.\d+)-{re.escape(ext)}", filename)
    if not match:
        die(f"{filename} 不符合 v2 命名规则：{product}-<版本>-{ext}")
    return match.group(1)


def check_url(url: str, product: str, base: str) -> None:
    prefix = f"{base.rstrip('/')}/{product}/"
    if not url.startswith(prefix):
        die(f"URL 不在 {prefix} 下：{url}")
    if ".." in url or not url.startswith("https://"):
        die(f"URL 必须是 https 且不含 ..：{url}")


def file_digests(path) -> Tuple[int, str, str]:
    import hashlib

    sha, md5 = hashlib.sha256(), hashlib.md5()
    size = 0
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            size += len(chunk)
            sha.update(chunk)
            md5.update(chunk)
    return size, sha.hexdigest(), md5.hexdigest()
