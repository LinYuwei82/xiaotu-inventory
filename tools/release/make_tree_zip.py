#!/usr/bin/env python3
"""把标准绿色包 zip 重排成 relayup 整树归档（根目录即安装根内容）。

标准绿色包解压后带一层 xiaotu-inventory-<版本>-win64/ 目录；relayup archive
模式要求 payload 目录本身就是安装根，所以这里去掉公共顶层目录、只保留文件条目，
并校验根目录存在要求的可执行文件。

用法：
  make_tree_zip.py --src dist/xiaotu-inventory-1.0.36-win64.zip \
      --out dist/xiaotu-shell-1.0.36-win64-tree.zip
"""

from __future__ import annotations

import argparse
import json
import sys
import zipfile
from pathlib import Path, PurePosixPath

sys.path.insert(0, str(Path(__file__).resolve().parent))


def die(message: str) -> None:
    print(f"[tree-zip] {message}", file=sys.stderr)
    raise SystemExit(1)


def _normalized(name: str) -> str:
    return name.replace("\\", "/").lstrip("/")


def _safe(relative: str) -> None:
    path = PurePosixPath(relative)
    if relative.startswith("../") or "/../" in relative or relative == "..":
        die(f"归档内包含越界路径：{relative}")
    if path.is_absolute():
        die(f"归档内包含绝对路径：{relative}")


def detect_prefix(names: list[str]) -> str:
    """所有条目都在同一个顶层目录下时返回该目录名，否则返回空串。"""
    tops = set()
    for name in names:
        parts = PurePosixPath(name).parts
        if len(parts) <= 1:
            return ""
        tops.add(parts[0])
        if len(tops) > 1:
            return ""
    return tops.pop() if len(tops) == 1 else ""


def _read_source_files(src: Path) -> dict[str, bytes]:
    if not src.is_file():
        die(f"源包不存在：{src}")
    files: dict[str, bytes] = {}
    with zipfile.ZipFile(src) as archive:
        for info in archive.infolist():
            if info.is_dir():
                continue
            name = _normalized(info.filename)
            if not name:
                continue
            _safe(name)
            if name in files:
                die(f"源包内重复条目：{name}")
            files[name] = archive.read(info)
    if not files:
        die("源包为空")
    return files


def _strip_prefix(files: dict[str, bytes], prefix: str) -> dict[str, bytes]:
    strip = prefix + "/" if prefix else ""
    tree_files: dict[str, bytes] = {}
    for name, data in files.items():
        relative = name[len(strip):] if strip and name.startswith(strip) else name
        if not relative:
            continue
        _safe(relative)
        if relative in tree_files:
            die(f"去掉顶层目录后出现重复路径：{relative}")
        tree_files[relative] = data
    return tree_files


def _check_required(tree_files: dict[str, bytes], required: list[str]) -> None:
    for item in required:
        if item not in tree_files:
            die(f"整树归档根目录缺少 {item}")


def _write_tree_zip(out: Path, tree_files: dict[str, bytes]) -> None:
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for relative in sorted(tree_files):
            archive.writestr(relative, tree_files[relative])


def build_tree_zip(src: Path, out: Path, required: list[str]) -> dict:
    files = _read_source_files(src)
    prefix = detect_prefix(list(files))
    tree_files = _strip_prefix(files, prefix)
    _check_required(tree_files, required)
    _write_tree_zip(out, tree_files)
    expanded_size = sum(len(data) for data in tree_files.values())
    return {
        "out": str(out),
        "stripped_prefix": prefix,
        "files": len(tree_files),
        "expanded_size": expanded_size,
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--src", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--require", action="append", default=None,
                        help="根目录必须存在的文件，可重复；默认 xiaotu-shell.exe")
    args = parser.parse_args()
    required = args.require if args.require else ["xiaotu-shell.exe"]
    summary = build_tree_zip(Path(args.src), Path(args.out), required)
    print("[tree-zip] " + json.dumps(summary, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
