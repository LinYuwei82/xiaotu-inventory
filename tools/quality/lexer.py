"""Conservative source normalizer for brace and keyword metrics.

The analyzer intentionally does not claim C++ AST accuracy. It masks comments,
strings and character literals with spaces while preserving newlines and code
punctuation, so delimiter matching and complexity counts ignore inert text.
"""

from __future__ import annotations

from dataclasses import dataclass


@dataclass
class Normalized:
    text: str
    line_starts: list[int]

    def line(self, offset: int) -> int:
        # Binary search without importing bisect in every caller.
        lo, hi = 0, len(self.line_starts)
        while lo + 1 < hi:
            mid = (lo + hi) // 2
            if self.line_starts[mid] <= offset:
                lo = mid
            else:
                hi = mid
        return lo + 1


C_STYLE = {"cpp", "objc", "js", "css"}
HASH_COMMENTED = {"python", "shell", "powershell", "cmake", "yaml", "toml"}
DOUBLE_QUOTED = {"python", "shell", "powershell", "json", "toml"}
SINGLE_QUOTED = {"python", "shell", "powershell"}


def _mask_comment(chars, source, i, n, language):
    pair = source[i:i + 2]
    if pair == "//" and language in C_STYLE:
        return _mask_until(chars, source, i, n, "\n")
    if source[i] == "#" and language in HASH_COMMENTED:
        return _mask_until(chars, source, i, n, "\n")
    if pair == "/*" and language in C_STYLE:
        return _mask_block_comment(chars, source, i, n)
    if pair == "--" and language == "sql":
        return _mask_until(chars, source, i, n, "\n")
    return None


def _string_quote(ch: str, language: str) -> str:
    if language in {"cpp", "objc", "js"} and ch in {'"', "'", "`"}:
        return ch
    if ch == '"' and language in DOUBLE_QUOTED:
        return ch
    if ch == "'" and language in SINGLE_QUOTED:
        return ch
    return ""


def normalize(source: str, language: str) -> Normalized:
    chars = list(source)
    n = len(chars)
    i = 0
    while i < n:
        comment_end = _mask_comment(chars, source, i, n, language)
        if comment_end is not None:
            i = comment_end
            continue
        quote = _string_quote(source[i], language)
        i = _mask_string(chars, source, i, n, quote) if quote else i + 1
    text = "".join(chars)
    starts = [0]
    starts.extend(i + 1 for i, ch in enumerate(text) if ch == "\n")
    return Normalized(text, starts)


def _blank(chars: list[str], start: int, end: int) -> None:
    for j in range(start, end):
        if chars[j] != "\n":
            chars[j] = " "


def _mask_until(chars, source, i, n, terminator):
    start = i
    while i < n and source[i] != terminator:
        i += 1
    _blank(chars, start, i)
    return i


def _mask_block_comment(chars, source, i, n):
    start = i
    i += 2
    while i < n and not source.startswith("*/", i):
        i += 1
    i = min(n, i + 2)
    _blank(chars, start, i)
    return i


def _mask_string(chars, source, i, n, quote):
    start = i
    triple = source.startswith(quote * 3, i)
    if triple:
        i += 3
        while i < n and not source.startswith(quote * 3, i):
            i += 1
        i = min(n, i + 3)
    else:
        i += 1
        escaped = False
        while i < n:
            ch = source[i]
            if ch == "\n" and quote != "`":
                break
            if not escaped and ch == "\\":
                escaped = True
                i += 1
                continue
            if not escaped and ch == quote:
                i += 1
                break
            escaped = False
            i += 1
    _blank(chars, start, i)
    return i


def matching_brace(text: str, open_offset: int) -> int:
    depth = 0
    for i in range(open_offset, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return -1
