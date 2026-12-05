"""guard selftest 的 Windows zip / 内嵌 URL / Fenestra / build stamp 用例。"""

from __future__ import annotations

import tempfile
import zipfile
from pathlib import Path

from .selftest_common import expect_error
from .windows_checks import check_win_build_stamp, check_win_embed, check_win_fenestra

_BASE = "https://dl.xiaotu.online"


def _write_zip(path: Path, members: dict[str, bytes]) -> None:
    with zipfile.ZipFile(path, "w") as archive:
        for name, data in members.items():
            archive.writestr(name, data)


def embedded_urls() -> int:
    n = 0
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        first = root / "Mote-1.0.1-win64-portable.zip"
        url = f"{_BASE}/mote/updates/stable/windows.json"
        _write_zip(first, {"Mote-Windows/Mote.exe":
                           f"junk {url} junk".encode("utf-16-le")})
        check_win_embed(first, "mote", "stable", _BASE, "v1"); n += 1

        second = root / "Mote-1.0.2-win64-portable.zip"
        _write_zip(second, {"Mote-Windows/Mote.exe": f"ascii {url}".encode()})
        check_win_embed(second, "mote", "stable", _BASE, "v1"); n += 1

        bad = root / "bad.zip"
        _write_zip(bad, {"Mote-Windows/Mote.exe":
                         b"https://dl.xiaotu.online/windows/stable/latest.json"})
        expect_error(lambda: check_win_embed(
            bad, "mote", "stable", _BASE, "v1"), "旧构建产物"); n += 1
    return n


def fenestra_dll() -> int:
    n = 0
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        good = root / "mote-1.0.41-win64-portable.zip"
        _write_zip(good, {
            "Mote-Windows/Mote.exe":
                b"https://dl.xiaotu.online/mote/updates/stable/manifest.json",
            "Mote-Windows/WebView2Loader.dll": b"MZ",
        })
        check_win_fenestra(good, "mote"); n += 1

        missing = root / "mote-1.0.42-win64-portable.zip"
        _write_zip(missing, {"Mote-Windows/Mote.exe": b"x"})
        expect_error(lambda: check_win_fenestra(missing, "mote"),
                     "WebView2Loader.dll"); n += 1

        nested = root / "mote-1.0.43-win64-portable.zip"
        _write_zip(nested, {
            "Mote-Windows/Mote.exe": b"x",
            "WebView2Loader.dll": b"MZ",  # zip 根，不与 EXE 同层
        })
        expect_error(lambda: check_win_fenestra(nested, "mote"), "同层"); n += 1
        expect_error(lambda: check_win_fenestra(good, "xiaotu"), "仅支持 mote"); n += 1
    return n


def v2_embedded_urls() -> int:
    n = 0
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        good = root / "mote-1.0.3-win64-portable.zip"
        _write_zip(good, {"Mote-Windows/Mote.exe":
                          f"{_BASE}/mote/updates/stable/manifest.json".encode()})
        check_win_embed(good, "mote", "stable", _BASE, "v2"); n += 1

        bad = root / "mote-1.0.4-win64-portable.zip"
        _write_zip(bad, {"Mote-Windows/Mote.exe":
                         f"{_BASE}/mote/updates/stable/windows.json".encode()})
        expect_error(lambda: check_win_embed(
            bad, "mote", "stable", _BASE, "v2"), "旧构建产物"); n += 1
    return n


def build_stamps() -> int:
    n = 0
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        good = root / "mote-1.0.3-win64-portable.zip"
        _write_zip(good, {"Mote.exe": b"junk MOTE_BUILD=202611181542 end"})
        check_win_build_stamp(good, 202611181542, "mote"); n += 1

        utf16 = root / "mote-1.0.3-utf16.zip"
        stamp = (b"M\x00O\x00T\x00E\x00_\x00B\x00U\x00I\x00L\x00D\x00=\x00"
                 b"2\x000\x002\x006\x001\x001\x001\x008\x001\x005\x004\x002\x00")
        _write_zip(utf16, {"Mote.exe": stamp + b"junk"})
        check_win_build_stamp(utf16, 202611181542, "mote"); n += 1
        expect_error(lambda: check_win_build_stamp(
            good, 999999999999, "mote"), "EXE 内构建号"); n += 1

        no_stamp = root / "nobuild.zip"
        _write_zip(no_stamp, {"Mote.exe": b"no build stamp here"})
        check_win_build_stamp(no_stamp, 202611181542, "mote"); n += 1

        devcard = root / "devcard-1.2.8-win64-portable.zip"
        _write_zip(devcard, {"DevCard.exe": b"junk DEVCARD_BUILD=202611181646 end"})
        check_win_build_stamp(devcard, 202611181646, "devcard"); n += 1
    return n
