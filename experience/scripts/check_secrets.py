#!/usr/bin/env python3
"""经验库脱敏扫描：命中疑似秘密时非零退出。

用法：
  python3 experience/scripts/check_secrets.py
  python3 experience/scripts/check_secrets.py --staged
  python3 experience/scripts/check_secrets.py --all [--staged]
  python3 experience/scripts/check_secrets.py 文件...

默认只扫描 experience/；--all 才扫描整个仓库（存量代码可能产生误报）。
--staged 读取 Git 暂存区内容，避免未暂存的敏感内容绕过检查。
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

SELF_PATH = Path(__file__).resolve()
EXPERIENCE_DIR = "experience"
SKIP_DIRS = {
    ".git",
    "node_modules",
    "build",
    "dist",
    "web-dist",
    "third_party",
    ".venv",
    "__pycache__",
}

RULES = [
    (
        "凭据赋值",
        re.compile(
            r"(?i)\b(?:password|passwd|token|secret|api[_-]?key)\b\s*[:=]\s*"
            r"(?!<|TODO|FIXME|example|test-only|\$\{|<)[^\s]+"
        ),
    ),
    ("私钥文件头", re.compile(r"-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----")),
    (
        "SSH/口令参数",
        re.compile(
            r"(?i)(?:sshpass\s+-p|sshpasswd|ssh_pass(?:word)?|passphrase)"
            r"\s*[:=]?\s*[^\s]+"
        ),
    ),
    (
        "疑似 Apple 专用密码",
        re.compile(r"\b[a-zA-Z]{4}-[a-zA-Z]{4}-[a-zA-Z]{4}-[a-zA-Z]{4}\b"),
    ),
    (
        "内网地址",
        re.compile(
            r"\b(?:10\.\d{1,3}\.\d{1,3}\.\d{1,3}"
            r"|192\.168\.\d{1,3}\.\d{1,3}"
            r"|172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3})\b"
        ),
    ),
    (
        "常见云密钥",
        re.compile(r"\b(?:AKIA|ASIA)[A-Z0-9]{16}\b"),
    ),
]


def repo_root() -> Path:
    result = subprocess.run(
        ["git", "rev-parse", "--show-toplevel"],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode == 0 and result.stdout.strip():
        return Path(result.stdout.strip()).resolve()
    return Path.cwd().resolve()


def is_experience(rel: str) -> bool:
    return rel == EXPERIENCE_DIR or rel.startswith(EXPERIENCE_DIR + "/")


def git_paths(root: Path, staged: bool) -> list[str]:
    if staged:
        result = subprocess.run(
            [
                "git",
                "-C",
                str(root),
                "diff",
                "--cached",
                "--name-only",
                "--diff-filter=ACM",
            ],
            capture_output=True,
            text=True,
            check=True,
        )
    else:
        result = subprocess.run(
            ["git", "-C", str(root), "ls-files", "--cached", "--others", "--exclude-standard"],
            capture_output=True,
            text=True,
            check=True,
        )
    return [line.strip() for line in result.stdout.splitlines() if line.strip()]


def staged_bytes(root: Path, rel: str) -> bytes | None:
    result = subprocess.run(
        ["git", "-C", str(root), "show", f":{rel}"],
        capture_output=True,
        check=False,
    )
    return result.stdout if result.returncode == 0 else None


def worktree_files(root: Path, all_repo: bool) -> list[Path]:
    files = []
    for rel in git_paths(root, staged=False):
        if not all_repo and not is_experience(rel):
            continue
        path = root / rel
        if any(part in SKIP_DIRS for part in Path(rel).parts):
            continue
        if path.is_file() and path.resolve() != SELF_PATH:
            files.append(path)
    return files


def scan_entry(root: Path, rel: str, raw: bytes) -> int:
    path = root / rel
    if path.resolve() == SELF_PATH or any(part in SKIP_DIRS for part in Path(rel).parts):
        return 0
    if b"\x00" in raw[:4096]:
        return 0
    text = raw.decode("utf-8", errors="ignore")
    hits = 0
    for lineno, line in enumerate(text.splitlines(), 1):
        for name, pattern in RULES:
            if not pattern.search(line):
                continue
            # 文档里的规则说明与占位示例不构成真实凭据。
            if "re.compile" in line or "凭据赋值" in line:
                continue
            hits += 1
            masked = pattern.sub("***", line.strip())[:200]
            print(f"{rel}:{lineno}: [{name}] {masked}")
    return hits


def main() -> int:
    parser = argparse.ArgumentParser(description="经验库脱敏扫描")
    parser.add_argument("paths", nargs="*", help="指定文件；缺省按 Git 文件清单扫描")
    parser.add_argument("--staged", action="store_true", help="扫描暂存区内容")
    parser.add_argument("--all", action="store_true", help="扫描整个仓库而非仅 experience/")
    args = parser.parse_args()

    root = repo_root()
    hits = 0
    scanned = 0

    if args.paths:
        for name in args.paths:
            path = Path(name)
            if not path.is_absolute():
                path = Path.cwd() / path
            path = path.resolve()
            if not path.is_file() or path == SELF_PATH:
                continue
            rel = path.relative_to(root).as_posix() if path.is_relative_to(root) else str(path)
            hits += scan_entry(root, rel, path.read_bytes())
            scanned += 1
    elif args.staged:
        for rel in git_paths(root, staged=True):
            if not args.all and not is_experience(rel):
                continue
            raw = staged_bytes(root, rel)
            if raw is None:
                continue
            hits += scan_entry(root, rel, raw)
            scanned += 1
    else:
        for path in worktree_files(root, args.all):
            rel = path.relative_to(root).as_posix()
            hits += scan_entry(root, rel, path.read_bytes())
            scanned += 1

    if hits:
        print(f"\n发现 {hits} 处疑似敏感信息，请脱敏后重试。", file=sys.stderr)
        return 1
    print(f"脱敏扫描完成：{scanned} 个文件，未发现疑似敏感信息。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
