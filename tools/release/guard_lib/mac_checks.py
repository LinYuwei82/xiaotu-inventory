"""macOS DMG / app zip 的签名、版本与内嵌更新地址检查。"""

from __future__ import annotations

import plistlib
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from .config import appcast_key, manifest_key, manifest_v2_key, product_spec
from .errors import die, ok, warn


def _check_notarization(app_path: Path) -> None:
    result = subprocess.run(
        ["spctl", "--assess", "--type", "execute", "-vv", str(app_path)],
        capture_output=True, text=True,
    )
    combined = (result.stdout + result.stderr).strip()
    if "Notarized Developer ID" not in combined and "accepted" not in combined.lower():
        die(f"DMG 内嵌 App 未通过 spctl Gatekeeper 评估：\n    {combined}\n"
            "    期望 source=Notarized Developer ID（已公证的 Developer ID 签名）")
    first = combined.splitlines()[0] if combined else "Notarized Developer ID"
    ok(f"DMG 内 App 签名/公证：{first}")


def _check_bundle_version(info: dict, version: str) -> None:
    got = str(info.get("CFBundleShortVersionString", ""))
    if got != version:
        die(f"DMG 内版本 {got} 与文件名版本 {version} 不一致")
    got_build = str(info.get("CFBundleVersion", ""))
    if not got_build.isdigit() or int(got_build) <= 0:
        die(f"DMG 内 CFBundleVersion（{got_build}）必须是纯数字 > 0；"
            "CMake 需传 -DMOTE_BUILD=<数字>（package_macos.sh 已强制）")
    ok(f"DMG 内嵌版本/build：{got} / {got_build}")


def _check_fenestra_feed(app_path: Path, info: dict, product: str,
                         channel: str, base: str) -> None:
    feed = str(info.get("SUFeedURL", ""))
    if feed or info.get("SUPublicEDKey"):
        die("Fenestra App 不应包含 SUFeedURL / SUPublicEDKey")
    want_manifest = f"{base}/{manifest_v2_key(product, channel)}"
    exe_name = str(info.get("CFBundleExecutable", "MoteFenestra"))
    exe_path = app_path / "Contents" / "MacOS" / exe_name
    if not exe_path.is_file():
        die(f"Fenestra App 缺少主可执行文件：{exe_path}")
    if want_manifest.encode("utf-8") not in exe_path.read_bytes():
        die(f"Fenestra 可执行文件未包含清单地址：{want_manifest}")
    frameworks = app_path / "Contents" / "Frameworks" / "Sparkle.framework"
    if frameworks.exists():
        die("Fenestra App 仍携带 Sparkle.framework")
    ok(f"Fenestra 内嵌 v2 清单地址正确（{want_manifest}）")


def _check_sparkle_feed(info: dict, product: str, channel: str, base: str) -> None:
    feed = str(info.get("SUFeedURL", ""))
    want_feed = f"{base}/{appcast_key(product, channel)}"
    if feed != want_feed:
        die(f"DMG 内 SUFeedURL 与发布地址不一致：\n    包内 {feed or '(空)'}\n"
            f"    应为 {want_feed}")
    if not info.get("SUPublicEDKey"):
        die("DMG 内 App 缺少 SUPublicEDKey")
    ok(f"DMG 内嵌地址正确（{feed}）")


def _check_xiaotu_manifest_url(info: dict, product: str, channel: str,
                               base: str, schema: str) -> None:
    spec = product_spec(product)
    if "XiaotuUpdateManifestURL" not in spec.get("mac_extra", {}):
        return
    key = manifest_v2_key(product, channel) if schema == "v2" \
        else manifest_key(product, channel, "mac")
    want = f"{base}/{key}"
    got_url = str(info.get("XiaotuUpdateManifestURL", ""))
    if got_url != want:
        die(f"DMG 内 XiaotuUpdateManifestURL 与发布地址不一致："
            f"{got_url or '(空)'} != {want}")


def check_mac_embed(path: Path, product: str, channel: str, base: str,
                    version: str, schema: str,
                    update_mode: str = "sparkle") -> None:
    if sys.platform != "darwin":
        warn("非 macOS 环境，跳过 DMG 内嵌地址检查与签名/公证验证")
        return
    with tempfile.TemporaryDirectory() as mount:
        subprocess.run(
            ["hdiutil", "attach", "-nobrowse", "-readonly", "-mountpoint",
             mount, str(path)],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        try:
            apps = list(Path(mount).glob("*.app"))
            plists = list(Path(mount).glob("*.app/Contents/Info.plist"))
            if not plists:
                die(f"DMG 内没有 .app/Contents/Info.plist：{path}")
            with plists[0].open("rb") as handle:
                info = plistlib.load(handle)
            app_path = apps[0]
            _check_notarization(app_path)
            _check_bundle_version(info, version)
            if update_mode == "fenestra":
                _check_fenestra_feed(app_path, info, product, channel, base)
            else:
                _check_sparkle_feed(info, product, channel, base)
            _check_xiaotu_manifest_url(info, product, channel, base, schema)
        finally:
            subprocess.run(["hdiutil", "detach", mount, "-quiet"],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def check_mac_app_zip(path: Path, version: str) -> None:
    """Fenestra swap_app_bundle 只解包 zip 顶层的一个 .app。"""
    with zipfile.ZipFile(path) as archive:
        roots = {name.replace("\\", "/").split("/", 1)[0]
                 for name in archive.namelist()
                 if not name.startswith("__MACOSX/")}
        apps = [root for root in roots if root.endswith(".app")]
        if len(apps) != 1 or len(roots - set(apps)):
            die("macOS app zip 顶层必须且只能有一个 .app（不能嵌套在目录中，"
                "也不能附带 DMG/脚本）")
        plist = f"{apps[0]}/Contents/Info.plist"
        if plist not in archive.namelist():
            die(f"app zip 缺少 {plist}")
        with archive.open(plist) as handle:
            info = plistlib.load(handle)
        if str(info.get("CFBundleShortVersionString", "")) != version:
            die("app zip 内版本与清单/文件名不一致")
        if info.get("SUFeedURL") or info.get("SUPublicEDKey"):
            die("app zip 的 Info.plist 仍含 Sparkle 更新键")
    ok("macOS app zip 顶层 .app / 版本 / 无 Sparkle 键检查通过")
