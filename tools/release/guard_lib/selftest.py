"""guard 离线自检聚合入口。"""

from __future__ import annotations

from .selftest_common import basic_rules, legacy_manifests
from .selftest_v2 import run_v2_selftests
from .selftest_windows import (
    build_stamps,
    embedded_urls,
    fenestra_dll,
    v2_embedded_urls,
)


def cmd_selftest() -> int:
    n = basic_rules()
    n += legacy_manifests()
    n += embedded_urls()
    n += fenestra_dll()
    n += run_v2_selftests()
    n += v2_embedded_urls()
    n += build_stamps()
    assert n == 54, f"selftest 项数变化：{n} != 54"
    print(f"selftest 通过（{n} 项）")
    return 0
