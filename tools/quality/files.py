"""First-party source discovery and physical line counting."""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path, PurePosixPath

LANGUAGE_BY_SUFFIX = {
    ".c": "c", ".cc": "cpp", ".cpp": "cpp", ".cxx": "cpp", ".h": "cpp",
    ".hh": "cpp", ".hpp": "cpp", ".hxx": "cpp", ".m": "objc", ".mm": "objc",
    ".js": "js", ".mjs": "js", ".cjs": "js", ".ts": "js", ".css": "css",
    ".sql": "sql", ".py": "python", ".sh": "shell", ".bash": "shell",
    ".ps1": "powershell", ".cmake": "cmake", ".j2": "jinja", ".jinja": "jinja",
    ".jinja2": "jinja", ".toml": "toml", ".json": "json", ".yml": "yaml",
    ".yaml": "yaml", ".iss": "ini",
}

EXCLUDED_DIRS = {
    ".git", ".hg", ".svn", ".trae", ".vscode", ".idea", "node_modules",
    "third_party", "build", "build-dev", "dist", "out", "__pycache__",
    ".venv", "venv", ".pytest_cache", ".mypy_cache", ".ccache",
    "site",  # generated download-site assets, not application source
}
EXCLUDED_FILES = {
    "package-lock.json", "compile_commands.json", "update_compare_vectors.json",
    "vcpkg.json", "vcpkg-configuration.json",
}
EXCLUDED_PREFIXES = ("build/", "build-", ".git/", "third_party/")


@dataclass(frozen=True)
class SourceFile:
    path: str
    absolute: Path
    lines: int
    language: str

    def as_dict(self) -> dict:
        return {"path": self.path, "lines": self.lines, "language": self.language}


def is_cmake_lists(path: Path) -> bool:
    return path.name == "CMakeLists.txt"


def is_excluded(rel: str) -> bool:
    posix = PurePosixPath(rel).as_posix()
    if any(posix.startswith(prefix) for prefix in EXCLUDED_PREFIXES):
        return True
    parts = posix.split("/")
    if any(part in EXCLUDED_DIRS for part in parts):
        return True
    if posix.rsplit("/", 1)[-1] in EXCLUDED_FILES:
        return True
    return False


def language_for(path: Path) -> str | None:
    if is_cmake_lists(path):
        return "cmake"
    return LANGUAGE_BY_SUFFIX.get(path.suffix.lower())


def count_lines(path: Path) -> int:
    data = path.read_bytes()
    if not data:
        return 0
    # Physical lines: every newline starts a new line; a final unterminated line counts.
    return data.count(b"\n") + (0 if data.endswith(b"\n") else 1)


def discover(root: Path, explicit_files: list[str] | None = None) -> tuple[list[SourceFile], list[str]]:
    root = root.resolve()
    scanned: list[SourceFile] = []
    excluded: list[str] = []
    if explicit_files:
        candidates = [root / name for name in explicit_files]
    else:
        candidates = [p for p in root.rglob("*") if p.is_file()]
    for absolute in candidates:
        if not absolute.is_file():
            continue
        try:
            rel = absolute.resolve().relative_to(root).as_posix()
        except ValueError:
            rel = absolute.as_posix()
        if is_excluded(rel):
            excluded.append(rel)
            continue
        language = language_for(absolute)
        if language is None:
            continue
        try:
            lines = count_lines(absolute)
        except OSError:
            continue
        scanned.append(SourceFile(rel, absolute, lines, language))
    scanned.sort(key=lambda item: item.path)
    return scanned, sorted(set(excluded))
