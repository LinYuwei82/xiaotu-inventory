"""Windows 绿色包、Fenestra DLL 与 EXE 构建号二次校验。"""

from __future__ import annotations

import re
import shutil
import subprocess
import tempfile
import zipfile
from pathlib import Path
from typing import Optional

from .config import manifest_key, manifest_v2_key, product_spec
from .errors import GuardError, die, ok, warn

_BUILD_STAMP_PREFIX = {
    "mote": b"MOTE_BUILD=",
    "xiaotu": b"XIAOTU_BUILD=",
    "devcard": b"DEVCARD_BUILD=",
}
_RELEASE_DIR = Path(__file__).resolve().parents[1]


def check_win_embed(zip_path: Path, product: str, channel: str, base: str,
                    schema: str) -> None:
    spec = product_spec(product)
    exe_name = spec["win_embed_exe"].lower()
    if schema == "v2":
        urls = [f"{base}/{manifest_v2_key(product, channel)}"]
        # 小兔桌面壳使用独立的壳清单（relayup file 模式），不再内嵌合并清单。
        if product == "xiaotu":
            urls.append(f"{base}/{product}/updates/{channel}/shell/manifest.json")
    else:
        urls = [f"{base}/{manifest_key(product, channel, 'win')}"]
    # Qt/原生 Windows 程序常用宽字符（UTF-16LE）存 URL，其他用 UTF-8/ASCII。
    needles = tuple(u.encode() for u in urls) + tuple(
        u.encode("utf-16-le") for u in urls)
    with zipfile.ZipFile(zip_path) as archive:
        names = [name for name in archive.namelist()
                 if name.replace("\\", "/").lower().endswith("/" + exe_name)
                 or name.lower().endswith(exe_name)]
        if not names:
            die(f"绿色包内没有 {spec['win_embed_exe']}")
        if not any(any(needle in archive.read(name) for needle in needles)
                   for name in names):
            die(f"绿色包内 {spec['win_embed_exe']} 未包含清单地址：\n    "
                + "\n    或 ".join(urls)
                + "\n    这是旧构建产物，请用当前源码重建后再打包")
    ok(f"绿色包内嵌地址正确（{' 或 '.join(urls)}）")


def check_win_fenestra(zip_path: Path, product: str) -> None:
    """Fenestra Windows 壳动态链接 WebView2Loader，DLL 必须与 EXE 同层。"""
    if product != "mote":
        die("--win-update fenestra 目前仅支持 mote（小兔/DevCard 无 Fenestra Windows 壳）")
    exe_name = product_spec(product)["win_embed_exe"].lower()
    with zipfile.ZipFile(zip_path) as archive:
        names = [name.replace("\\", "/") for name in archive.namelist()]
        exe_dirs = {str(Path(name).parent) for name in names
                    if Path(name).name.lower() == exe_name}
        if not exe_dirs:
            die(f"Fenestra 绿色包内没有 {exe_name}")
        dll_dirs = {str(Path(name).parent) for name in names
                    if Path(name).name.lower() == "webview2loader.dll"}
        missing = sorted(exe_dirs - dll_dirs)
        if missing:
            die("Fenestra 绿色包缺与壳 EXE 同层的 WebView2Loader.dll：\n    "
                + "\n    ".join(missing)
                + "\n    Fenestra 走动态 loader（fns_copy_webview2_loader），"
                  "旧壳才是静态链接；请用 Fenestra 目标重新打包")
    ok("Fenestra 绿色包含与壳 EXE 同层的 WebView2Loader.dll")


def _extract_build_from_bytes(data: bytes, product: str) -> Optional[str]:
    """在二进制数据里搜 ``<PREFIX><digits>``，返回数字部分。"""
    prefix = _BUILD_STAMP_PREFIX.get(product)
    if not prefix:
        return None
    match = re.search(re.escape(prefix) + rb"(\d+)", data)
    if match:
        return match.group(1).decode("ascii")
    utf16_prefix = prefix.decode("ascii").encode("utf-16-le")
    match = re.search(re.escape(utf16_prefix) + rb"(\d\x00)+", data)
    if match:
        raw = match.group(0)[len(utf16_prefix):]
        return bytes(b for i, b in enumerate(raw)
                     if i % 2 == 0 and b != 0).decode("ascii")
    return None


def _read_exe_bytes(artifact_path: Path, win_exe_name: str) -> bytes:
    """从绿色包 zip、普通 EXE 或 ISCC 安装包提取壳 EXE 字节。"""
    if artifact_path.suffix.lower() == ".zip":
        with zipfile.ZipFile(str(artifact_path)) as archive:
            names = [name for name in archive.namelist()
                     if name.replace("\\", "/").lower().endswith("/" + win_exe_name)
                     or name.lower().endswith(win_exe_name)]
            if not names:
                raise GuardError(f"zip 内没有 {win_exe_name}")
            return archive.read(names[0])
    if artifact_path.suffix.lower() == ".exe":
        data_head = artifact_path.read_bytes()
        if b"Inno Setup" in data_head or b"IS7" in data_head:
            return _extract_shell_from_iscc_with_innounp(artifact_path, win_exe_name)
        return data_head
    return artifact_path.read_bytes()


def _find_innounp() -> Optional[str]:
    """找 innounp.exe：PATH → ~/.local-bin → guard.py 同目录 → ISCC 目录。"""
    found = shutil.which("innounp")
    if found:
        return found
    candidates = [
        Path.home() / ".local-bin" / "innounp.exe",
        _RELEASE_DIR / "innounp.exe",
        Path("C:/Program Files (x86)/Inno Setup 6/innounp.exe"),
        Path("C:/Program Files/Inno Setup 6/innounp.exe"),
    ]
    for candidate in candidates:
        if candidate.is_file():
            return str(candidate)
    return None


def _extract_shell_from_iscc_with_innounp(setup_path: Path,
                                          win_exe_name: str) -> bytes:
    """用 innounp 解包 Inno Setup 安装包并按文件名查找壳 EXE。"""
    innounp = _find_innounp()
    if not innounp:
        raise GuardError(
            "setup.exe 是 Inno Setup 安装包，需要 innounp 解包工具。\n"
            "下载：https://innounp.sourceforge.net（原 v0.50 支持 ISCC ≤ 6.1）\n"
            "或 v2 fork：https://github.com/jrathlev/InnoUnpacker-Windows-GUI"
            "（支持 ISCC 6.7）\n"
            "放到 PATH / ~/.local-bin / guard.py 同目录均可。")

    tmp = Path(tempfile.mkdtemp(prefix="guard_iscc_"))
    try:
        result = subprocess.run(
            [innounp, "-x", "-y", f"-d{tmp}", str(setup_path)],
            capture_output=True, timeout=60)
        if result.returncode != 0:
            raise GuardError(
                f"innounp 解包失败（exit={result.returncode}）："
                f"{result.stderr.decode('utf-8', errors='replace')[:200]}")
        candidates = list(tmp.rglob(win_exe_name))
        if not candidates:
            files = "\n".join(str(p.relative_to(tmp))
                              for p in tmp.rglob("*") if p.is_file())[:500]
            raise GuardError(f"innounp 解包后没找到 {win_exe_name}。解包内容：\n{files}")
        return candidates[0].read_bytes()
    finally:
        try:
            shutil.rmtree(tmp, ignore_errors=True)
        except Exception:
            pass


def check_win_build_stamp(artifact_path: Path, expected_build: Optional[int],
                          product: str) -> None:
    """从 zip 或 setup.exe 读取编译构建号，并与 --build 比对。"""
    if expected_build is None:
        warn("未提供 --build，跳过 EXE 内构建号校验")
        return
    prefix = _BUILD_STAMP_PREFIX.get(product)
    if not prefix:
        return

    spec = product_spec(product)
    win_exe_name = spec["win_embed_exe"].lower()
    try:
        exe_data = _read_exe_bytes(artifact_path, win_exe_name)
    except (zipfile.BadZipFile, GuardError) as exc:
        warn(f"无法从 {artifact_path.name} 提取 {win_exe_name}：{exc}，跳过 build 校验")
        return

    found = _extract_build_from_bytes(exe_data, product)
    if found is None:
        prefix_name = prefix.decode() if prefix else product + "_BUILD="
        warn(f"二进制内未找到 {prefix_name}<digits> 标记，跳过 build 二次校验"
             "（可能是旧构建产物或未启用 BUILD_STR）")
        return

    found_int = int(found)
    if found_int != expected_build:
        die(f"EXE 内构建号 {found_int} 与 --build {expected_build} 不一致！\n"
            "    清单 build 大于编译值会让客户端反复提示同一版本"
            "（2026-11-19 mote 1.0.4 即因此重发）")
    ok(f"EXE 内构建号与参数一致：{found_int}")
