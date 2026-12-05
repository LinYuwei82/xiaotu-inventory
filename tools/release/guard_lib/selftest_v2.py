"""guard selftest 的 Schema v2 命名、签名、清单与跨平台构建号用例。"""

from __future__ import annotations

import json
from pathlib import Path

from .artifacts import Artifact
from .config import (
    DEFAULT_BASE,
    manifest_v2_key,
    parse_version_v2,
)
from .ed25519 import ed25519_verify
from .manifest_v2 import check_manifest_v2, v2_canonical_bytes
from .selftest_common import expect_error


def crypto_and_names() -> int:
    n = 0
    pub = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
    msg = b"manifest-v2-selftest"
    sig = bytes.fromhex(
        "e642309f0f791045d3d8e112e507c33f89b5d7b0cb79b4ca58412cc4f58f2c76"
        "2e2f1cabf5a2fac05e633b5203880ba8a9de7601474722d7e15f31463660860d")
    assert ed25519_verify(pub, msg, sig); n += 1
    assert not ed25519_verify(pub, msg + b"x", sig); n += 1
    bad = bytearray(sig); bad[10] ^= 1
    assert not ed25519_verify(pub, msg, bytes(bad)); n += 1
    assert v2_canonical_bytes({"b": 1, "a": "x", "signature": "sig"}) == b'{"a":"x","b":1}'; n += 1

    assert manifest_v2_key("devcard", "beta") == "devcard/updates/beta/manifest.json"; n += 1
    assert parse_version_v2("mote-1.0.3-macos-arm64.dmg", "dmg", "mote") == "1.0.3"; n += 1
    assert parse_version_v2("xiaotu-1.0.1-win64-setup.exe", "setup", "xiaotu") == "1.0.1"; n += 1
    assert parse_version_v2("mote-1.0.3-win64-portable.zip", "zip", "mote") == "1.0.3"; n += 1
    expect_error(lambda: parse_version_v2(
        "Mote-Setup-1.0.3.exe", "setup", "mote"), "v2 命名规则"); n += 1
    expect_error(lambda: parse_version_v2(
        "devcard-1.2.5-macos-arm64.dmg", "dmg", "xiaotu"), "v2 命名规则"); n += 1
    return n


def _good_manifest() -> tuple[dict, list[Artifact]]:
    arts = [Artifact("zip", Path("x"), "mote-1.0.3-win64-portable.zip", 7, "d" * 64)]
    data = {
        "manifest_version": 2, "product": "mote", "channel": "stable",
        "key_id": "2026-11", "updated_at": "2026-11-18T04:48:54Z",
        "platforms": {"windows": {
            "version": "1.0.3", "build": 202611180530, "min_os": "10.0",
            "artifacts": {"portable": {
                "url": "https://dl.xiaotu.online/mote/mote-1.0.3-win64-portable.zip",
                "size": 7, "sha256": "d" * 64}}}},
    }
    return data, arts


def _check(data: dict, arts: list[Artifact], **kwargs) -> None:
    options = {"build": 202611180530}
    options.update(kwargs)
    check_manifest_v2(data, "mote", "win", arts, "1.0.3", DEFAULT_BASE,
                      "stable", **options)


def artifact_validation() -> int:
    n = 0
    good, arts = _good_manifest()
    _check(good, arts); n += 1

    bad = json.loads(json.dumps(good))
    bad["platforms"]["windows"]["build"] = 1
    expect_error(lambda: _check(bad, arts), "构建号"); n += 1

    bad = json.loads(json.dumps(good))
    bad["platforms"]["windows"]["artifacts"]["portable"]["sha256"] = "e" * 64
    expect_error(lambda: _check(bad, arts), "SHA256"); n += 1

    bad = json.loads(json.dumps(good))
    bad["platforms"] = {"macos": bad["platforms"]["windows"]}
    expect_error(lambda: _check(bad, arts), "缺少 windows"); n += 1

    bad = json.loads(json.dumps(good))
    bad["updated_at"] = "2026-11-18 04:48:54"
    expect_error(lambda: _check(bad, arts), "updated_at"); n += 1

    bad = json.loads(json.dumps(good))
    bad["platforms"]["windows"]["artifacts"]["portable"]["url"] = \
        "https://dl.xiaotu.online/mote/Mote-1.0.3.zip"
    expect_error(lambda: _check(bad, arts), "与 v2 命名不一致"); n += 1
    return n


def build_alignment() -> int:
    n = 0
    dual, arts = _good_manifest()
    dual["platforms"]["macos"] = {
        "version": "1.0.3", "build": 202611180530, "min_os": "13.0",
        "artifacts": {"dmg": {
            "url": "https://dl.xiaotu.online/mote/mote-1.0.3-macos-arm64.dmg",
            "size": 7, "sha256": "d" * 64}}}
    _check(dual, arts); n += 1

    drift = json.loads(json.dumps(dual))
    drift["platforms"]["macos"]["build"] = 202611180531
    expect_error(lambda: _check(drift, arts), "不同源"); n += 1
    _check(drift, arts, allow_build_drift=True); n += 1

    zero = json.loads(json.dumps(dual))
    zero["platforms"]["macos"]["build"] = 0
    _check(zero, arts); n += 1
    return n


def run_v2_selftests() -> int:
    return crypto_and_names() + artifact_validation() + build_alignment()
