"""guard preflight / verify-live 命令编排。"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import List, Tuple

from .artifacts import Artifact, collect_artifacts
from .config import (
    HEADERS,
    appcast_key,
    artifact_key,
    check_channel,
    file_digests,
    manifest_key,
    manifest_v2_key,
    parse_version,
    parse_version_v2,
    product_spec,
    version_cmp,
)
from .errors import die, ok, warn
from .http import existing_artifact_ok, get_json, get_text, head
from .legacy_manifest import check_manifest, live_version
from .mac_checks import check_mac_app_zip, check_mac_embed
from .manifest_v2 import check_manifest_v2, live_version_v2, load_pub_bytes_arg
from .windows_checks import (
    check_win_build_stamp,
    check_win_embed,
    check_win_fenestra,
)


def _prepare(args: argparse.Namespace, command: str):
    check_channel(args.channel)
    base = args.base.rstrip("/")
    schema = "v2"  # v1 清单已于 2026-11-18 全量删除，强制 v2
    artifacts = collect_artifacts(
        args.product, args.kind, Path(args.file),
        Path(args.zip) if args.zip else None,
        args.name, args.zip_name, schema)
    parse = parse_version_v2 if schema == "v2" else parse_version
    version = parse(artifacts[0].name, artifacts[0].role, args.product)
    if command == "preflight" and args.version and args.version != version:
        die(f"--version {args.version} 与文件名版本 {version} 不一致")
    print(f"guard {command} · {args.product} / {args.kind} / {version}"
          + (f" · schema={schema}" if schema == "v2" else ""))
    return base, schema, artifacts, version


def _check_preflight_manifest(args: argparse.Namespace, artifacts: List[Artifact],
                              version: str, base: str, schema: str) -> None:
    if schema != "v2":
        return
    pub = load_pub_bytes_arg(args.pub_hex, args.pub)
    if args.manifest:
        path = Path(args.manifest)
        if not path.is_file():
            die(f"清单不存在：{path}")
        data = json.loads(path.read_text(encoding="utf-8"))
        check_manifest_v2(data, args.product, args.kind, artifacts, version,
                          base, args.channel, build=args.build, pub=pub,
                          allow_build_drift=args.allow_build_drift)
    elif args.kind == "win" and args.build is None:
        warn("v2 未提供 --build，跳过构建号相关检查")


def _check_live_version(args: argparse.Namespace, version: str,
                        base: str, schema: str) -> None:
    if args.offline:
        return
    if schema == "v2":
        current = live_version_v2(args.product, args.channel, base, args.kind)
        if not current:
            return
        comparison = version_cmp(version, current[0])
        if comparison < 0:
            die(f"版本回退：本地 {version} < 线上 {current[0]}")
        # build 递增校验：macOS + Windows 都必须严格递增。
        if comparison == 0 and args.build is not None and args.build <= current[1]:
            die(f"构建号回退或相等：本地 {args.build} ≤ 线上 {current[1]} "
                f"(platform={args.kind})。请跑 gen_build.py 取新 build。")
        if comparison == 0:
            warn(f"版本与线上相同（{version}），将按幂等重传校验")
        return

    current_v1 = live_version(args.product, args.channel, args.kind, base)
    if current_v1:
        comparison = version_cmp(version, current_v1)
        if comparison < 0:
            die(f"版本回退：本地 {version} < 线上 {current_v1}")
        if comparison == 0:
            warn(f"版本与线上相同（{version}），将按幂等重传校验")


def _report_local_artifacts(args: argparse.Namespace, base: str,
                            artifacts: List[Artifact]) -> None:
    for art in artifacts:
        key = artifact_key(args.product, art.name)
        want_ct, want_cc = HEADERS[art.role]
        print(f"  {art.role}: {key}  {art.size} B  "
              f"sha256={art.sha256[:16]}…  [{want_ct}, {want_cc}]")
        if not args.offline:
            existing_artifact_ok(f"{base}/{key}", art.size, file_digests(art.path)[2])


def _check_mac_preflight(args: argparse.Namespace, base: str,
                         artifacts: List[Artifact], version: str,
                         schema: str) -> None:
    if args.mac_update == "fenestra":
        if not args.zip:
            die("Fenestra 发布必须用 --zip 提供与 DMG 同源的 app zip")
        roles = {art.role for art in artifacts}
        if not {"dmg", "app-zip"}.issubset(roles):
            die("Fenestra 清单必须同时校验 dmg 与 app-zip")
    check_mac_embed(Path(args.file), args.product, args.channel, base,
                    version, schema, args.mac_update)
    if args.zip:
        check_mac_app_zip(Path(args.zip), version)


def _check_win_preflight(args: argparse.Namespace, artifacts: List[Artifact],
                         base: str, schema: str) -> None:
    zip_path = Path(args.zip) if args.zip else (
        Path(args.file) if args.file.lower().endswith(".zip") else None)
    if args.win_update == "fenestra" and not zip_path:
        die("Fenestra Windows 发布必须用 --zip 提供绿色包"
            "（setup.exe 与其同源，dll 检查以 zip 为准）")
    if zip_path:
        check_win_embed(zip_path, args.product, args.channel, base, schema)
    else:
        warn("未提供绿色包，跳过壳内嵌地址检查")
    if args.win_update == "fenestra":
        check_win_fenestra(zip_path, args.product)
    if args.build is None:
        return
    # zip 与 setup 内是同一壳：优先扫 zip，缺失时再扫 setup（可能调用 ISCC 解包）。
    zip_art = next((a for a in artifacts if a.role == "zip"), None)
    setup_art = next((a for a in artifacts if a.role == "setup"), None)
    if zip_art:
        check_win_build_stamp(zip_art.path, args.build, args.product)
        if setup_art:
            ok("setup.exe 同源于已校验的绿色包，跳过 build stamp 扫描")
    elif setup_art:
        check_win_build_stamp(setup_art.path, args.build, args.product)


def cmd_preflight(args: argparse.Namespace) -> int:
    base, schema, artifacts, version = _prepare(args, "preflight")
    _check_preflight_manifest(args, artifacts, version, base, schema)
    _check_live_version(args, version, base, schema)
    _report_local_artifacts(args, base, artifacts)
    if args.kind == "mac":
        _check_mac_preflight(args, base, artifacts, version, schema)
    else:
        _check_win_preflight(args, artifacts, base, schema)
    print("preflight 通过")
    return 0


def _verify_manifest(args: argparse.Namespace, artifacts: List[Artifact],
                     version: str, base: str, schema: str, mkey: str) -> dict:
    data = get_json(f"{base}/{mkey}", bust=True)
    if data is None:
        die(f"清单不存在：{base}/{mkey}")
    if schema == "v2":
        pub = load_pub_bytes_arg(args.pub_hex, args.pub)
        check_manifest_v2(data, args.product, args.kind, artifacts, version,
                          base, args.channel, build=args.build, pub=pub,
                          allow_build_drift=args.allow_build_drift)
    else:
        check_manifest(data, args.product, args.kind, artifacts, version,
                       base, args.channel)
    return data


def _verify_remote_artifacts(args: argparse.Namespace, base: str,
                             artifacts: List[Artifact]) -> None:
    for art in artifacts:
        url = f"{base}/{artifact_key(args.product, art.name)}"
        headers = head(url)
        if headers is None:
            die(f"安装包不存在：{url}")
        if int(headers.get("content-length", -1)) != art.size:
            die(f"{url} 大小不符：{headers.get('content-length')} != {art.size}")
        want_ct, want_cc = HEADERS[art.role]
        content_types = (want_ct,) if isinstance(want_ct, str) else want_ct
        got_ct = headers.get("content-type", "")
        if not any(got_ct.startswith(value) for value in content_types):
            die(f"{url} Content-Type={got_ct!r}，应为 {want_ct}")
        if want_cc not in headers.get("cache-control", ""):
            warn(f"{url} Cache-Control={headers.get('cache-control')!r}，"
                 f"期望含 {want_cc!r}")
        ok(f"{url}  {art.size} B  {got_ct}")


def _verify_mac_feed(args: argparse.Namespace, base: str, version: str,
                     main_artifact_name: str) -> None:
    appcast_url = f"{base}/{appcast_key(args.product, args.channel)}"
    if args.kind == "mac" and not (
            args.product == "mote" and args.mac_update == "fenestra"):
        body = get_text(appcast_url)
        if body is None:
            die(f"appcast 不存在：{appcast_url}")
        if version not in body:
            die(f"appcast 中未出现版本 {version}")
        ok(f"appcast 已包含 {version}")

    # 带 Sparkle EdDSA 旁车签名的产品由 spec 声明，避免再写死产品名。
    if product_spec(args.product).get("mac_sidecar") and args.kind == "mac":
        sig_url = f"{base}/{artifact_key(args.product, main_artifact_name)}.edSignature"
        headers = head(sig_url)
        if headers is None:
            die(f"缺少 edSignature：{sig_url}")
        ok(f"edSignature 存在（{headers.get('content-length', '?')} B）")


def _verify_manifest_headers(base: str, mkey: str) -> None:
    headers = head(f"{base}/{mkey}")
    if not headers:
        return
    if not headers.get("content-type", "").startswith("application/json"):
        warn(f"清单 Content-Type={headers.get('content-type')!r}")
    if "max-age=60" not in headers.get("cache-control", ""):
        warn(f"清单 Cache-Control={headers.get('cache-control')!r}，期望 60 秒")


def cmd_verify_live(args: argparse.Namespace) -> int:
    base, schema, artifacts, version = _prepare(args, "verify-live")
    mkey = manifest_v2_key(args.product, args.channel) if schema == "v2" \
        else manifest_key(args.product, args.channel, args.kind)
    _verify_manifest(args, artifacts, version, base, schema, mkey)
    _verify_remote_artifacts(args, base, artifacts)
    _verify_mac_feed(args, base, version, artifacts[0].name)
    _verify_manifest_headers(base, mkey)
    print("verify-live 通过")
    return 0
