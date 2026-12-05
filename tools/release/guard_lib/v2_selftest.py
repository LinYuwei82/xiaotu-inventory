"""manifest_v2 离线自检；各阶段小函数累计原有 31 项断言。"""

from __future__ import annotations

import base64
import hashlib
import json
import tempfile
from pathlib import Path
from typing import Any, Dict

from .ed25519 import ed25519_pubkey, ed25519_sign, ed25519_verify
from .errors import ManifestError
from .keys import load_private_seed, load_public_bytes, write_pem_pair
from .v2_commands import command_generate  # noqa: F401  # 保持命令模块加载关系
from .v2_schema import (
    canonical_bytes,
    check_artifact_name,
    sign_manifest,
    v2_artifact_name,
    verify_manifest,
)

_SEED = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
_PUB = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
_MSG = b"manifest-v2-selftest"
_SIG = bytes.fromhex(
    "e642309f0f791045d3d8e112e507c33f89b5d7b0cb79b4ca58412cc4f58f2c76"
    "2e2f1cabf5a2fac05e633b5203880ba8a9de7601474722d7e15f31463660860d")


def _crypto_and_canonical() -> int:
    n = 0
    assert ed25519_pubkey(_SEED) == _PUB; n += 1
    assert ed25519_sign(_SEED, _MSG) == _SIG; n += 1
    assert ed25519_verify(_PUB, _MSG, _SIG); n += 1
    assert not ed25519_verify(_PUB, _MSG + b"x", _SIG); n += 1
    bad_sig = bytearray(_SIG); bad_sig[0] ^= 1
    assert not ed25519_verify(_PUB, _MSG, bytes(bad_sig)); n += 1
    bad_pub = bytearray(_PUB); bad_pub[0] ^= 1
    assert not ed25519_verify(bytes(bad_pub), _MSG, _SIG); n += 1
    body = {"b": 1, "a": "x", "signature": "sig"}
    assert canonical_bytes(body) == b'{"a":"x","b":1}'; n += 1
    return n


def _context(root: Path) -> Dict[str, Any]:
    priv, pub = write_pem_pair(_SEED, root, "testkey")
    dmg = root / "mote-1.0.3-macos-arm64.dmg"
    portable = root / "mote-1.0.3-win64-portable.zip"
    dmg.write_bytes(b"fake-dmg")
    portable.write_bytes(b"fake-zip")
    key = root / "k.pem"
    key.write_text(priv.read_text(encoding="ascii"), encoding="ascii")
    raw = root / "seed.b64"
    raw.write_text(base64.b64encode(_SEED).decode(), encoding="ascii")
    return {"root": root, "priv": priv, "pub": pub, "dmg": dmg,
            "portable": portable, "key": key, "raw": raw}


def _key_files(ctx: Dict[str, Any]) -> int:
    n = 0
    assert load_private_seed(ctx["priv"]) == _SEED; n += 1
    assert load_public_bytes(ctx["pub"]) == _PUB; n += 1
    assert load_private_seed(ctx["raw"]) == _SEED; n += 1
    return n


def _generate_flow(ctx: Dict[str, Any], main) -> int:
    root = ctx["root"]
    out1 = root / "m1.json"
    main(["generate", "--product", "mote", "--channel", "stable",
          "--platform", "macos", "--version", "1.0.3", "--build", "202611180001",
          "--min-os", "14.0", "--artifact", f"dmg={ctx['dmg']}",
          "--key", str(ctx["key"]), "--out", str(out1)])
    m1 = json.loads(out1.read_text(encoding="utf-8"))
    got_sha = m1["platforms"]["macos"]["artifacts"]["dmg"]["sha256"]
    n = 0
    assert got_sha == hashlib.sha256(b"fake-dmg").hexdigest(); n += 1
    main(["verify", "--manifest", str(out1), "--pub", str(ctx["pub"])]); n += 1
    # 兼容服务端 legacy 更新器的 --file 调用。
    main(["verify", "--manifest", str(out1), "--pub", str(ctx["pub"]),
          "--file", str(ctx["dmg"])]); n += 1

    out2 = root / "m2.json"
    main(["generate", "--product", "mote", "--channel", "stable",
          "--platform", "windows", "--version", "1.0.3", "--build", "202611180001",
          "--artifact", f"portable={ctx['portable']}", "--key", str(ctx["key"]),
          "--prev", str(out1), "--out", str(out2)])
    m2 = json.loads(out2.read_text(encoding="utf-8"))
    assert set(m2["platforms"]) == {"macos", "windows"}; n += 1
    assert m2["platforms"]["macos"]["version"] == "1.0.3"; n += 1
    main(["verify", "--manifest", str(out2), "--pub", str(ctx["pub"])]); n += 1
    ctx.update(out1=out1, m1=m1, m2=m2)
    return n


def _resign_rollout_and_notes(ctx: Dict[str, Any]) -> int:
    from .v2_commands import resign_manifest

    m2 = ctx["m2"]
    n = 0
    resigned = resign_manifest(m2, _SEED, 5, "windows")
    assert resigned["platforms"]["windows"]["rollout_percent"] == 5; n += 1
    assert resigned["platforms"]["macos"]["rollout_percent"] == 100; n += 1
    assert (resigned["platforms"]["macos"]["artifacts"]
            == m2["platforms"]["macos"]["artifacts"]); n += 1
    all5 = resign_manifest(m2, _SEED, 7, "all")
    assert (all5["platforms"]["macos"]["rollout_percent"] == 7
            and all5["platforms"]["windows"]["rollout_percent"] == 7); n += 1

    noted = resign_manifest(m2, _SEED, None, "all", "https://example.com/n.html")
    assert noted["platforms"]["macos"]["notes_url"] == "https://example.com/n.html"; n += 1
    assert noted["platforms"]["windows"]["notes_url"] == "https://example.com/n.html"; n += 1
    assert (noted["platforms"]["windows"]["artifacts"]
            == m2["platforms"]["windows"]["artifacts"]); n += 1
    verify_manifest(noted, ed25519_pubkey(_SEED)); n += 1
    return n


def _clear_mandatory(ctx: Dict[str, Any], main) -> int:
    from .v2_commands import resign_manifest

    root = ctx["root"]
    out3 = root / "m3.json"
    main(["generate", "--product", "mote", "--channel", "stable",
          "--platform", "windows", "--version", "1.0.4", "--build", "202611180002",
          "--artifact", f"portable={ctx['portable']}", "--key", str(ctx["key"]),
          "--mandatory", "--mandatory-reason", "SECURITY",
          "--mandatory-deadline", "2026-12-01T00:00:00Z", "--out", str(out3)])
    m3 = json.loads(out3.read_text(encoding="utf-8"))
    win3 = m3["platforms"]["windows"]
    n = 0
    assert win3.get("mandatory") is True and win3["mandatory_reason"] == "SECURITY"; n += 1
    cleared = resign_manifest(m3, _SEED, None, "all", None, True)
    win3c = cleared["platforms"]["windows"]
    assert not any(k in win3c for k in
                   ("mandatory", "mandatory_reason", "mandatory_deadline")); n += 1
    assert win3c["artifacts"] == win3["artifacts"]; n += 1
    verify_manifest(cleared, ed25519_pubkey(_SEED)); n += 1
    return n


def _names_and_tamper(ctx: Dict[str, Any]) -> int:
    n = 0
    check_artifact_name(v2_artifact_name("mote", "1.0.3", "setup"),
                        "mote", "1.0.3", "setup"); n += 1
    try:
        check_artifact_name("Mote-Setup-1.0.3.exe", "mote", "1.0.3", "setup")
        raise AssertionError("旧命名应被拒绝")
    except ManifestError as exc:
        assert "v2 命名规则" in str(exc); n += 1

    tampered = json.loads(ctx["out1"].read_text(encoding="utf-8"))
    tampered["platforms"]["macos"]["version"] = "9.9.9"
    try:
        verify_manifest(tampered, load_public_bytes(ctx["pub"]))
        raise AssertionError("篡改清单应验签失败")
    except ManifestError as exc:
        assert "签名验证失败" in str(exc); n += 1
    return n


def run_selftest(main) -> int:
    n = _crypto_and_canonical()
    with tempfile.TemporaryDirectory() as td:
        ctx = _context(Path(td))
        n += _key_files(ctx)
        n += _generate_flow(ctx, main)
        n += _resign_rollout_and_notes(ctx)
        n += _clear_mandatory(ctx, main)
        n += _names_and_tamper(ctx)
    print(f"manifest_v2 selftest 通过（{n} 项）")
    assert n == 31, n
    return 0
