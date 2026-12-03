#!/usr/bin/env python3
"""manifest_whitelist.py 的白名单写入/清除/篡改检测测试（纯标准库）。"""

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))
import manifest_v2 as m  # noqa: E402
import manifest_whitelist as wl  # noqa: E402

SEED = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")


def sample_v2() -> dict:
    return {
        "manifest_version": 2,
        "product": "xiaotu",
        "channel": "stable",
        "key_id": "2026-11",
        "updated_at": "2026-12-03T00:00:00Z",
        "platforms": {
            "macos": {
                "version": "1.0.42",
                "build": 39,
                "min_os": "13.0",
                "rollout_percent": 10,
                "artifacts": {
                    "dmg": {
                        "url": "https://dl.xiaotu.online/xiaotu/xiaotu-1.0.42-macos-arm64.dmg",
                        "size": 100,
                        "sha256": "9" * 64,
                    }
                },
            },
            "windows": {
                "version": "1.0.42",
                "build": 39,
                "rollout_percent": 10,
                "artifacts": {
                    "setup": {
                        "url": "https://dl.xiaotu.online/xiaotu/xiaotu-1.0.42-win64-setup.exe",
                        "size": 100,
                        "sha256": "8" * 64,
                    }
                },
            },
        },
    }


class ManifestWhitelistTest(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.key = self.root / "seed.bin"
        self.key.write_bytes(SEED)
        self.manifest = self.root / "manifest.json"
        self.manifest.write_text(
            json.dumps(m.sign_manifest(sample_v2(), SEED)), encoding="utf-8"
        )

    def tearDown(self) -> None:
        self.temp.cleanup()

    def read(self, path: Path) -> dict:
        return json.loads(path.read_text(encoding="utf-8"))

    def test_normalize_and_file(self) -> None:
        self.assertEqual(wl.normalize_whitelist(["a,b", " b ,c", "", "a"]), ["a", "b", "c"])
        path = self.root / "wl.txt"
        path.write_text(
            "\ufeff# 注释\nID-1\n\n ID-2  # 12600K\nID-1\n", encoding="utf-8"
        )
        self.assertEqual(wl.read_whitelist_file(path), ["ID-1", "ID-2"])

    def test_apply_all_platforms_and_rollout_zero(self) -> None:
        wl_file = self.root / "wl.txt"
        wl_file.write_text("F631A7E4-F568-4A15-A40C-82309F229C28\n", encoding="utf-8")
        out = self.root / "out.json"
        rc = wl.main(
            [
                "--manifest", str(self.manifest),
                "--key", str(self.key),
                "--add", "46BF5ECF-30BA-42D1-8799-84FBE5704317",
                "--file", str(wl_file),
                "--platform", "all",
                "--rollout", "0",
                "--out", str(out),
            ]
        )
        self.assertEqual(rc, 0)
        body = self.read(out)
        m.verify_manifest(body, m.ed25519_pubkey(SEED))
        for name in ("macos", "windows"):
            section = body["platforms"][name]
            self.assertEqual(section["rollout_percent"], 0)
            self.assertEqual(
                section["rollout_whitelist"],
                ["46BF5ECF-30BA-42D1-8799-84FBE5704317", "F631A7E4-F568-4A15-A40C-82309F229C28"],
            )
            self.assertEqual(section["version"], "1.0.42")

    def test_clear_removes_field(self) -> None:
        added = self.root / "added.json"
        wl.main([
            "--manifest", str(self.manifest), "--key", str(self.key),
            "--add", "ID-1", "--out", str(added),
        ])
        cleared = self.root / "cleared.json"
        wl.main([
            "--manifest", str(added), "--key", str(self.key),
            "--clear", "--out", str(cleared),
        ])
        body = self.read(cleared)
        m.verify_manifest(body, m.ed25519_pubkey(SEED))
        for section in body["platforms"].values():
            self.assertNotIn("rollout_whitelist", section)

    def test_single_platform(self) -> None:
        out = self.root / "out.json"
        wl.main([
            "--manifest", str(self.manifest), "--key", str(self.key),
            "--add", "ID-1", "--platform", "windows", "--out", str(out),
        ])
        body = self.read(out)
        self.assertNotIn("rollout_whitelist", body["platforms"]["macos"])
        self.assertEqual(body["platforms"]["windows"]["rollout_whitelist"], ["ID-1"])

    def test_tampered_manifest_rejected(self) -> None:
        body = self.read(self.manifest)
        body["platforms"]["macos"]["version"] = "9.9.9"
        self.manifest.write_text(json.dumps(body), encoding="utf-8")
        with self.assertRaises(SystemExit):
            wl.main([
                "--manifest", str(self.manifest), "--key", str(self.key),
                "--add", "ID-1",
            ])

    def test_invalid_rollout_rejected(self) -> None:
        for value in ("-1", "101"):
            with self.assertRaises(SystemExit):
                wl.main([
                    "--manifest", str(self.manifest), "--key", str(self.key),
                    "--rollout", value,
                ])


if __name__ == "__main__":
    unittest.main()
