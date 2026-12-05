"""发布门禁的异常与终端输出辅助。"""

from __future__ import annotations


class GuardError(Exception):
    pass


class ManifestError(Exception):
    pass


def die(msg: str) -> None:
    raise GuardError(msg)


def manifest_die(msg: str) -> None:
    raise ManifestError(msg)


def ok(msg: str) -> None:
    print(f"  ✓ {msg}")


def warn(msg: str) -> None:
    print(f"  ! {msg}")
