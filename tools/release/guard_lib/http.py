"""公开 HTTP 读取与不可变产物的幂等检查。"""

from __future__ import annotations

import json
import time
import urllib.error
import urllib.request
from typing import Dict, Optional

from .config import GUARD_VERSION
from .errors import GuardError, die


def _request(url: str, method: str = "GET", timeout: int = 20):
    req = urllib.request.Request(
        url, method=method,
        headers={"User-Agent": f"release-guard/{GUARD_VERSION}"},
    )
    try:
        return urllib.request.urlopen(req, timeout=timeout)
    except urllib.error.HTTPError as exc:
        if exc.code == 404:
            return None
        raise GuardError(f"{method} {url} → HTTP {exc.code}") from exc
    except urllib.error.URLError as exc:
        raise GuardError(f"{method} {url} 失败：{exc.reason}") from exc


def head(url: str) -> Optional[Dict[str, str]]:
    response = _request(url, "HEAD")
    if response is None:
        return None
    with response:
        return {k.lower(): v for k, v in response.headers.items()}


def get_json(url: str, bust: bool = False) -> Optional[dict]:
    if bust:
        url = f"{url}{'&' if '?' in url else '?'}guard={int(time.time() * 1000)}"
    response = _request(url)
    if response is None:
        return None
    with response:
        raw = response.read()
    try:
        return json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise GuardError(f"{url} 不是合法 JSON：{exc}") from exc


def get_text(url: str) -> Optional[str]:
    response = _request(url)
    if response is None:
        return None
    with response:
        return response.read().decode("utf-8", "replace")


def existing_artifact_ok(url: str, size: int, md5: str) -> None:
    """同名键已存在时，只允许内容完全相同（幂等重传）。"""
    headers = head(url)
    if headers is None:
        return
    remote_size = int(headers.get("content-length", -1))
    if remote_size != size:
        die(f"目标已存在且大小不同（远端 {remote_size}，本地 {size}）：{url}\n"
            "    安装包是 immutable，请升版本号，不要覆盖同名文件")
    etag = headers.get("etag", "").strip('"')
    if etag and "-" not in etag and etag.lower() != md5:
        die(f"目标已存在且内容不同（ETag {etag}）：{url}\n"
            "    安装包是 immutable，请升版本号，不要覆盖同名文件")
