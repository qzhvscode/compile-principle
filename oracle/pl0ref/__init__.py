"""
程序名：pl0ref（__init__.py）
所属模块：正确性验证——参考解释器（C 负责）
功能：PL/0 参考解释器的入口。直接解释执行源程序，和 C++ 编译器不共用任何代码，
      用它的结果当标准答案，检查用例的期望和 C++ 编译器在各优化级别下的输出。
对应课件：无（验证工具）。词法、语法、运行语义都按 docs/language-spec.md
主要函数：run_source      编译并运行一个源程序，返回 RunResult
          compile_source  只做词法、语法、语义检查
输入：源程序字符串、输入文本
输出：RunResult：输出的整数、诊断、运行时错误、退出码
作者：刘通良（C）    日期：2026-12-14

用法：
    from oracle.pl0ref import run_source
    r = run_source(open("prog.pl0").read(), "3")
    r.output      # [6]
    r.exit_code   # 0；编译错误或运行时错误时为 1
"""

import sys
import threading

from .diagnostics import ERROR, DiagList, RuntimeFault, SyntaxStop
from .interpreter import Interpreter
from .lexer import tokenize
from .parser import Parser


class RunResult:
    """运行一个程序的结果。"""

    def __init__(self, diags, compiled):
        self.output = []         # write 输出的整数
        self.diags = diags       # 编译时的诊断
        self.fault = None        # 运行时错误（RuntimeFault），没有就是 None
        self.compiled = compiled  # 编译有没有通过
        self.exit_code = 1       # 0 表示正常结束；编译错误或运行时错误为 1
        self.codes = set()       # 出现过的全部错误编号（诊断和运行时错误）


def fill_summary(result):
    """根据结果填好 exit_code 和 codes。"""
    if result.compiled and result.fault is None:
        result.exit_code = 0
    else:
        result.exit_code = 1
    result.codes = set()
    for d in result.diags:
        result.codes.add(d.code)
    if result.fault is not None:
        result.codes.add(result.fault.code)


def compile_source(source, comments=False):
    """词法、语法、语义检查。返回 (Program, 诊断列表)，有错误时 Program 是 None。"""
    diags = DiagList()
    tokens = tokenize(source, diags, comments)
    if diags.has_errors():
        return None, diags.items
    try:
        program = Parser(tokens, diags).parse_program()
    except SyntaxStop:
        return None, diags.items
    if diags.has_errors():
        return None, diags.items
    return program, diags.items


def run_in_thread(interp, result):
    """在新线程里执行程序，运行时错误记到 result.fault。"""
    try:
        interp.run()
    except RuntimeFault as fault:
        result.fault = fault


def run_source(source, input_text="", comments=False, max_steps=10_000_000, max_depth=10_000):
    """
    函数：run_source
    功能：编译并运行一个 PL/0 源程序
    输入：source 源程序；input_text 输入；comments 是否允许注释；
          max_steps、max_depth 步数和调用深度的上限
    输出：RunResult
    实现思想：先 compile_source，通过了再交给 Interpreter 执行。解释器是递归执行的，
              PL/0 程序递归很深时 Python 的调用栈也会很深，所以放到栈开得很大的线程里跑，
              并临时放宽 Python 的递归层数上限，跑完再改回来
    """
    program, diags = compile_source(source, comments)
    result = RunResult(diags, program is not None)
    if program is None:
        fill_summary(result)
        return result
    interp = Interpreter(program, input_text, max_steps, max_depth)

    old_limit = sys.getrecursionlimit()
    sys.setrecursionlimit(max(old_limit, 40 * max_depth + 1000))
    try:
        old_stack = threading.stack_size(256 * 1024 * 1024)  # 新线程的栈开到 256 MB
    except (ValueError, RuntimeError):
        old_stack = None  # 有的系统不让改，就用默认的
    try:
        t = threading.Thread(target=run_in_thread, args=(interp, result))
        t.start()
        t.join()  # 等它跑完
    finally:
        if old_stack is not None:
            threading.stack_size(old_stack)
        sys.setrecursionlimit(old_limit)
    result.output = interp.output
    fill_summary(result)
    return result
