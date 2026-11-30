from __future__ import annotations

import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import make_tree_zip  # noqa: E402
import relayup_manifest  # noqa: E402


def write_zip(path: Path, entries: dict[str, bytes]) -> None:
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for name, data in entries.items():
            archive.writestr(name, data)


class MakeTreeZipTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def test_strips_common_top_directory(self) -> None:
        src = self.root / "portable.zip"
        out = self.root / "tree.zip"
        write_zip(src, {
            "xiaotu-inventory-1.0.36-win64/xiaotu-shell.exe": b"shell",
            "xiaotu-inventory-1.0.36-win64/relayup/relayup_app.exe": b"updater",
            "xiaotu-inventory-1.0.36-win64/logs/.keep": b"keep",
        })
        summary = make_tree_zip.build_tree_zip(src, out, ["xiaotu-shell.exe"])
        self.assertEqual(summary["stripped_prefix"], "xiaotu-inventory-1.0.36-win64")
        self.assertEqual(summary["files"], 3)
        self.assertEqual(summary["expanded_size"], len(b"shell") + len(b"updater") + len(b"keep"))
        with zipfile.ZipFile(out) as archive:
            names = sorted(archive.namelist())
        self.assertEqual(names, ["logs/.keep", "relayup/relayup_app.exe", "xiaotu-shell.exe"])

    def test_root_level_archive_is_kept(self) -> None:
        src = self.root / "flat.zip"
        out = self.root / "tree.zip"
        write_zip(src, {
            "xiaotu-shell.exe": b"shell",
            "sub/a.txt": b"a",
        })
        summary = make_tree_zip.build_tree_zip(src, out, ["xiaotu-shell.exe"])
        self.assertEqual(summary["stripped_prefix"], "")
        with zipfile.ZipFile(out) as archive:
            self.assertEqual(sorted(archive.namelist()),
                             ["sub/a.txt", "xiaotu-shell.exe"])

    def test_missing_required_shell_fails(self) -> None:
        src = self.root / "poor.zip"
        write_zip(src, {"pkg/server.exe": b"server"})
        with self.assertRaises(SystemExit):
            make_tree_zip.build_tree_zip(src, self.root / "tree.zip", ["xiaotu-shell.exe"])

    def test_path_escape_rejected(self) -> None:
        src = self.root / "evil.zip"
        write_zip(src, {"pkg/xiaotu-shell.exe": b"shell", "pkg/../../evil.txt": b"evil"})
        with self.assertRaises(SystemExit):
            make_tree_zip.build_tree_zip(src, self.root / "tree.zip", ["xiaotu-shell.exe"])

    def test_expanded_size_matches_relayup_manifest(self) -> None:
        src = self.root / "portable.zip"
        out = self.root / "tree.zip"
        write_zip(src, {
            "pkg/xiaotu-shell.exe": b"x" * 100,
            "pkg/a.bin": b"y" * 33,
        })
        summary = make_tree_zip.build_tree_zip(src, out, ["xiaotu-shell.exe"])
        self.assertEqual(relayup_manifest.archive_expanded_size(out),
                         summary["expanded_size"])


if __name__ == "__main__":
    unittest.main()
