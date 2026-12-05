#!/usr/bin/env python3
"""三仓共享发布文件一致性回归测试。

guard.py / manifest_v2.py 使用多行 SHA256 台账，覆盖 guard_lib 全部模块。
本地台账严格校验；找到兄弟仓库时，入口、运行时模块与台账必须逐字节一致。
"""
from __future__ import annotations

import hashlib
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
RELEASE = REPO / "tools" / "release"

SOURCE_FILES = [
    "guard.py",
    "manifest_v2.py",
    "release_tag.py",
    "publish_release.sh",
    "gen_build.py",
    "publish_args.py",
    "update_compare_vectors.json",
]
HASH_FILES = [
    "guard.sha256",
    "manifest_v2.sha256",
    "release_tag.sha256",
    "publish_release.sha256",
    "gen_build.sha256",
    "publish_args.sha256",
    "update_compare_vectors.sha256",
]
RUNTIME_LEDGERS = {"guard.sha256", "manifest_v2.sha256"}
SIBLING_CANDIDATES = (
    ("xiaotu-inventory",),
    ("mote", "mote-md"),
    ("dev_card_cpp",),
)


def _sibling_repos() -> list[Path]:
    repos: list[Path] = []
    for candidates in SIBLING_CANDIDATES:
        for name in candidates:
            path = REPO.parent / name
            if path.is_dir() and path.resolve() != REPO:
                repos.append(path)
                break
    return repos


def _first_diff(ours: bytes, theirs: bytes) -> int:
    for offset, (left, right) in enumerate(zip(ours, theirs)):
        if left != right:
            return offset
    return min(len(ours), len(theirs))


def _ledger_entries(path: Path) -> dict[str, str]:
    entries: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        parts = line.strip().split(None, 1)
        if len(parts) == 2:
            entries[parts[1].strip()] = parts[0].lower()
    return entries


def _runtime_names() -> set[str]:
    names = {"guard.py", "manifest_v2.py"}
    names.update(f"guard_lib/{path.name}"
                 for path in sorted((RELEASE / "guard_lib").glob("*.py")))
    return names


class SharedSyncTest(unittest.TestCase):
    def test_local_runtime_ledgers_complete_and_valid(self) -> None:
        runtime = _runtime_names()
        for ledger in sorted(RUNTIME_LEDGERS):
            with self.subTest(ledger=ledger):
                entries = _ledger_entries(RELEASE / ledger)
                # guard 与 manifest_v2 共用 guard_lib，两份台账都覆盖两个入口。
                expected = {f"tools/release/{name}" for name in runtime}
                self.assertEqual(set(entries), expected, "台账未完整覆盖入口/依赖")
                for rel, digest in entries.items():
                    data = (REPO / rel).read_bytes().replace(b"\r\n", b"\n")
                    self.assertEqual(hashlib.sha256(data).hexdigest(), digest,
                                     f"{rel} 与 {ledger} 不符")

    def test_shared_files_identical_to_siblings(self) -> None:
        siblings = _sibling_repos()
        if not siblings:
            raise unittest.SkipTest("未找到兄弟仓库，跳过跨仓一致性检查")
        for sibling in siblings:
            remote_release = sibling / "tools" / "release"
            names = SOURCE_FILES + HASH_FILES + sorted(_runtime_names())
            for name in sorted(set(names)):
                with self.subTest(repo=sibling.name, file=name):
                    local = RELEASE / name
                    remote = remote_release / name
                    self.assertTrue(local.is_file(), f"本仓缺少 {name}")
                    self.assertTrue(remote.is_file(), f"{sibling.name} 缺少 {name}")
                    ours = local.read_bytes()
                    theirs = remote.read_bytes()
                    if ours == theirs:
                        continue
                    offset = _first_diff(ours, theirs)
                    self.fail(
                        f"{sibling.name}/tools/release/{name} 与本仓不一致："
                        f"首个差异偏移 {offset}"
                        f"（本仓 {len(ours)} 字节，对方 {len(theirs)} 字节）")


if __name__ == "__main__":
    unittest.main()
