"""
程序名：test_pl0ref.py
所属模块：正确性验证——参考解释器（C 负责）
功能：参考解释器的单元测试。每个测试写一小段 PL/0 程序，检查输出、编译错误编号或运行时错误，
      覆盖 32 位回绕、向零截断的除法、静态链、值参求值顺序、输入格式和各个错误编号。
对应课件：无（验证工具）
主要内容：Base            三个检查函数：run_ok、compile_error、runtime_error
          ArithmeticTest  运算和条件
          ProcedureTest   过程调用、递归、静态链
          InputOutputTest read 和 write
          DiagnosticTest  词法、语法、语义错误和警告
输入：无
输出：unittest 的测试结果
作者：刘通良（C）    日期：2026-12-14

运行方法（在仓库根目录）：python -m unittest discover -s oracle/tests -t .
"""

import unittest

from oracle.pl0ref import run_source

INT_MIN = -(2**31)
INT_MAX = 2**31 - 1


def body(statements, decls="var x, y"):
    """把几条语句包成一个完整的程序，默认声明变量 x、y。"""
    return f"program t;\n{decls}\nbegin\n{statements}\nend"


class Base(unittest.TestCase):
    def run_ok(self, source, input_text=""):
        """程序必须编译通过、正常结束，返回输出。"""
        r = run_source(source, input_text)
        self.assertTrue(r.compiled, [str(d) for d in r.diags])
        self.assertIsNone(r.fault, str(r.fault))
        return r.output

    def compile_error(self, source, code):
        """程序必须编译不通过，并且报了错误 code。"""
        r = run_source(source)
        self.assertFalse(r.compiled)
        self.assertIn(code, r.codes, [str(d) for d in r.diags])

    def runtime_error(self, source, input_text="", text=""):
        """程序必须编译通过、运行时出错（E5000，内容含 text），返回出错前的输出。"""
        r = run_source(source, input_text)
        self.assertTrue(r.compiled, [str(d) for d in r.diags])
        self.assertIsNotNone(r.fault)
        self.assertEqual(r.fault.code, 5000)
        self.assertIn(text, r.fault.message)
        self.assertEqual(r.exit_code, 1)
        return r.output


class ArithmeticTest(Base):
    def test_precedence_and_unary_sign(self):
        self.assertEqual(self.run_ok(body("write(1 + 2 * 3, (1 + 2) * 3, -2 * 3, -2 - 3, +4)")),
                         [7, 9, -6, -5, 4])

    def test_left_associative(self):
        self.assertEqual(self.run_ok(body("write(10 - 3 - 2, 100 / 10 / 5)")), [5, 2])

    def test_32bit_wraparound(self):
        out = self.run_ok(body(
            "x := 2147483647; write(x + 1);"
            "x := 0 - 2147483647 - 1; write(x - 1, -x, x / (0 - 1), x * 2);"
            "write(65536 * 65536)"))
        self.assertEqual(out, [INT_MIN, INT_MAX, INT_MIN, INT_MIN, 0, 0])

    def test_division_truncates_toward_zero(self):
        self.assertEqual(self.run_ok(body("write(7 / 2, -7 / 2, 7 / (0 - 2), -7 / (0 - 2))")),
                         [3, -3, -3, 3])

    def test_division_by_zero_keeps_earlier_output(self):
        out = self.runtime_error(body("write(1); x := 0; write(5 / x); write(2)"), text="除数为零")
        self.assertEqual(out, [1])
        r = run_source(body("write(1);\nx := 0;\nwrite(5 / x)"))
        self.assertEqual(r.fault.line, 6)

    def test_odd_and_relations(self):
        src = body("x := 0 - 3;"
                   "if odd x then write(1) else write(0);"
                   "if odd 4 then write(1) else write(0);"
                   "if x <> 3 then write(1); if x <= -3 then write(2); if x >= -3 then write(3);"
                   "if x < 0 then write(4); if x > 0 then write(5) else write(6); if x = -3 then write(7)")
        self.assertEqual(self.run_ok(src), [1, 0, 1, 2, 3, 4, 6, 7])

    def test_dangling_else_binds_nearest_then(self):
        src = body("x := 1; y := 0; if x = 1 then if y = 1 then write(1) else write(2)")
        self.assertEqual(self.run_ok(src), [2])

    def test_constants(self):
        self.assertEqual(self.run_ok(body("write(k * 2)", "const k := 21, z := 0")), [42])


class ProcedureTest(Base):
    def test_recursive_factorial(self):
        src = ("program demo;\nconst max := 10\nvar n, r\n"
               "procedure fact(k);\n  begin\n    if k <= 1 then r := 1\n"
               "    else begin call fact(k - 1); r := r * k end\n  end\n"
               "begin\n  read(n);\n  if n > max then write(0) else begin call fact(n); write(r) end\nend")
        for given, expected in (("3", 6), ("0", 1), ("1", 1), ("10", 3628800), ("11", 0)):
            self.assertEqual(self.run_ok(src, given), [expected])

    def test_deep_recursion(self):
        src = ("program deep;\nvar s\nprocedure sum(n);\n"
               "begin if n > 0 then begin s := s + n; call sum(n - 1) end end\n"
               "begin s := 0; call sum(5000); write(s) end")
        self.assertEqual(self.run_ok(src), [5000 * 5001 // 2])

    def test_static_link_reaches_enclosing_locals(self):
        src = ("program nest;\nvar g\n"
               "procedure outer(a);\n  var x\n"
               "  procedure inner(b);\n    begin x := x + b; g := g + a end\n"
               "  begin x := 10; call inner(5); call inner(1); write(x) end\n"
               "begin g := 0; call outer(7); write(g) end")
        self.assertEqual(self.run_ok(src), [16, 14])

    def test_recursion_uses_fresh_frames_and_static_link_of_declaration(self):
        # inner 通过静态链改的是“定义它的那一次 outer 调用”的 x，而不是最新一次调用的 x
        src = ("program frames;\n"
               "procedure outer(n);\n  var x\n"
               "  procedure inner();\n    begin x := x + 100 end\n"
               "  begin x := n; if n > 0 then call outer(n - 1); call inner; write(x) end\n"
               "begin call outer(2) end")
        self.assertEqual(self.run_ok(src), [100, 101, 102])

    def test_locals_are_zeroed_on_every_entry(self):
        src = ("program zero;\nprocedure p();\n  var c\n  begin c := c + 1; write(c) end\n"
               "begin call p; call p; call p end")
        self.assertEqual(self.run_ok(src), [1, 1, 1])

    def test_value_parameters_left_to_right(self):
        src = ("program args;\nvar x\nprocedure p(a, b);\n  begin a := a * 10; write(a, b) end\n"
               "begin x := 3; call p(x, x + 1); write(x) end")
        self.assertEqual(self.run_ok(src), [30, 4, 3])
        src = ("program order;\nvar x\nprocedure p(a, b);\n  begin write(a, b) end\n"
               "begin x := 0; call p(1 / x, 2) end")
        self.runtime_error(src, text="除数为零")

    def test_sibling_procedures_with_same_local_name(self):
        src = ("program sib;\nprocedure a();\n  var x\n  begin x := 1; write(x) end;\n"
               "procedure b();\n  var x\n  begin call a; x := x + 2; write(x) end\n"
               "begin call b end")
        self.assertEqual(self.run_ok(src), [1, 2])

    def test_step_and_depth_limits(self):
        r = run_source(body("x := 0; while 0 = 0 do x := x + 1"), max_steps=1000)
        self.assertIn("步数", r.fault.message)
        r = run_source("program inf;\nprocedure p();\n  begin call p end\nbegin call p end", max_depth=50)
        self.assertIn("嵌套", r.fault.message)


class InputOutputTest(Base):
    def test_read_signed_whitespace_separated(self):
        self.assertEqual(self.run_ok(body("read(x, y); write(x, y)"), "  -5\n\t+7 "), [-5, 7])
        self.assertEqual(self.run_ok(body("read(x); write(x)"), "-2147483648"), [INT_MIN])

    def test_read_errors(self):
        self.runtime_error(body("read(x); write(x)"), "", "输入耗尽")
        self.runtime_error(body("read(x); write(x)"), "abc", "32 位")
        self.runtime_error(body("read(x); write(x)"), "2147483648", "32 位")
        self.runtime_error(body("read(x); write(x)"), "1.5", "32 位")


class DiagnosticTest(Base):
    def test_lexical_errors(self):
        self.compile_error(body("write(1@)"), 1001)
        self.compile_error(body("x : 1"), 1002)
        self.compile_error(body("write(2147483648)"), 1003)
        self.assertEqual(self.run_ok(body("write(2147483647)")), [INT_MAX])

    def test_syntax_errors(self):
        self.compile_error("program demo begin write(1) end", 2003)
        self.compile_error("program ; begin write(1) end", 2002)
        self.compile_error(body("write(1 end"), 2004)
        self.compile_error(body("if x = 1 write(x)"), 2005)
        self.compile_error(body("while odd x write(x)"), 2006)
        self.compile_error("program demo;\nbegin write(1)", 2007)
        self.compile_error(body("x = 1"), 2008)
        self.compile_error(body("write(,)"), 2009)
        self.compile_error("program demo;\nbegin end", 2010)
        self.compile_error(body("if x then write(x)"), 2011)
        self.compile_error("program demo;\nbegin write(1) end junk", 2012)
        self.compile_error("program demo;\nprocedure p); begin write(1) end\nbegin call p end", 2013)
        self.compile_error("program demo;\nconst max := begin write(1) end", 2014)
        self.compile_error(body("x := 1 write(x)"), 2003)
        # 严格模式：const/var 后无分号、末尾无句点、call 不带空括号
        self.compile_error(body("write(1)", "var x;"), 2001)
        self.compile_error(body("write(1)") + ".", 1001)  # 句点在严格模式里是非法字符

    def test_semantic_errors(self):
        self.compile_error(body("write(missing)"), 3001)
        self.compile_error(body("write(1)", "var x, x"), 3002)
        self.compile_error(body("read(k)", "const k := 1"), 3003)
        self.compile_error(body("k := 2", "const k := 1"), 3003)
        self.compile_error(body("call x"), 3004)
        self.compile_error("program demo;\nprocedure p();\n  begin write(1) end\nbegin write(p) end", 3005)
        self.compile_error("program demo;\nprocedure p(a);\n  begin write(a) end\nbegin call p end", 3006)
        self.compile_error("program demo;\nprocedure p(a, a);\n  begin write(a) end\nbegin call p(1, 2) end", 3002)

    def test_no_forward_declaration_but_self_recursion(self):
        src = ("program fwd;\nprocedure a();\n  begin call b end;\n"
               "procedure b();\n  begin write(1) end\nbegin call a end")
        self.compile_error(src, 3001)

    def test_warnings_do_not_stop_execution(self):
        r = run_source("program demo;\nconst z := 0\nbegin write(1 / z) end")
        self.assertIn(3007, r.codes)
        self.assertEqual(r.fault.code, 5000)
        r = run_source(body("x := 1; write(0)", "var x"))
        self.assertEqual((r.output, r.exit_code), ([0], 0))
        self.assertIn(3008, r.codes)
        r = run_source("program demo;\nvar x\nprocedure p();\n  var x\n  begin x := 1; write(x) end\n"
                       "begin x := 2; call p; write(x) end")
        self.assertEqual((r.output, r.exit_code), ([1, 2], 0))
        self.assertIn(3009, r.codes)

    def test_comment_extension(self):
        src = body("{ 注释 } write(1); (* 多行\n注释 *) write(2) // 行注释\n")
        self.assertEqual(run_source(src, comments=True).output, [1, 2])
        self.assertIn(1001, run_source(src).codes)
        self.assertIn(1004, run_source(body("{ 未闭合 write(1)"), comments=True).codes)


if __name__ == "__main__":
    unittest.main()
