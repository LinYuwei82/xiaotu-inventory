#!/usr/bin/env python3
"""写入/清除更新清单的灰度白名单（rollout_whitelist），可选同时改 rollout_percent。

纯标准库实现：复用 tools/release/manifest_v2.py 的 Ed25519 与规范化签名规则，
不引入 cryptography 依赖（Windows 发布机也能直接跑）。

白名单按 install_id 命中：清单 platforms.<platform>.rollout_whitelist（v1 在顶层）。
它是已签名清单的一部分，服务端与桌面壳读同一份清单，因此两边判定天然一致；
旧客户端忽略未知字段，仍按 rollout_percent 分桶，不会被新字段破坏。

用法：
  # 写入白名单并顺带上传前的比例（0 表示停量，仅白名单放行）
  python3 tools/package/manifest_whitelist.py \
    --manifest dist/manifest.json --key ~/.config/xiaotu-updates/update_signing_2026.pem \
    --file deploy/rollout_whitelist.txt --platform all --rollout 10

  # 只回滚到停量档，保留现有白名单
  python3 tools/package/manifest_whitelist.py \
    --manifest dist/manifest.json --key ... --rollout 0 --platform all

  # 清除白名单（恢复纯随机比例）
  python3 tools/package/manifest_whitelist.py \
    --manifest dist/manifest.json --key ... --clear --platform all
"""

from __future__ import annotations

import argparse
import base64
import json
import sys
from pathlib import Path
from typing import Any

# 复用三仓共享工具的 Ed25519 与规范化规则，避免两份签名实现漂移。
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))
import manifest_v2 as m  # noqa: E402


def normalize_whitelist(values: list[str]) -> list[str]:
    """逗号分隔的 install_id 列表：去空白、去重、保持输入顺序。"""
    entries: list[str] = []
    for value in values:
        for piece in str(value).split(","):
            item = piece.strip()
            if item and item not in entries:
                entries.append(item)
    return entries


def read_whitelist_file(path: Path) -> list[str]:
    """一行一个 install_id；空行、整行注释与行尾 # 注释忽略，允许 UTF-8 BOM。"""
    entries: list[str] = []
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        item = line.split("#", 1)[0].strip()
        if not item:
            continue
        if item not in entries:
            entries.append(item)
    return entries


def verify_original(body: dict[str, Any], seed: bytes) -> None:
    signature = body.get("signature")
    if not isinstance(signature, str) or not signature:
        raise SystemExit("输入清单缺少 signature，拒绝重签")
    try:
        valid = m.ed25519_verify(
            m.ed25519_pubkey(seed), m.canonical_bytes(body), base64.b64decode(signature)
        )
    except Exception as exc:  # noqa: BLE001 - 统一转成可读错误
        raise SystemExit(f"原清单签名无效，拒绝改写：{exc}") from exc
    if not valid:
        raise SystemExit("原清单签名无效，拒绝改写（清单已被改动或私钥不匹配）")


def _rewrite_section(
    section: dict[str, Any],
    entries: list[str],
    clear: bool,
    rollout: int | None,
) -> None:
    if clear:
        section.pop("rollout_whitelist", None)
    elif entries:
        section["rollout_whitelist"] = entries
    if rollout is not None:
        section["rollout_percent"] = int(rollout)


def _rewrite_v2(
    updated: dict[str, Any],
    entries: list[str],
    clear: bool,
    rollout: int | None,
    platform: str,
) -> None:
    platforms = updated.get("platforms")
    if not isinstance(platforms, dict) or not platforms:
        raise SystemExit("清单缺少 platforms")
    targets = sorted(platforms) if platform == "all" else [platform]
    for name in targets:
        section = platforms.get(name)
        if not isinstance(section, dict):
            raise SystemExit(f"清单缺少 platforms.{name}")
        _rewrite_section(section, entries, clear, rollout)


def rewrite(
    body: dict[str, Any],
    entries: list[str],
    clear: bool,
    rollout: int | None,
    platform: str,
) -> dict[str, Any]:
    updated = json.loads(json.dumps(body))
    updated.pop("signature", None)
    if updated.get("manifest_version") == m.SCHEMA_VERSION:
        _rewrite_v2(updated, entries, clear, rollout, platform)
    else:
        _rewrite_section(updated, entries, clear, rollout)
    return updated


def _read_entries(args: argparse.Namespace) -> list[str]:
    entries = normalize_whitelist(args.add or [])
    for extra in args.file or []:
        entries.extend(read_whitelist_file(Path(extra)))
    return list(dict.fromkeys(entries))


def _validate_apply_args(args: argparse.Namespace, entries: list[str]) -> None:
    if args.clear and entries:
        raise SystemExit("--clear 与 --add/--file 不能同时使用")
    if not entries and not args.clear and args.rollout is None:
        raise SystemExit("至少需要 --add / --file / --clear / --rollout 之一")
    if any(not item for item in entries):
        raise SystemExit("白名单不能包含空 install_id")
    if args.rollout is not None and not 0 <= int(args.rollout) <= 100:
        raise SystemExit("--rollout 必须在 0–100 之间（0 表示停量，仅白名单放行）")


def _verify_resigned(signed: dict[str, Any], seed: bytes) -> None:
    # 自校验（v1/v2 通用），避免写出坏签名。
    if not m.ed25519_verify(
        m.ed25519_pubkey(seed),
        m.canonical_bytes(signed),
        base64.b64decode(signed["signature"]),
    ):
        raise SystemExit("重签后自校验失败，未写出文件")


def _print_apply_result(
    args: argparse.Namespace,
    updated: dict[str, Any],
    entries: list[str],
    out: Path,
) -> None:
    scope = args.platform if updated.get("manifest_version") == m.SCHEMA_VERSION else "v1"
    if args.clear:
        action = "清除白名单"
    elif entries:
        action = f"白名单 {len(entries)} 台"
    else:
        action = "白名单未变"
    rollout = "" if args.rollout is None else f" · rollout={args.rollout}%"
    print(f"已重签：{out}（{action}{rollout} · {scope}）")


def command_apply(args: argparse.Namespace) -> int:
    path = Path(args.manifest)
    body = json.loads(path.read_text(encoding="utf-8"))
    seed = m.load_private_seed(Path(args.key))
    verify_original(body, seed)

    entries = _read_entries(args)
    _validate_apply_args(args, entries)
    updated = rewrite(body, entries, args.clear, args.rollout, args.platform)
    signed = m.sign_manifest(updated, seed)
    _verify_resigned(signed, seed)

    out = Path(args.out) if args.out else path
    out.write_text(
        json.dumps(signed, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    _print_apply_result(args, updated, entries, out)
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="更新清单灰度白名单工具")
    parser.add_argument("--manifest", required=True, help="已有的已签名清单")
    parser.add_argument("--key", required=True, help="Ed25519 私钥（PEM 或 32 字节种子）")
    parser.add_argument(
        "--add", action="append", default=[], help="install_id，逗号分隔或重复传"
    )
    parser.add_argument(
        "--file",
        action="append",
        default=[],
        help="白名单文件：一行一个 install_id，# 注释与空行忽略",
    )
    parser.add_argument("--clear", action="store_true", help="删除 rollout_whitelist 字段")
    parser.add_argument(
        "--rollout", type=int, default=None, help="同时改 rollout_percent（0–100，0=停量）"
    )
    parser.add_argument(
        "--platform", default="all", choices=["all", "macos", "windows"], help="v2 平台段"
    )
    parser.add_argument("--out", default="", help="输出路径；默认覆盖输入清单")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return command_apply(args)
    except m.ManifestError as exc:
        print(f"manifest_whitelist: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
