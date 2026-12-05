"""本地产物模型、版本解析与摘要收集。"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
from typing import List, Optional

from .config import file_digests, parse_version, parse_version_v2
from .errors import die


@dataclass
class Artifact:
    role: str  # dmg / setup / zip / app-zip
    path: Path
    name: str
    size: int
    sha256: str


def _artifact_role(kind: str, file: Path) -> str:
    if kind == "mac":
        return "dmg"
    if file.suffix.lower() == ".zip":
        return "zip"
    return "setup"


def collect_artifacts(product: str, kind: str, file: Path,
                      zip_file: Optional[Path], name: Optional[str] = None,
                      zip_name: Optional[str] = None,
                      schema: str = "v1") -> List[Artifact]:
    if not file.is_file():
        die(f"文件不存在：{file}")
    role = _artifact_role(kind, file)
    pairs = [(file, role, name)]
    if zip_file:
        # --zip 在 mac 子命令里表示 Fenestra app zip；在 win 里表示绿色包。
        pairs.append((zip_file, "app-zip" if kind == "mac" else "zip", zip_name))

    artifacts: List[Artifact] = []
    versions = set()
    for path, item_role, override in pairs:
        if not path.is_file():
            die(f"文件不存在：{path}")
        display = override or path.name
        parse = parse_version_v2 if schema == "v2" else parse_version
        versions.add(parse(display, item_role, product))
        size, sha, _ = file_digests(path)
        artifacts.append(Artifact(item_role, path, display, size, sha))
    if len(versions) != 1:
        die(f"产物版本不一致：{sorted(versions)}")
    return artifacts
