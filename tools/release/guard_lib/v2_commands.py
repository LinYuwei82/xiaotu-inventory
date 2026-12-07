"""manifest_v2 的 generate / verify / pubkey / resign 命令实现。"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any, Dict

from .ed25519 import ed25519_pubkey
from .errors import manifest_die as die
from .keys import load_private_seed, load_public_bytes, write_pem_pair
from .v2_schema import (
    KEY_ID_DEFAULT,
    MANDATORY_REASONS,
    PLATFORM_ROLES,
    ROLE_EXT,
    SCHEMA_VERSION,
    VERSION_RE,
    canonical_bytes,
    now_iso,
    sha256_file,
    sign_manifest,
    v2_artifact_name,
    validate_rollout_and_notes,
    verify_manifest,
)


def resign_targets(body: Dict[str, Any], platform: str, rollout, notes_url,
                   clear_mandatory: bool) -> list[str]:
    if body.get("manifest_version") != SCHEMA_VERSION:
        die(f"输入清单不是 v2（manifest_version={body.get('manifest_version')}）")
    if not isinstance(body.get("signature"), str) or not body["signature"]:
        die("输入清单缺少 signature，拒绝重签")
    platforms = body.get("platforms")
    if not isinstance(platforms, dict) or not platforms:
        die("清单缺少 platforms")
    if rollout is None and notes_url is None and not clear_mandatory:
        die("resign 至少需要 --rollout / --notes-url / --clear-mandatory 之一")
    validate_rollout_and_notes(rollout, notes_url)
    targets = sorted(platforms) if platform == "all" else [platform]
    for name in targets:
        if not isinstance(platforms.get(name), dict):
            die(f"清单缺少 platforms.{name}")
    return targets


def apply_resign_changes(updated: Dict[str, Any], targets: list[str], rollout,
                         notes_url, clear_mandatory: bool) -> None:
    for name in targets:
        section = updated["platforms"][name]
        if rollout is not None:
            section["rollout_percent"] = int(rollout)
        if notes_url is not None:
            section["notes_url"] = str(notes_url)
        if clear_mandatory:
            for key in ("mandatory", "mandatory_reason", "mandatory_deadline"):
                section.pop(key, None)


def resign_manifest(body: Dict[str, Any], seed: bytes, rollout=None,
                    platform: str = "all", notes_url=None,
                    clear_mandatory: bool = False) -> Dict[str, Any]:
    """改灰度比例、说明页或撤回强制更新后整体重签，其他内容保持原样。"""
    targets = resign_targets(body, platform, rollout, notes_url, clear_mandatory)
    updated = json.loads(json.dumps(body))
    updated.pop("signature", None)
    apply_resign_changes(updated, targets, rollout, notes_url, clear_mandatory)
    if notes_url is not None or clear_mandatory:
        # 清单内容变了，时间戳随之更新；rollout 放量不算内容变化，保持原值。
        updated["updated_at"] = now_iso()
    signed = sign_manifest(updated, seed)
    verify_manifest(signed, ed25519_pubkey(seed))
    return signed


def _write_json(path: Path, body: Dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        json.dumps(body, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8")


def command_resign(args: argparse.Namespace) -> int:
    path = Path(args.manifest)
    body = json.loads(path.read_text(encoding="utf-8"))
    signed = resign_manifest(body, load_private_seed(Path(args.key)), args.rollout,
                             args.platform, args.notes_url, args.clear_mandatory)
    out = Path(args.out) if args.out else path
    _write_json(out, signed)
    changes = []
    if args.rollout is not None:
        changes.append(f"rollout={args.rollout}%")
    if args.notes_url is not None:
        changes.append(f"notes_url={args.notes_url}")
    if args.clear_mandatory:
        changes.append("已撤回强制更新")
    print(f"已重签：{out}（{' · '.join(changes)} · {args.platform}）")
    return 0


def collect_artifacts(args: argparse.Namespace, version: str) -> Dict[str, Any]:
    artifacts: Dict[str, Any] = {}
    for item in args.artifact or []:
        role, sep, path_str = item.partition("=")
        if not sep or role not in ROLE_EXT:
            die(f"--artifact 格式应为 role=path，role ∈ {sorted(ROLE_EXT)}：{item}")
        if args.platform not in PLATFORM_ROLES or role not in PLATFORM_ROLES[args.platform]:
            die(f"{args.platform} 平台不接受产物类型 {role}"
                f"（允许 {PLATFORM_ROLES[args.platform]}）")
        path = Path(path_str)
        if not path.is_file():
            die(f"{role} 产物不存在：{path}")
        remote = v2_artifact_name(args.product, version, role)
        url = f"{args.base.rstrip('/')}/{args.product}/{remote}"
        artifacts[role] = {
            "url": url,
            "size": path.stat().st_size,
            "sha256": sha256_file(path),
        }
    return artifacts


def validate_required_artifacts(platform: str, artifacts: Dict[str, Any]) -> None:
    if platform == "macos" and not ("dmg" in artifacts or "zip" in artifacts):
        die("macos 平台至少需要 dmg 或 zip 产物")
    if platform == "windows" and not any(
            role in artifacts for role in ("setup", "portable", "shell", "shell-tree")):
        die("windows 平台至少需要 setup / portable / shell / shell-tree 之一")


def apply_release_policy(section: Dict[str, Any], args: argparse.Namespace) -> None:
    if args.notes_url:
        if not args.notes_url.startswith("https://"):
            die("notes_url 必须是 https 绝对地址")
        section["notes_url"] = args.notes_url
    rollout = int(args.rollout)
    validate_rollout_and_notes(rollout, None)
    section["rollout_percent"] = rollout
    if not args.mandatory:
        return
    if args.mandatory_reason not in MANDATORY_REASONS:
        die(f"强制更新必须给出理由之一：{MANDATORY_REASONS}")
    section["mandatory"] = True
    section["mandatory_reason"] = args.mandatory_reason
    if args.mandatory_deadline:
        section["mandatory_deadline"] = args.mandatory_deadline


def build_platform_section(args: argparse.Namespace) -> Dict[str, Any]:
    version = args.version
    if not VERSION_RE.fullmatch(version):
        die(f"版本号必须是 x.y.z：{version}")
    build = int(args.build)
    if build <= 0:
        die(f"{args.platform} 平台必须提供 --build（>0，纯数字单调递增）")
    artifacts = collect_artifacts(args, version)
    validate_required_artifacts(args.platform, artifacts)
    section: Dict[str, Any] = {
        "version": version,
        "build": build,
        "min_os": args.min_os or "",
        "artifacts": artifacts,
    }
    apply_release_policy(section, args)
    return section


def _merge_previous(args: argparse.Namespace, section: Dict[str, Any]) -> Dict[str, Any]:
    body: Dict[str, Any] = {}
    if args.prev:
        prev_path = Path(args.prev)
        if not prev_path.is_file():
            die(f"--prev 清单不存在：{prev_path}")
        body = json.loads(prev_path.read_text(encoding="utf-8"))
        if body.get("manifest_version") != SCHEMA_VERSION:
            die(f"--prev 清单不是 v2（manifest_version={body.get('manifest_version')}）")
        body.pop("signature", None)
        if body.get("product") != args.product or body.get("channel") != args.channel:
            die("--prev 清单的 product/channel 与本次参数不一致")
    else:
        body = {"manifest_version": SCHEMA_VERSION, "product": args.product,
                "channel": args.channel}
    if args.key_id:
        body["key_id"] = args.key_id
    elif "key_id" not in body:
        body["key_id"] = KEY_ID_DEFAULT
    body.setdefault("product", args.product)
    body.setdefault("channel", args.channel)
    body["updated_at"] = now_iso()
    body.setdefault("platforms", {})
    body["platforms"][args.platform] = section
    return body


def command_generate(args: argparse.Namespace) -> int:
    seed = load_private_seed(Path(args.key))
    section = build_platform_section(args)
    body = _merge_previous(args, section)
    signed = sign_manifest(body, seed)
    pub = ed25519_pubkey(seed)
    verify_manifest(signed, pub)  # 自校验：签名必须能被自己验证
    out = Path(args.out)
    _write_json(out, signed)
    print(f"清单已生成并签名：{out}")
    for role, entry in section["artifacts"].items():
        print(f"  {role:8s} {entry['url']}  {entry['size']} B  "
              f"sha256={entry['sha256'][:16]}…")
    return 0


def _verify_artifact_args(args: argparse.Namespace,
                         platforms: Dict[str, Any]) -> None:
    for item in args.artifact or []:
        role, sep, path_str = item.partition("=")
        if not sep or role not in ROLE_EXT:
            die(f"--artifact 格式应为 role=path：{item}")
        entry = None
        for section in platforms.values():
            entry = (section.get("artifacts") or {}).get(role)
            if entry:
                break
        if not entry:
            die(f"清单中没有 {role} 产物")
        path = Path(path_str)
        if not path.is_file():
            die(f"产物不存在：{path}")
        actual = sha256_file(path)
        if actual != entry.get("sha256"):
            die(f"{role} sha256 不符：清单 {entry.get('sha256')}，文件 {actual}")
        if path.stat().st_size != entry.get("size"):
            die(f"{role} size 不符：清单 {entry.get('size')}，文件 {path.stat().st_size}")
        print(f"  {role} 与本地产物一致（{path.name}）")


def _verify_downloaded_file(file_name: str, platforms: Dict[str, Any]) -> None:
    path = Path(file_name)
    if not path.is_file():
        die(f"产物不存在：{path}")
    actual = sha256_file(path)
    size = path.stat().st_size
    matched = [(name, role) for name, section in platforms.items()
               for role, entry in (section.get("artifacts") or {}).items()
               if entry.get("sha256") == actual and entry.get("size") == size]
    if not matched:
        die(f"文件未命中清单产物：{path.name} sha256={actual}")
    name, role = matched[0]
    print(f"  {name}/{role} 与下载文件一致（{path.name}）")


def command_verify(args: argparse.Namespace) -> int:
    path = Path(args.manifest)
    body = json.loads(path.read_text(encoding="utf-8"))
    if args.pub:
        pub = load_public_bytes(Path(args.pub))
    elif args.key:
        pub = ed25519_pubkey(load_private_seed(Path(args.key)))
    else:
        die("verify 需要 --pub 或 --key 之一")
    verify_manifest(body, pub)
    print(f"清单签名有效：{path}")
    print(f"  product={body.get('product')} channel={body.get('channel')} "
          f"key_id={body.get('key_id')} updated_at={body.get('updated_at')}")
    platforms = body.get("platforms") or {}
    for name, section in sorted(platforms.items()):
        arts = " ".join(f"{role}({entry.get('size')}B)"
                        for role, entry in sorted((section.get("artifacts") or {}).items()))
        print(f"  {name:8s} version={section.get('version')} "
              f"build={section.get('build')}  {arts}")
    _verify_artifact_args(args, platforms)
    if args.file:
        _verify_downloaded_file(args.file, platforms)
    return 0


def command_pubkey(args: argparse.Namespace) -> int:
    seed = load_private_seed(Path(args.key))
    print(f"公钥（raw hex，32 字节）：{ed25519_pubkey(seed).hex()}")
    if args.export:
        priv, pub = write_pem_pair(seed, Path(args.export), Path(args.key).stem)
        print(f"已导出：{priv}")
        print(f"        {pub}")
    return 0
