#!/usr/bin/env python3
"""发布 tag 与构建号：`<project>-v<semver>+<build>`（三仓库同一份脚本）。

约定（2026-12-01 起）：
- 正式发布只从 annotated tag `<project>-v<semver>+<build>` 触发；
- 版本号只读**本项目根目录**的 `VERSION.txt`，构建号只读**本项目根目录**的
  `BUILD.txt`（下一次要发布的构建号），禁止跨项目回退、禁止读全局或缓存位置；
- tag 里的 semver 必须等于 `VERSION.txt`，build 必须等于 `BUILD.txt` 且大于本项目
  已发布的最大 build；tag 不可删除重打；
- 三个项目各用各的 BUILD.txt，计数互不影响。

用法：
  python3 tools/release/release_tag.py create --dry-run
  python3 tools/release/release_tag.py create --push
  python3 tools/release/release_tag.py parse --tag mote-v1.0.39+36 --emit sh
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

# 新格式带项目前缀；不带前缀的 vX.Y.Z+N 是 2026-12-01 之前的遗留 tag，parse 仍兼容
TAG_RE = re.compile(
    r"^(?:(?P<product>[a-z0-9][a-z0-9-]*)-)?v(?P<version>\d+\.\d+\.\d+)\+(?P<build>\d{1,6})$")
MAX_BUILD = 999999
VERSION_FILE = "VERSION.txt"
BUILD_FILE = "BUILD.txt"

# 仓库目录名 / 远端地址 → 项目名。只用于确认“我在哪个项目里”，不参与版本读取。
PRODUCT_BY_DIR = {
    "mote": "mote",
    "mote-md": "mote",
    "xiaotu-inventory": "xiaotu",
    "dev_card_cpp": "devcard",
}


def repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def detect_product(root: Path) -> str:
    name = root.name.lower()
    if name in PRODUCT_BY_DIR:
        return PRODUCT_BY_DIR[name]
    result = subprocess.run(
        ["git", "-C", str(root), "config", "--get", "remote.origin.url"],
        capture_output=True, text=True, check=False)
    url = result.stdout.strip().lower()
    for key, product in PRODUCT_BY_DIR.items():
        if key in url:
            return product
    raise ValueError(f"无法识别项目名：{root}（目录名和 origin 远端都不在已知产品映射中）")


def read_source(root: Path, filename: str) -> tuple[Path, str]:
    """读取项目根目录内的文件；解析真实路径并断言仍在项目根内。"""
    root = root.resolve()
    path = (root / filename).resolve()
    if path != root and root not in path.parents:
        raise ValueError(f"{filename} 解析后落在项目根之外：{path}（项目根 {root}）")
    if not path.is_file():
        raise ValueError(f"找不到 {filename}：{path}")
    return path, path.read_text(encoding="utf-8").strip()


def read_build(root: Path) -> tuple[Path, int]:
    path, raw = read_source(root, BUILD_FILE)
    if not raw.isdigit():
        raise ValueError(f"BUILD.txt 必须是纯数字：{raw!r}（{path}）")
    build = int(raw)
    if build < 1 or build > MAX_BUILD:
        raise ValueError(f"BUILD.txt 超出范围 1..{MAX_BUILD}：{build}（{path}）")
    return path, build


def parse_tag(tag: str) -> tuple[str, str, int]:
    match = TAG_RE.match(tag)
    if not match:
        raise ValueError(f"tag 不符合 <project>-v<semver>+<build>：{tag}"
                         "（示例 mote-v1.0.39+36）")
    version, build = match.group("version"), int(match.group("build"))
    if build < 1:
        raise ValueError(f"构建号必须从 1 开始：{tag}")
    return match.group("product") or "", version, build


def existing_builds(root: Path, product: str = "") -> list[int]:
    """本项目已发布 tag 的 build 列表（含遗留无前缀 tag）。"""
    result = subprocess.run(["git", "-C", str(root), "tag", "-l"],
                            capture_output=True, text=True, check=False)
    builds: list[int] = []
    for line in result.stdout.splitlines():
        tag = line.strip()
        try:
            tag_product, _, build = parse_tag(tag)
        except ValueError:
            continue
        if tag_product and product and tag_product != product:
            continue
        builds.append(build)
    return builds


def print_sources(product: str, version_path: Path, version: str,
                  build_path: Path | None = None, build: int | None = None) -> None:
    print(f"项目：{product}")
    print(f"版本来源：{version_path} = {version}")
    if build_path is not None and build is not None:
        print(f"构建来源：{build_path} = {build}")


def cmd_parse(args: argparse.Namespace) -> int:
    root = Path(args.repo_root).resolve()
    try:
        product = detect_product(root)
        tag_product, version, build = parse_tag(args.tag)
        if tag_product and tag_product != product:
            raise ValueError(
                f"tag 项目前缀 {tag_product!r} 与当前项目 {product!r} 不一致"
                f"（{root}）")
        version_path, local_version = read_source(root, args.version_file or VERSION_FILE)
        if args.version:
            local_version = args.version
        if version != local_version:
            raise ValueError(f"tag 版本 {version} 与 {version_path} {local_version} 不一致")
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if args.ensure_latest:
        other = [b for b in existing_builds(root, product) if b != build]
        max_other = max(other, default=0)
        if build <= max_other:
            print(f"error: 构建号未递增：{build} <= 本项目已发布最大值 {max_other}"
                  "（tag 不可删除重打，请先递增 BUILD.txt）", file=sys.stderr)
            return 2

    if not args.quiet:
        print_sources(product, version_path, version)
    if args.emit == "sh":
        print(f"VERSION={version}")
        print(f"RELEASE_SEQ={build}")
        print(f"BUILD={build}")
        print(f"PRODUCT={product}")
    else:
        print(f"product={product} version={version} build={build}")
    return 0


def cmd_create(args: argparse.Namespace) -> int:
    root = Path(args.repo_root).resolve()
    try:
        product = detect_product(root)
        version_path, version = read_source(root, VERSION_FILE)
        if args.version:
            version = args.version
        build_path, build = read_build(root)
        if not re.match(r"^\d+\.\d+\.\d+$", version):
            raise ValueError(f"VERSION.txt 不是 x.y.z：{version}（{version_path}）")
        max_other = max(existing_builds(root, product), default=0)
        if build <= max_other:
            raise ValueError(
                f"BUILD.txt 的构建号 {build} 未大于本项目已发布最大值 {max_other}"
                f"（{build_path}）；请先递增 BUILD.txt")
        tag = f"{product}-v{version}+{build}"
        exists = subprocess.run(
            ["git", "-C", str(root), "rev-parse", "-q", "--verify", f"refs/tags/{tag}"],
            capture_output=True, text=True, check=False)
        if exists.returncode == 0:
            raise ValueError(f"tag 已存在（构建号已消耗）：{tag}")
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    print_sources(product, version_path, version, build_path, build)
    print(f"tag={tag} build={build}")
    if args.dry_run:
        print("（--dry-run：未创建）")
        return 0

    message = f"发布 {tag}（build {build}）"
    result = subprocess.run(["git", "-C", str(root), "tag", "-a", tag, "-m", message],
                            capture_output=True, text=True, check=False)
    if result.returncode != 0:
        print(f"error: git tag 失败：{result.stderr.strip()}", file=sys.stderr)
        return 2
    print(f"已创建 {tag}")
    if args.push:
        pushed = subprocess.run(["git", "-C", str(root), "push", "origin", tag],
                                capture_output=True, text=True, check=False)
        if pushed.returncode != 0:
            print(f"error: 推送 tag 失败：{pushed.stderr.strip()}", file=sys.stderr)
            return 2
        print(f"已推送 {tag} → origin（CI 将自动发布）")
    else:
        print(f"下一步：git push origin {tag}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    p_parse = sub.add_parser("parse", help="从 tag 解析版本与构建号（CI 用）")
    p_parse.add_argument("--tag", required=True)
    p_parse.add_argument("--version", default="", help="覆盖 VERSION.txt（仅测试/兼容用）")
    p_parse.add_argument("--version-file", default=VERSION_FILE,
                         help="版本文件名（相对项目根，默认 VERSION.txt）")
    p_parse.add_argument("--repo-root", default=str(repo_root()))
    p_parse.add_argument("--ensure-latest", action="store_true",
                         help="要求构建号大于本项目其它发布 tag（CI 使用）")
    p_parse.add_argument("--quiet", action="store_true", help="不打印来源信息")
    p_parse.add_argument("--emit", choices=["text", "sh"], default="text")
    p_parse.set_defaults(func=cmd_parse)

    p_create = sub.add_parser("create", help="按 VERSION.txt / BUILD.txt 创建发布 tag")
    p_create.add_argument("--version", default="", help="覆盖 VERSION.txt（仅测试/兼容用）")
    p_create.add_argument("--repo-root", default=str(repo_root()))
    p_create.add_argument("--dry-run", action="store_true")
    p_create.add_argument("--push", action="store_true", help="创建后推送到 origin")
    p_create.set_defaults(func=cmd_create)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
