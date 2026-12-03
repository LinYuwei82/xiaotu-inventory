#!/usr/bin/env python3
"""relayup_manifest.py v3 统一信封的生成/验签自检（纯标准库）。"""

import base64
import json
import tempfile
import unittest
from argparse import Namespace
from pathlib import Path

import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import manifest_v2  # noqa: E402
import relayup_manifest as rm  # noqa: E402

SEED = bytes(range(32))


class RelayupEnvelopeTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        key_dir = self.root / "keys"
        key_dir.mkdir()
        priv, pub = manifest_v2.write_pem_pair(SEED, key_dir, "test")
        self.priv, self.pub = str(priv), str(pub)
        self.artifact = self.root / "app.exe"
        self.artifact.write_bytes(b"MZ fake payload")
        self.out = self.root / "feed"

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def gen(self, key_id: str = "") -> dict:
        rc = rm.cmd_generate(Namespace(
            version="1.0.42", build=42, channel="stable",
            artifact=str(self.artifact),
            artifact_url="https://dl.xiaotu.online/xiaotu/app.exe",
            archive=False, key_id=key_id,
            key=self.priv, pub=self.pub, out_dir=str(self.out)))
        self.assertEqual(rc, 0)
        return json.loads((self.out / "manifest.json").read_bytes())

    def ver(self, manifest: Path) -> int:
        return rm.cmd_verify(Namespace(
            manifest=str(manifest), pub=self.pub,
            artifact=str(self.artifact), archive=False))

    def test_generate_produces_envelope_without_detached_sig(self) -> None:
        envelope = self.gen()
        self.assertEqual(envelope["relayup"], 1)
        self.assertNotIn("key_id", envelope)
        self.assertFalse((self.out / "manifest.json.sig").exists())
        payload = base64.b64decode(envelope["payload_b64"])
        self.assertEqual(payload, (self.out / "manifest.payload.json").read_bytes())
        body = json.loads(payload)
        self.assertEqual(body["version"], "1.0.42")
        for legacy in ("signature", "signature_url", "key_id"):
            self.assertNotIn(legacy, body)

    def test_key_id_only_when_declared(self) -> None:
        envelope = self.gen(key_id="2026-11")
        self.assertEqual(envelope["key_id"], "2026-11")

    def test_verify_roundtrip(self) -> None:
        self.gen()
        self.assertEqual(self.ver(self.out / "manifest.json"), 0)

    def _expect_die(self, manifest: Path) -> None:
        with self.assertRaises(SystemExit):
            self.ver(manifest)

    def test_verify_rejects_bare_manifest(self) -> None:
        self.gen()
        bare = self.root / "bare.json"
        bare.write_bytes((self.out / "manifest.payload.json").read_bytes())
        self._expect_die(bare)

    def test_verify_rejects_tampered_signature(self) -> None:
        envelope = self.gen()
        sig = envelope["signature_b64"]
        flipped = ("A" if sig[0] != "A" else "B") + sig[1:]
        envelope["signature_b64"] = flipped
        path = self.root / "tampered.json"
        path.write_text(json.dumps(envelope))
        self._expect_die(path)

    def test_verify_rejects_noncanonical_base64(self) -> None:
        envelope = self.gen()
        raw = base64.b64decode(envelope["payload_b64"])
        urlsafe = base64.urlsafe_b64encode(raw).decode("ascii")
        if urlsafe == envelope["payload_b64"]:  # 构造出确实不规范的拼写
            urlsafe = urlsafe[:-2] + "AA"
        envelope["payload_b64"] = urlsafe
        path = self.root / "urlsafe.json"
        path.write_text(json.dumps(envelope))
        self._expect_die(path)

    def test_verify_rejects_short_signature(self) -> None:
        envelope = self.gen()
        envelope["signature_b64"] = base64.b64encode(b"\x00" * 32).decode("ascii")
        path = self.root / "short.json"
        path.write_text(json.dumps(envelope))
        self._expect_die(path)

    def test_verify_rejects_envelope_version_bump(self) -> None:
        envelope = self.gen()
        envelope["relayup"] = 2
        path = self.root / "v2.json"
        path.write_text(json.dumps(envelope))
        self._expect_die(path)


if __name__ == "__main__":
    unittest.main()
