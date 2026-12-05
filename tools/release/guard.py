#!/usr/bin/env python3
"""三产品发布门禁（兼容入口）。

实现已按规则、HTTP、平台检查、命令、doctor 与 selftest 拆分到 guard_lib。
本模块继续重导出原有公开/私有符号，CLI、输出和退出码保持兼容。
"""

from __future__ import annotations

import argparse
import base64
import glob
import hashlib
import json
import os
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import zipfile
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

_RELEASE_DIR = str(Path(__file__).resolve().parent)
if _RELEASE_DIR not in sys.path:
    sys.path.insert(0, _RELEASE_DIR)

# Windows 控制台默认 cp1252/GBK，输出 ✓ 会抛 UnicodeEncodeError。
for _stream in (sys.stdout, sys.stderr):
    if hasattr(_stream, "reconfigure"):
        try:
            _stream.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass

from guard_lib.artifacts import Artifact, collect_artifacts
from guard_lib.config import (
    DEFAULT_BASE,
    GUARD_VERSION,
    HEADERS,
    PRODUCTS,
    V2_ISO_RE,
    V2_PLATFORM,
    V2_ROLE_EXT,
    V2_ROLE_MAP,
    appcast_key,
    artifact_key,
    check_channel,
    check_url,
    file_digests,
    manifest_key,
    manifest_v2_key,
    parse_version,
    parse_version_v2,
    product_spec,
    version_cmp,
    vtuple,
)
from guard_lib.doctor import (
    _CONFIG_DIRS,
    _OSS_ENV,
    _OSS_PY,
    _doctor_check_cmd,
    _doctor_check_file,
    cmd_doctor,
)
from guard_lib.errors import GuardError, die, ok, warn
from guard_lib.http import _request, existing_artifact_ok, get_json, get_text, head
from guard_lib.legacy_manifest import (
    check_devcard_manifest,
    check_manifest,
    check_mote_manifest,
    check_xiaotu_manifest,
    live_version,
)
from guard_lib.mac_checks import (
    _check_bundle_version,
    _check_fenestra_feed,
    _check_notarization,
    _check_sparkle_feed,
    _check_xiaotu_manifest_url,
    check_mac_app_zip,
    check_mac_embed,
)
from guard_lib.manifest_v2 import (
    _load_public_file,
    _validate_artifact_entry,
    _validate_artifacts,
    _validate_build_alignment,
    _validate_devcard_platforms,
    _validate_header,
    _verify_signature,
    check_manifest_v2,
    live_version_v2,
    load_pub_bytes_arg,
    v2_canonical_bytes,
)
from guard_lib.ed25519 import (
    _B,
    _Bx,
    _By,
    _D,
    _I,
    _IDENT,
    _L,
    _P,
    _add,
    _compress,
    _decompress,
    _inv,
    _mult,
    _xrecover,
    ed25519_verify,
)
from guard_lib.commands import cmd_preflight, cmd_verify_live
from guard_lib.selftest import cmd_selftest
from guard_lib.selftest_common import expect_error as _expect_error
_ED_P, _ED_L = _P, _L
_ED_D, _ED_I = _D, _I
_ED_By, _ED_Bx, _ED_B, _ED_IDENT = _By, _Bx, _B, _IDENT
_ed_inv, _ed_xrecover = _inv, _xrecover
_ed_add, _ed_mult = _add, _mult
_ed_compress, _ed_decompress = _compress, _decompress

from guard_lib.windows_checks import (
    _BUILD_STAMP_PREFIX,
    _extract_build_from_bytes,
    _extract_shell_from_iscc_with_innounp,
    _find_innounp,
    _read_exe_bytes,
    check_win_build_stamp,
    check_win_embed,
    check_win_fenestra,
)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="三产品发布门禁")
    parser.add_argument("--version", action="version", version=GUARD_VERSION)
    sub = parser.add_subparsers(dest="cmd", required=True)

    sub.add_parser("selftest", help="离线自检")
    sub.add_parser("version", help="打印版本")
    doctor_parser = sub.add_parser("doctor", help="检查发布凭据/密钥/工具是否就绪")
    doctor_parser.add_argument("--product", required=True, choices=sorted(PRODUCTS))
    doctor_parser.add_argument("--platform", default="mac", choices=["mac", "win", "both"],
                               help="要发布的目标平台（默认 mac）")
    doctor_parser.add_argument("--mac-update", choices=["sparkle", "fenestra"],
                               default="sparkle",
                               help="mote fenestra 模式不检查 Sparkle 私钥/sign_update")

    for name in ("preflight", "verify-live"):
        item = sub.add_parser(name)
        item.add_argument("--product", required=True, choices=sorted(PRODUCTS))
        item.add_argument("--kind", required=True, choices=["mac", "win"])
        item.add_argument("--file", required=True, help="dmg / setup.exe / zip")
        item.add_argument("--zip", help="win: 绿色包；mac: Fenestra 顶层 .app zip")
        item.add_argument("--mac-update", choices=["sparkle", "fenestra"],
                          default="sparkle",
                          help="macOS 更新形态；fenestra 不要求 appcast/Sparkle 公钥")
        item.add_argument("--win-update", choices=["legacy", "fenestra"],
                          default="legacy",
                          help="Windows 壳形态；fenestra 额外门禁绿色包内 "
                               "WebView2Loader.dll 随包（仅 mote）")
        item.add_argument("--name", help="主产物远端文件名（本地名不规范时使用）")
        item.add_argument("--zip-name", help="绿色包远端文件名")
        item.add_argument("--channel", default="stable")
        item.add_argument("--base", default=DEFAULT_BASE)
        item.add_argument("--version", dest="version", help="断言文件名版本")
        item.add_argument("--offline", action="store_true", help="preflight 跳过线上检查")
        item.add_argument("--manifest", help="v2 preflight：本地已签名 manifest.json 路径")
        item.add_argument("--build", type=int, default=None,
                           help="v2：本次发布的 Windows 构建号")
        item.add_argument("--pub", help="v2：Ed25519 公钥文件（PEM/hex/base64）用于验签")
        item.add_argument("--pub-hex", help="v2：Ed25519 公钥 hex（与 --pub 二选一）")
        # 单平台热修请显式加 --allow-build-drift，并在发布记录写明原因。
        item.add_argument("--allow-build-drift", action="store_true",
                          help="v2：允许同版本两平台 build 不同"
                               "（单平台热修，需在发布记录写明原因）")
    return parser


def main(argv: Optional[List[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if args.cmd == "selftest":
            return cmd_selftest()
        if args.cmd == "version":
            print(GUARD_VERSION)
            return 0
        if args.cmd == "doctor":
            return cmd_doctor(args)
        if args.cmd == "preflight":
            return cmd_preflight(args)
        return cmd_verify_live(args)
    except GuardError as exc:
        print(f"guard: {exc}", file=sys.stderr)
        return 1
    except subprocess.CalledProcessError as exc:
        print(f"guard: 外部命令失败：{exc}", file=sys.stderr)
        return 1
    except zipfile.BadZipFile as exc:
        print(f"guard: 不是合法的 zip 文件：{exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
