"""已下线 v1 清单的兼容校验函数（公开 API 仍保留）。"""

from __future__ import annotations

from typing import List

from .artifacts import Artifact
from .config import check_url
from .errors import die, ok


def check_devcard_manifest(data: dict, artifacts: List[Artifact], version: str,
                           base: str, channel: str) -> None:
    if data.get("latest") != version:
        die(f"清单 latest={data.get('latest')} 与产物版本 {version} 不一致")
    assets = {a.get("name"): a for a in (data.get("assets") or [])}
    for art in artifacts:
        asset = assets.get(art.name)
        if not asset:
            die(f"清单 assets 缺少 {art.name}")
        if asset.get("size") != art.size:
            die(f"清单 {art.name} size={asset.get('size')}，实际 {art.size}")
        digest = str(asset.get("digest", ""))
        if digest != f"sha256:{art.sha256}":
            die(f"清单 {art.name} digest 与本地 SHA256 不一致")
        check_url(str(asset.get("download_url", "")), "devcard", base)
        if art.role == "dmg" and not asset.get("signature"):
            die(f"清单 {art.name} 缺少 signature")
    endpoint = str(data.get("check_endpoint", ""))
    if endpoint:
        check_url(endpoint, "devcard", base)
    ok("devcard 清单字段与产物一致")


def check_xiaotu_manifest(data: dict, artifacts: List[Artifact], version: str,
                          base: str, channel: str, kind: str) -> None:
    expect_platform = "macos" if kind == "mac" else "windows"
    if data.get("platform") != expect_platform:
        die(f"清单 platform={data.get('platform')}，应为 {expect_platform}")
    if data.get("channel") != channel:
        die(f"清单 channel={data.get('channel')}，应为 {channel}")
    if data.get("version") != version:
        die(f"清单 version={data.get('version')} 与产物 {version} 不一致")
    if not data.get("signature"):
        die("清单缺少 signature")
    main = next((a for a in artifacts if a.role != "zip"), None)
    portable = next((a for a in artifacts if a.role == "zip"), None)
    if main:
        if data.get("sha256") != main.sha256:
            die("清单 sha256 与本地安装包不一致")
        if data.get("size") != main.size:
            die(f"清单 size={data.get('size')}，实际 {main.size}")
        check_url(str(data.get("url", "")), "xiaotu", base)
    if portable:
        if data.get("portable_sha256") != portable.sha256:
            die("清单 portable_sha256 与本地绿色包不一致")
        if data.get("portable_size") != portable.size:
            die("清单 portable_size 与本地绿色包不一致")
        check_url(str(data.get("portable_url", "")), "xiaotu", base)
    ok("xiaotu 清单字段与产物一致")


def check_mote_manifest(data: dict, artifacts: List[Artifact], version: str,
                        base: str, channel: str, kind: str) -> None:
    if data.get("version") != version:
        die(f"清单 version={data.get('version')} 与产物 {version} 不一致")
    if kind == "mac":
        art = next((a for a in artifacts if a.role == "dmg"), None)
        if art:
            if data.get("sha256") != art.sha256 or data.get("size") != art.size:
                die("清单 sha256/size 与 dmg 不一致")
            check_url(str(data.get("url", "")), "mote", base)
    else:
        portable = next((a for a in artifacts if a.role == "zip"), None)
        setup = next((a for a in artifacts if a.role == "setup"), None)
        if portable:
            if data.get("sha256") != portable.sha256 or data.get("size") != portable.size:
                die("清单 sha256/size 与绿色包不一致")
            check_url(str(data.get("url", "")), "mote", base)
        if setup and data.get("setup_url"):
            if data.get("setup_sha256") != setup.sha256 or data.get("setup_size") != setup.size:
                die("清单 setup_sha256/setup_size 与安装包不一致")
            check_url(str(data.get("setup_url", "")), "mote", base)
    ok("mote 清单字段与产物一致")


def check_manifest(data: dict, product: str, kind: str,
                   artifacts: List[Artifact], version: str, base: str,
                   channel: str) -> None:
    if product == "devcard":
        check_devcard_manifest(data, artifacts, version, base, channel)
    elif product == "xiaotu":
        check_xiaotu_manifest(data, artifacts, version, base, channel, kind)
    else:
        check_mote_manifest(data, artifacts, version, base, channel, kind)


def live_version(product: str, channel: str, kind: str, base: str):
    from .config import manifest_key
    from .http import get_json

    data = get_json(f"{base}/{manifest_key(product, channel, kind)}", bust=True)
    if not data:
        return None
    return data.get("version") or data.get("latest")
