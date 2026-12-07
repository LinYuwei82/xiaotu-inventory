#!/usr/bin/env python3
"""Enforce source-size limits with a shrink-only legacy baseline.

Examples:
  python3 tools/quality/check.py
  python3 tools/quality/check.py --json build/quality/metrics.json
  python3 tools/quality/check.py --changed --base HEAD
  python3 tools/quality/check.py --shrink-baseline
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

if __package__ in {None, ""}:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from tools.quality.classes import analyze_classes
    from tools.quality.files import discover
    from tools.quality.functions import analyze_functions
else:
    from .classes import analyze_classes
    from .files import discover
    from .functions import analyze_functions

MAX_FILE_LINES = 500
HARD_FUNCTION_LINES = 80
HARD_COMPLEXITY = 15
TARGET_FUNCTION_LINES = 60
TARGET_COMPLEXITY = 10
BASELINE_NAME = "file_baseline.json"


def git_changed(root: Path, base: str) -> list[str]:
    try:
        output = subprocess.check_output(
            ["git", "diff", "--name-only", "--diff-filter=ACM", base, "--"],
            cwd=root, text=True, stderr=subprocess.DEVNULL)
    except subprocess.CalledProcessError:
        output = subprocess.check_output(["git", "diff", "--name-only", "--cached"], cwd=root, text=True)
    return [line for line in output.splitlines() if line]


def load_baseline(path: Path) -> dict:
    if not path.exists():
        return {"files": {}}
    data = json.loads(path.read_text())
    if isinstance(data.get("files"), list):
        return {"files": {name: {} for name in data["files"]}}
    return data


def save_baseline(path: Path, baseline: dict) -> None:
    path.write_text(json.dumps(baseline, ensure_ascii=False, indent=2) + "\n")


def collect(root: Path, files: list[str] | None):
    sources, excluded = discover(root, files)
    functions = []
    classes = []
    for item in sources:
        if item.language not in {"cpp", "objc", "js", "python"}:
            continue
        try:
            source = item.absolute.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue
        functions.extend(analyze_functions(item.path, source, item.language))
        classes.extend(analyze_classes(item.path, source, item.language))
    return sources, excluded, functions, classes


def evaluate(sources, functions, classes, baseline: dict, enforce_functions: bool):
    allowed = baseline.get("files", {})
    file_violations = []
    stale = []
    for item in sources:
        if item.lines <= MAX_FILE_LINES:
            if item.path in allowed:
                stale.append(item.path)
            continue
        if item.path not in allowed:
            file_violations.append(item.as_dict())
    missing = sorted(set(allowed) - {item.path for item in sources})
    hard_functions = [f.as_dict() for f in functions
                       if f.length > HARD_FUNCTION_LINES or f.complexity > HARD_COMPLEXITY]
    gods = [c.as_dict() for c in classes if c.god_signal]
    return file_violations, hard_functions, gods, sorted(set(stale + missing))


def print_summary(sources, excluded, functions, classes, violations, hard_functions,
                  gods, stale, warnings: bool):
    print(f"扫描 {len(sources)} 个第一方文件（排除 {len(excluded)} 个依赖/构建/资源路径）")
    over = [s for s in sources if s.lines > MAX_FILE_LINES]
    print(f"超过 {MAX_FILE_LINES} 行：{len(over)}；未登记新增：{len(violations)}")
    print(f"函数：{len(functions)}；硬超阈（>{HARD_FUNCTION_LINES} 行或 CC>{HARD_COMPLEXITY}）："
          f"{len(hard_functions)}")
    print(f"类/结构：{len(classes)}；上帝类信号：{len(gods)}")
    if violations:
        print("\n新增/未登记的超长文件：")
        for item in violations:
            print(f"  {item['lines']:5d}  {item['path']}")
    if warnings:
        for item in over:
            print(f"  存量 {item.lines:5d}  {item.path}")
        for fn in hard_functions:
            print(f"  函数 {fn['file']}:{fn['line']} {fn['name']} "
                  f"({fn['length']} 行, CC {fn['complexity']})")
        for cls in gods:
            print(f"  类 {cls['file']}:{cls['line']} {cls['name']} "
                  f"({cls['lines']} 行, {cls['public_methods']} 方法, "
                  f"{cls['dependencies']} 依赖)")
        warnings_list = [f for f in functions
                         if f.length <= HARD_FUNCTION_LINES
                         and f.complexity <= HARD_COMPLEXITY
                         and (f.length > TARGET_FUNCTION_LINES
                              or f.complexity > TARGET_COMPLEXITY)]
        print(f"\n目标区间预警（{TARGET_FUNCTION_LINES + 1}–{HARD_FUNCTION_LINES} 行或 "
              f"CC {TARGET_COMPLEXITY + 1}–{HARD_COMPLEXITY}）：{len(warnings_list)}")
        for fn in sorted(warnings_list, key=lambda item: (-item.length, -item.complexity)):
            print(f"  预警 {fn.file}:{fn.line} {fn.name} "
                  f"({fn.length} 行, CC {fn.complexity})")
    if stale:
        print(f"基线可收缩条目：{len(stale)}（使用 --shrink-baseline 删除）")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=str(Path(__file__).resolve().parents[2]))
    parser.add_argument("--json", dest="json_path")
    parser.add_argument("--baseline", default=None)
    parser.add_argument("--changed", action="store_true")
    parser.add_argument("--base", default="HEAD")
    parser.add_argument("--files", nargs="*")
    parser.add_argument("--shrink-baseline", action="store_true")
    parser.add_argument("--enforce-functions", action="store_true",
                        help="fail on every hard function violation, including legacy")
    parser.add_argument("--enforce-classes", action="store_true")
    parser.add_argument("--warnings", action="store_true")
    args = parser.parse_args(argv)

    root = Path(args.root).resolve()
    baseline_path = Path(args.baseline) if args.baseline else root / "tools/quality" / BASELINE_NAME
    baseline = load_baseline(baseline_path)
    explicit = args.files
    if args.changed:
        explicit = git_changed(root, args.base)
    sources, excluded, functions, classes = collect(root, explicit)
    violations, hard_functions, gods, stale = evaluate(
        sources, functions, classes, baseline, args.enforce_functions)

    if args.shrink_baseline:
        current = {item.path: item.as_dict() for item in sources if item.lines > MAX_FILE_LINES}
        baseline["files"] = {name: meta for name, meta in baseline.get("files", {}).items()
                             if name in current}
        save_baseline(baseline_path, baseline)
        print(f"基线已收缩为 {len(baseline['files'])} 项")

    report = {
        "root": str(root), "scanned_files": len(sources), "excluded_paths": len(excluded),
        "max_file_lines": MAX_FILE_LINES, "over_limit_files": sum(s.lines > MAX_FILE_LINES for s in sources),
        "new_file_violations": violations, "hard_function_violations": hard_functions,
        "god_classes": gods, "stale_baseline": stale,
        "files": [s.as_dict() for s in sources],
        "functions": [f.as_dict() for f in functions], "classes": [c.as_dict() for c in classes],
    }
    if args.json_path:
        target = Path(args.json_path)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print_summary(sources, excluded, functions, classes, violations, hard_functions,
                  gods, stale, args.warnings)

    failed = bool(violations)
    if args.enforce_functions:
        failed = failed or bool(hard_functions)
    if args.enforce_classes:
        failed = failed or bool(gods)
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
