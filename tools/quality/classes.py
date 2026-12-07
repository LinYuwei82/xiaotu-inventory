"""Lightweight class/struct size and public-method metrics."""

from __future__ import annotations

import re
from dataclasses import dataclass

from .lexer import matching_brace, normalize


@dataclass
class ClassMetric:
    file: str
    name: str
    line: int
    end_line: int
    lines: int
    public_methods: int
    dependencies: int
    generated: bool

    @property
    def god_signal(self) -> bool:
        if self.generated:
            return False
        return self.lines >= 300 or self.public_methods >= 15 or self.dependencies >= 12

    def as_dict(self) -> dict:
        return {
            "file": self.file, "name": self.name, "line": self.line,
            "end_line": self.end_line, "lines": self.lines,
            "public_methods": self.public_methods, "dependencies": self.dependencies,
            "generated": self.generated, "god_signal": self.god_signal,
        }


def analyze_classes(path: str, source: str, language: str) -> list[ClassMetric]:
    if language not in {"cpp", "objc", "js"}:
        return []
    normalized = normalize(source, language)
    text = normalized.text
    results = []
    pattern = re.compile(r"\b(class|struct)\s+([A-Za-z_]\w*)")
    for match in pattern.finditer(text):
        # Skip forward declarations and template parameter clutter.
        opening = text.find("{", match.end())
        if opening < 0 or opening - match.end() > 300:
            continue
        semicolon = text.find(";", match.end(), opening)
        if semicolon >= 0:
            continue
        end = matching_brace(text, opening)
        if end < 0:
            continue
        body = text[opening + 1:end]
        start_line = normalized.line(match.start())
        end_line = normalized.line(end)
        methods = _public_method_count(body)
        dependencies = _dependency_count(body)
        generated = "/gen/" in path or path.startswith("web/gen/")
        results.append(ClassMetric(path, match.group(2), start_line, end_line,
                                   end_line - start_line + 1, methods,
                                   dependencies, generated))
    return results


def _public_method_count(body: str) -> int:
    # Before the first explicit private/protected label, class members are private;
    # structs default public. Count declarations that look like methods.
    public_body = body
    private = re.search(r"\b(private|protected)\s*:", body)
    if private:
        public_body = body[:private.start()]
    # If there is a public: label, count all public sections.
    sections = re.split(r"\b(public|private|protected)\s*:", body)
    if len(sections) > 1:
        chunks = []
        visibility = "private"
        for section in sections:
            if section in {"public", "private", "protected"}:
                visibility = section
            elif visibility == "public":
                chunks.append(section)
        public_body = "\n".join(chunks)
    declarations = re.findall(
        r"(?:^|[;\n])\s*(?:[\w:<>,*&\[\]]+\s+)+([~A-Za-z_]\w*)\s*\([^;{}]*\)\s*(?:const\s*)?(?:noexcept\s*)?;",
        public_body)
    return len(set(declarations))


def _dependency_count(body: str) -> int:
    # Constructor parameters plus member references injected as dependencies.
    ctor_params = 0
    ctor = re.search(r"\b[A-Z][A-Za-z0-9_]*\s*\(([^;{}]*)\)\s*;", body)
    if ctor:
        params = [p for p in ctor.group(1).split(",") if p.strip()]
        ctor_params = len(params)
    initializers = len(re.findall(r"\b[A-Za-z_]\w*_\s*[({]", body))
    return max(ctor_params, min(initializers, 20))
