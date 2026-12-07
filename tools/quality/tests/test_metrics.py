import json
import tempfile
import unittest
from pathlib import Path

from tools.quality.check import collect, evaluate, load_baseline, main
from tools.quality.files import discover, is_excluded
from tools.quality.functions import analyze_functions


class FileLimitsTest(unittest.TestCase):
    def test_500_lines_passes_501_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "ok.cpp").write_text("// x\n" * 500)
            (root / "bad.cpp").write_text("// x\n" * 501)
            sources, _ = discover(root)
            baseline = {"files": {}}
            violations, _, _, _ = evaluate(sources, [], [], baseline, False)
            self.assertEqual([v["path"] for v in violations], ["bad.cpp"])

    def test_third_party_and_build_are_excluded(self):
        self.assertTrue(is_excluded("third_party/sqlite/sqlite3.c"))
        self.assertTrue(is_excluded("build/dev/app.js"))
        self.assertTrue(is_excluded("node_modules/x/index.js"))
        self.assertFalse(is_excluded("core/src/document.cpp"))
        self.assertFalse(is_excluded("web/app/core.js"))

    def test_explicit_changed_file_outside_baseline_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "new.py").write_text("# x\n" * 501)
            code = main(["--root", str(root), "--baseline", str(root / "baseline.json")])
            self.assertEqual(code, 1)

    def test_shrink_only_removes_stale_entries(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "small.py").write_text("print(1)\n")
            baseline_path = root / "baseline.json"
            baseline_path.write_text(json.dumps({"files": {"small.py": {}, "gone.py": {}}}))
            code = main(["--root", str(root), "--baseline", str(baseline_path),
                         "--shrink-baseline"])
            self.assertEqual(code, 0)
            self.assertEqual(load_baseline(baseline_path)["files"], {})


class FunctionMetricsTest(unittest.TestCase):
    def test_python_ast_length_and_complexity(self):
        source = "def f(xs):\n    total = 0\n    for x in xs:\n        if x and x > 1:\n            total += x\n    return total\n"
        functions = analyze_functions("a.py", source, "python")
        self.assertEqual(len(functions), 1)
        self.assertEqual(functions[0].complexity, 4)

    def test_cpp_function_and_masked_strings(self):
        source = (
            'void f() {\n'
            '  auto text = "if (x) {";\n'
            '  if (ready && enabled) {\n'
            '    work();\n'
            '  }\n'
            '}\n'
        )
        functions = analyze_functions("a.cpp", source, "cpp")
        self.assertTrue(any(f.name == "f" and f.complexity == 3 for f in functions),
                        [f.as_dict() for f in functions])

    def test_javascript_function_expression(self):
        source = "const run = (req) => {\n  if (req.ok) return 1;\n  return 0;\n};\n"
        functions = analyze_functions("a.js", source, "js")
        self.assertTrue(any(f.name == "run" for f in functions),
                        [f.as_dict() for f in functions])


class NegativeGateTest(unittest.TestCase):
    """门禁负例：新增违规必须失败，且报错能定位文件与函数。"""

    def test_function_after_long_prefix_is_detected(self):
        """函数位于文件 500 字符之后仍必须被扫描到（绝对/相对下标回归）。"""
        filler = "\n".join(f"// padding line {i}" for i in range(80))
        body = "".join(f"  work({i});\n" for i in range(79))
        source = f"{filler}\nvoid late_function() {{\n{body}}}\n"
        functions = analyze_functions("late.cpp", source, "cpp")
        late = [f for f in functions if f.name == "late_function"]
        self.assertEqual(len(late), 1, [f.as_dict() for f in functions])
        self.assertEqual(late[0].length, 81)

    def test_multiline_signature_and_arrow_detected(self):
        filler = "\n".join(f"// padding line {i}" for i in range(80))
        source = (
            f"{filler}\n"
            "const lateArrow = async (\n  first,\n  second\n) => {\n"
            "  if (first) return second;\n"
            "  return first;\n"
            "};\n"
        )
        functions = analyze_functions("a.js", source, "js")
        self.assertTrue(any(f.name == "lateArrow" for f in functions),
                        [f.as_dict() for f in functions])

    def test_81_line_function_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            body = "".join(f"  work({i});\n" for i in range(79))
            (root / "long.cpp").write_text(f"void too_long() {{\n{body}}}\n")
            code = main(["--root", str(root), "--baseline", str(root / "b.json"),
                         "--files", "long.cpp", "--enforce-functions"])
            self.assertEqual(code, 1)

    def test_cc16_function_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            body = "".join(f"  if (x > {i}) return {i};\n" for i in range(16))
            (root / "branchy.cpp").write_text(f"int branchy(int x) {{\n{body}  return 0;\n}}\n")
            code = main(["--root", str(root), "--baseline", str(root / "b.json"),
                         "--files", "branchy.cpp", "--enforce-functions"])
            self.assertEqual(code, 1)

    def test_unregistered_501_line_file_fails_without_baseline(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "new.yaml").write_text("# x\n" * 501)
            code = main(["--root", str(root), "--baseline", str(root / "b.json"),
                         "--files", "new.yaml"])
            self.assertEqual(code, 1)

    def test_clean_tree_passes_enforced_gates(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "ok.py").write_text("def f():\n    return 1\n")
            code = main(["--root", str(root), "--baseline", str(root / "b.json"),
                         "--enforce-functions", "--enforce-classes"])
            self.assertEqual(code, 0)


if __name__ == "__main__":
    unittest.main()
