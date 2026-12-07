"""Function length and cyclomatic-complexity metrics.

Python uses ast for exact boundaries. Brace languages use a deliberately
conservative definition: a candidate must have a parameter list followed by
an optional qualifier tail and a body brace, avoiding control statements.
"""

from __future__ import annotations

import ast
import re
from dataclasses import dataclass

from .lexer import matching_brace, normalize

CONTROL_WORDS = {"if", "for", "while", "switch", "catch", "return", "sizeof", "assert"}


@dataclass
class FunctionMetric:
    file: str
    name: str
    line: int
    end_line: int
    length: int
    complexity: int
    language: str
    owner: str = ""

    @property
    def key(self) -> str:
        return f"{self.file}:{self.name}"

    def as_dict(self) -> dict:
        return {
            "file": self.file, "name": self.name, "line": self.line,
            "end_line": self.end_line, "length": self.length,
            "complexity": self.complexity, "language": self.language, "owner": self.owner,
        }


def python_functions(path: str, source: str) -> list[FunctionMetric]:
    try:
        tree = ast.parse(source)
    except SyntaxError:
        return []
    lines = source.splitlines()
    result = []
    parents: dict[ast.AST, str] = {}
    for parent in ast.walk(tree):
        for child in ast.iter_child_nodes(parent):
            parents[child] = type(parent).__name__
    for node in ast.walk(tree):
        if not isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)):
            continue
        end = getattr(node, "end_lineno", node.lineno)
        complexity = 1
        for child in ast.walk(node):
            if isinstance(child, (ast.If, ast.For, ast.AsyncFor, ast.While, ast.ExceptHandler)):
                complexity += 1
            elif isinstance(child, ast.BoolOp):
                complexity += max(0, len(child.values) - 1)
            elif isinstance(child, ast.IfExp):
                complexity += 1
            elif isinstance(child, ast.match_case):
                complexity += 1
        owner = parents.get(node, "")
        result.append(FunctionMetric(path, node.name, node.lineno, end,
                                     end - node.lineno + 1, complexity,
                                     "python", owner))
    return result


def brace_functions(path: str, source: str, language: str) -> list[FunctionMetric]:
    normalized = normalize(source, language)
    text = normalized.text
    result = []
    # Find each '{' and inspect the text before it. This also finds out-of-line
    # methods and JS function expressions, while skipping ordinary blocks.
    for match in re.finditer(r"\{", text):
        opening = match.start()
        prefix_start = max(0, opening - 500)
        prefix = text[prefix_start:opening]
        candidate = _candidate(prefix)
        if candidate is None:
            continue
        name, rel_start, rel_end, owner = candidate
        params_start = prefix_start + rel_start
        params_end = prefix_start + rel_end
        before_params = text[max(0, params_start - 40):params_start].rstrip()
        arrow = text[params_end + 1:opening].find("=>") >= 0
        head = text[max(0, params_start - 80):params_start]
        assigned = re.search(r"([A-Za-z_$][\w$]*)\s*=\s*(?:async\s*)?$", head)
        if (arrow or name == "async") and assigned:
            name = assigned.group(1)
        if name in CONTROL_WORDS:
            continue
        # Require the parameter list to be the most recent significant construct.
        tail = text[params_end + 1:opening]
        if not re.fullmatch(r"[\s\w:<>,*&\[\]\(\)=noexceptconstexprconstevalvolatileoverridefinal\->]*", tail):
            continue
        end = matching_brace(text, opening)
        if end < 0:
            continue
        start_line = normalized.line(params_start)
        end_line = normalized.line(end)
        body = text[opening:end + 1]
        complexity = _complexity(body, language)
        result.append(FunctionMetric(path, name, start_line, end_line,
                                     end_line - start_line + 1, complexity,
                                     language, owner))
    # Nested lambdas are intentionally included as separate candidates; deduplicate
    # only when the same signature/body was discovered twice by adjacent braces.
    unique = {}
    for item in result:
        unique[(item.line, item.end_line, item.name)] = item
    return sorted(unique.values(), key=lambda item: item.line)


def _candidate(prefix: str):
    params_end = prefix.rfind(")")
    if params_end < 0:
        return None
    depth = 0
    params_start = -1
    for i in range(params_end, -1, -1):
        if prefix[i] == ")":
            depth += 1
        elif prefix[i] == "(":
            depth -= 1
            if depth == 0:
                params_start = i
                break
    if params_start < 1:
        return None
    before = prefix[:params_start].rstrip()
    name_match = re.search(r"([A-Za-z_$][\w$]*|operator\s*[^\s(]+)\s*(?:::<[^>]+>)?\s*=?\s*$", before)
    if not name_match:
        return None
    name = name_match.group(1).replace(" ", "")
    if name in {"if", "for", "while", "switch", "catch"}:
        return None
    owner_match = re.search(r"([A-Za-z_]\w*(?:::\w+)*)::[~\w$]+\s*$", before)
    owner = owner_match.group(1) if owner_match else ""
    return name, params_start, params_end, owner


def _complexity(body: str, language: str) -> int:
    score = 1
    patterns = [r"\bif\b", r"\bfor\b", r"\bwhile\b", r"\bcase\b", r"\bcatch\b"]
    for pattern in patterns:
        score += len(re.findall(pattern, body))
    score += body.count("&&") + body.count("||")
    if language == "objc":
        score += len(re.findall(r"\bif\s*\(", body))
    # Ternary '?' is common in Obj-C message types; count only expression-looking
    # ternaries surrounded by whitespace to limit false positives.
    score += len(re.findall(r"\s\?\s", body))
    return score


def analyze_functions(path: str, source: str, language: str) -> list[FunctionMetric]:
    if language == "python":
        return python_functions(path, source)
    if language in {"cpp", "objc", "js", "c"}:
        return brace_functions(path, source, language)
    return []
