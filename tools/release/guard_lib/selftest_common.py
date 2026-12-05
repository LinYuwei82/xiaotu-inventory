"""guard selftest 的断言辅助与基础/旧清单用例（前 20 项）。"""

from __future__ import annotations

import json
from pathlib import Path

from .artifacts import Artifact
from .config import (
    DEFAULT_BASE,
    appcast_key,
    check_url,
    manifest_key,
    parse_version,
    version_cmp,
)
from .errors import GuardError
from .legacy_manifest import check_manifest


def expect_error(fn, needle: str) -> None:
    try:
        fn()
    except GuardError as exc:
        if needle not in str(exc):
            raise AssertionError(f"错误信息不含 {needle!r}：{exc}") from exc
        return
    raise AssertionError(f"应当失败但通过了：{needle}")


def basic_rules() -> int:
    n = 0
    assert parse_version("xiaotu-inventory-1.0.0.dmg", "dmg", "xiaotu") == "1.0.0"; n += 1
    assert parse_version("DevCard-1.2.4-macos-arm64.dmg", "dmg", "devcard") == "1.2.4"; n += 1
    assert parse_version("Mote-Setup-1.0.1.exe", "setup", "mote") == "1.0.1"; n += 1
    assert parse_version("Mote-1.0.1-win64-portable.zip", "zip", "mote") == "1.0.1"; n += 1
    expect_error(lambda: parse_version("Mote-Windows.zip", "zip", "mote"), "命名规则"); n += 1
    expect_error(lambda: parse_version("xiaotu-inventory-1.0.0-win64.zip", "zip", "devcard"), "命名规则"); n += 1

    assert version_cmp("1.2.10", "1.2.9") > 0; n += 1
    assert version_cmp("1.0", "1.0.0") == 0; n += 1
    assert version_cmp("0.9.9", "1.0.0") < 0; n += 1
    assert manifest_key("xiaotu", "stable", "win") == "xiaotu/updates/stable/windows.json"; n += 1
    assert appcast_key("mote", "beta") == "mote/updates/beta/appcast.xml"; n += 1
    check_url("https://dl.xiaotu.online/mote/updates/stable/latest.json", "mote", DEFAULT_BASE); n += 1
    expect_error(lambda: check_url("https://dl.xiaotu.online/xiaotu/x.dmg", "mote", DEFAULT_BASE), "不在"); n += 1
    expect_error(lambda: check_url("http://dl.xiaotu.online/mote/x.dmg", "mote", DEFAULT_BASE), "https"); n += 1
    return n


def legacy_manifests() -> int:
    n = 0
    arts = [Artifact("dmg", Path("x"), "DevCard-1.2.4-macos-arm64.dmg", 10, "a" * 64)]
    good = {
        "latest": "1.2.4",
        "check_endpoint": "https://dl.xiaotu.online/devcard/updates/stable/latest.json",
        "assets": [{"name": arts[0].name, "platform": "macos", "size": 10,
                    "digest": "sha256:" + "a" * 64, "signature": "s",
                    "download_url": "https://dl.xiaotu.online/devcard/" + arts[0].name}]}
    check_manifest(good, "devcard", "mac", arts, "1.2.4", DEFAULT_BASE, "stable"); n += 1
    bad = json.loads(json.dumps(good))
    bad["assets"][0]["digest"] = "sha256:" + "b" * 64
    expect_error(lambda: check_manifest(
        bad, "devcard", "mac", arts, "1.2.4", DEFAULT_BASE, "stable"), "digest"); n += 1

    xarts = [Artifact("dmg", Path("x"), "xiaotu-inventory-1.0.0.dmg", 5, "c" * 64)]
    xm = {"version": "1.0.0", "platform": "macos", "channel": "stable",
          "size": 5, "sha256": "c" * 64, "signature": "s",
          "url": "https://dl.xiaotu.online/xiaotu/xiaotu-inventory-1.0.0.dmg"}
    check_manifest(xm, "xiaotu", "mac", xarts, "1.0.0", DEFAULT_BASE, "stable"); n += 1
    expect_error(lambda: check_manifest(
        {**xm, "platform": "windows"}, "xiaotu", "mac", xarts,
        "1.0.0", DEFAULT_BASE, "stable"), "platform"); n += 1

    marts = [Artifact("zip", Path("x"), "Mote-1.0.1-win64-portable.zip", 7, "d" * 64)]
    mm = {"version": "1.0.1", "size": 7, "sha256": "d" * 64,
          "url": "https://dl.xiaotu.online/mote/Mote-1.0.1-win64-portable.zip"}
    check_manifest(mm, "mote", "win", marts, "1.0.1", DEFAULT_BASE, "stable"); n += 1
    expect_error(lambda: check_manifest(
        {**mm, "sha256": "e" * 64}, "mote", "win", marts,
        "1.0.1", DEFAULT_BASE, "stable"), "不一致"); n += 1
    return n
