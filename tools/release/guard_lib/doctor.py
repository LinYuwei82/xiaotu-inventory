"""guard doctor：发布凭据、密钥与平台工具检查。"""

from __future__ import annotations

import argparse
import glob
import os
import re
import shutil
from pathlib import Path
from typing import List, Tuple

_CONFIG_DIRS = {
    "mote": {
        "sign_key": "~/.config/mote-updates/ed25519_seed.b64",
        "sparkle_key": "~/.config/mote-updates/sparkle_ed25519_seed.b64",
    },
    "xiaotu": {
        "sign_key": "~/.config/xiaotu-updates/update_signing_2026.pem",
    },
    "devcard": {
        "sign_key": "~/.config/devcard/manifest-keys/ed25519_seed.b64",
        "sparkle_key": "~/.config/devcard/sparkle-keys/private_key.pem",
    },
}
_OSS_ENV = "~/.config/xiaotu-updates/.env"  # 三产品共用
_OSS_PY = "~/.venv-oss/bin/python"


def _doctor_check_file(path_str: str, desc: str, *,
                       required: bool = True) -> Tuple[str, str]:
    """检查文件/目录；$VAR 形式会同时检查对应环境变量。"""
    path = Path(path_str).expanduser()
    if path.is_file() or path.is_dir():
        return "✓", f"{desc}\n    {path}"
    env_match = re.match(r"^\$(\w+)", path_str)
    if env_match:
        value = os.environ.get(env_match.group(1))
        if value:
            return "✓", f"{desc}（环境变量 {env_match.group(1)}）\n    {value}"
    if required:
        return "✗", f"{desc} 缺失\n    {path}"
    return "!", f"{desc}（可选，未配置）\n    {path}"


def _doctor_check_cmd(cmd: str, desc: str) -> Tuple[str, str]:
    found = shutil.which(cmd)
    if found:
        return "✓", f"{desc}\n    {found}"
    return "✗", f"{desc}（未在 PATH 中找到 {cmd}）"


def _record(checks: List[Tuple[str, str]], icon: str, line: str) -> None:
    checks.append((icon, line))
    print(f"  {icon} {line}")


def _check_keys(args: argparse.Namespace,
                checks: List[Tuple[str, str]]) -> None:
    keys = _CONFIG_DIRS.get(args.product, {})
    if "sign_key" in keys:
        icon, line = _doctor_check_file(keys["sign_key"], "v2 清单 Ed25519 签名种子")
        _record(checks, icon, line)
    sparkle_required = (args.platform in ("mac", "both") and "sparkle_key" in keys
                       and not (args.product == "mote"
                                and args.mac_update == "fenestra"))
    if sparkle_required:
        icon, line = _doctor_check_file(
            keys["sparkle_key"], "Sparkle Ed25519 签名私钥", required=False)
        _record(checks, icon, line)


def _check_oss(checks: List[Tuple[str, str]]) -> None:
    for path, desc in (
        (_OSS_ENV, "OSS 凭据文件（三产品共用）"),
        (_OSS_PY, "oss2 虚拟环境（.venv-oss/bin/python）"),
    ):
        icon, line = _doctor_check_file(path, desc, required=False)
        _record(checks, icon, line)


def _check_sparkle(args: argparse.Namespace,
                   checks: List[Tuple[str, str]]) -> None:
    needed = args.platform in ("mac", "both") and not (
        args.product == "mote" and args.mac_update == "fenestra")
    if not needed:
        return
    sparkle_bin = os.environ.get("SPARKLE_BIN")
    if sparkle_bin and Path(f"{sparkle_bin}/sign_update").is_file():
        line = f"Sparkle sign_update（SPARKLE_BIN）\n    {sparkle_bin}/sign_update"
        _record(checks, "✓", line)
        return
    hits = glob.glob(str(Path.home() / "Downloads/Sparkle-*/bin/sign_update"))
    if hits:
        _record(checks, "✓", f"Sparkle sign_update（自动探测）\n    {hits[0]}")
        return
    print("  ! Sparkle sign_update（macOS 自动更新需要，未找到）\n"
          "    设置 SPARKLE_BIN 指向 Sparkle 发行包的 bin 目录")
    checks.append(("!", "SPARKLE_BIN 未设置"))


def _check_tools(platform: str, checks: List[Tuple[str, str]]) -> None:
    print()
    for cmd in ("cmake", "git"):
        icon, line = _doctor_check_cmd(cmd, f"系统命令 {cmd}")
        _record(checks, icon, line)
    if platform == "win":
        return
    if platform in ("mac", "both"):
        for cmd in ("spctl", "codesign", "hdiutil", "xcrun"):
            icon, line = _doctor_check_cmd(cmd, f"macOS 工具 {cmd}")
            _record(checks, icon, line)


def cmd_doctor(args: argparse.Namespace) -> int:
    """检查发布环境所需的凭据、密钥、工具是否就绪。"""
    checks: List[Tuple[str, str]] = []
    print(f"guard doctor — {args.product} 发布环境检查"
          f"（platform={args.platform}）\n")
    _check_keys(args, checks)
    _check_oss(checks)
    _check_sparkle(args, checks)
    _check_tools(args.platform, checks)

    passed = sum(1 for icon, _ in checks if icon == "✓")
    warnings = sum(1 for icon, _ in checks if icon == "!")
    failed = sum(1 for icon, _ in checks if icon == "✗")
    print()
    print(f"总计：{passed} ✓ / {warnings} ! / {failed} ✗")
    if failed:
        print("有必需项缺失，补齐后才能发布。")
        return 1
    if warnings:
        print("有可选项未配置（如 Sparkle / oss2），某些发布步骤会跳过。")
    return 0
