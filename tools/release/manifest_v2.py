#!/usr/bin/env python3
"""更新清单 Schema v2 统一生成/签名/验签工具（兼容入口）。

实现按密钥、序列化、命令与自检拆分到 guard_lib；公开 API 与原有私有
密码学符号仍可从本模块导入。用法见原文件文档或各子命令 --help。
"""

from __future__ import annotations

import argparse
import base64
import datetime as dt
import hashlib
import json
import re
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

_RELEASE_DIR = str(Path(__file__).resolve().parent)
if _RELEASE_DIR not in sys.path:
    sys.path.insert(0, _RELEASE_DIR)

from guard_lib import ed25519 as _ed
from guard_lib.ed25519 import ed25519_pubkey, ed25519_sign, ed25519_verify
from guard_lib.errors import ManifestError, manifest_die as die
from guard_lib.keys import (
    _PKCS8_PREFIX,
    _SPKI_PREFIX,
    _pem_der_body,
    load_private_seed,
    load_public_bytes,
    write_pem_pair,
)
from guard_lib.v2_commands import (
    build_platform_section,
    command_generate,
    command_pubkey,
    command_resign,
    command_verify,
    resign_manifest,
)
from guard_lib.v2_schema import (
    DEFAULT_BASE,
    KEY_ID_DEFAULT,
    MANDATORY_REASONS,
    PLATFORM_ROLES,
    PRODUCTS,
    ROLE_EXT,
    SCHEMA_VERSION,
    TOP_FIELDS,
    VERSION_RE,
    canonical_bytes,
    check_artifact_entry,
    check_artifact_name,
    now_iso,
    sha256_file,
    sign_manifest,
    v2_artifact_name,
    verify_manifest,
)
from guard_lib.v2_selftest import (
    _MSG as _SELFTEST_MSG,
    _PUB as _SELFTEST_PUB,
    _SEED as _SELFTEST_SEED,
    _SIG as _SELFTEST_SIG,
    run_selftest,
)

# 保留旧模块私有符号，避免外部脚本或调试代码依赖发生变化。
_P, _L, _INV_P = _ed._P, _ed._L, _ed._INV_P
_D, _I = _ed._D, _ed._I
_By, _Bx, _B, _IDENT = _ed._By, _ed._Bx, _ed._B, _ed._IDENT
_inv, _xrecover = _ed._inv, _ed._xrecover
_add, _mult, _compress, _decompress = _ed._add, _ed._mult, _ed._compress, _ed._decompress
_secret_expand = _ed._secret_expand

for _stream in (sys.stdout, sys.stderr):
    if hasattr(_stream, "reconfigure"):
        try:
            _stream.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass


def cmd_selftest(args: argparse.Namespace) -> int:
    return run_selftest(main)


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description="更新清单 Schema v2 工具")
    sub = p.add_subparsers(dest="command", required=True)

    gen = sub.add_parser("generate", help="生成并签名 manifest.json")
    gen.add_argument("--product", required=True, choices=PRODUCTS)
    gen.add_argument("--channel", default="stable", choices=["stable", "beta"])
    gen.add_argument("--platform", required=True, choices=["macos", "windows"])
    gen.add_argument("--version", required=True)
    gen.add_argument("--build", required=True, type=int,
                     help="构建号（纯数字、单调递增，macOS/Windows 都必填）")
    gen.add_argument("--min-os", default="")
    gen.add_argument("--artifact", action="append", default=[],
                     help="产物，格式 role=path；macOS 支持 dmg/zip，"
                          "Windows 支持 setup/portable，可重复")
    gen.add_argument("--notes-url", default="")
    gen.add_argument("--rollout", default=100, type=int)
    gen.add_argument("--mandatory", action="store_true")
    gen.add_argument("--mandatory-reason", default="", choices=list(MANDATORY_REASONS))
    gen.add_argument("--mandatory-deadline", default="")
    gen.add_argument("--base", default=DEFAULT_BASE)
    gen.add_argument("--key-id", default=KEY_ID_DEFAULT)
    gen.add_argument("--key", required=True, help="Ed25519 私钥（PEM 或 32 字节种子）")
    gen.add_argument("--prev", default="", help="已有 v2 清单；本次平台段合并进去后整体重签")
    gen.add_argument("--out", required=True)
    gen.set_defaults(func=command_generate)

    res = sub.add_parser("resign", help="改 rollout_percent / notes_url / 撤回强制更新后重新签名")
    res.add_argument("--manifest", required=True)
    res.add_argument("--key", required=True, help="Ed25519 私钥（PEM 或 32 字节种子）")
    res.add_argument("--rollout", type=int, default=None, help="1–100；不改则不传")
    res.add_argument("--notes-url", default=None, help="发布说明页绝对地址；补发说明页时使用")
    res.add_argument("--clear-mandatory", action="store_true",
                     help="撤回强制更新：移除 mandatory* 三字段后重签")
    res.add_argument("--platform", default="all", choices=["all", "macos", "windows"])
    res.add_argument("--out", default="", help="输出路径；默认覆盖输入清单")
    res.set_defaults(func=command_resign)

    ver = sub.add_parser("verify", help="校验清单签名与结构，可附带产物比对")
    ver.add_argument("--manifest", required=True)
    ver.add_argument("--pub", default="", help="Ed25519 公钥（PEM 或 raw）")
    ver.add_argument("--key", default="", help="没有公钥文件时用私钥推导")
    ver.add_argument("--artifact", action="append", default=[],
                     help="产物比对，格式 role=path，可重复")
    ver.add_argument("--file", default="",
                     help="兼容旧调用：待校验产物路径，命中清单任一产物即可")
    ver.set_defaults(func=command_verify)

    pk = sub.add_parser("pubkey", help="从私钥导出公钥 / PEM 对")
    pk.add_argument("--key", required=True)
    pk.add_argument("--export", default="", help="导出 PEM 到该目录")
    pk.set_defaults(func=command_pubkey)

    st = sub.add_parser("selftest", help="离线自检")
    st.set_defaults(func=cmd_selftest)
    return p


def main(argv: Optional[List[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return args.func(args)
    except ManifestError as exc:
        print(f"manifest_v2: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
