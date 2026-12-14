"""PL/0 参考解释器（负责人 C）。直接解释源程序，与 C++ 实现不共享任何代码。

    from oracle.pl0ref import run_source
    r = run_source(open("prog.pl0").read(), "3")
    r.output      # [6]
    r.exit_code   # 0；编译错误或运行时错误为 1
"""
from __future__ import annotations

import sys
import threading
from dataclasses import dataclass, field
from typing import Optional

from .diagnostics import ERROR, Diag, DiagList, RuntimeFault, SyntaxStop
from .interpreter import Interpreter, divide, wrap32
from .lexer import tokenize
from .parser import Parser, Program

__all__ = ["RunResult", "compile_source", "run_source", "Diag", "RuntimeFault", "divide", "wrap32"]


@dataclass
class RunResult:
    output: list[int] = field(default_factory=list)
    diags: list[Diag] = field(default_factory=list)
    fault: Optional[RuntimeFault] = None
    compiled: bool = False

    @property
    def exit_code(self) -> int:
        return 0 if self.compiled and self.fault is None else 1

    @property
    def codes(self) -> set[int]:
        found = {d.code for d in self.diags}
        if self.fault is not None:
            found.add(self.fault.code)
        return found


def compile_source(source: str, comments: bool = False) -> tuple[Optional[Program], list[Diag]]:
    """词法、语法、语义检查。有错误时返回 (None, 诊断)。"""
    diags = DiagList()
    tokens = tokenize(source, diags, comments)
    if diags.has_errors:
        return None, diags.items
    try:
        program = Parser(tokens, diags).parse_program()
    except SyntaxStop:
        return None, diags.items
    return (None if diags.has_errors else program), diags.items


def run_source(source: str, input_text: str = "", *, comments: bool = False,
               max_steps: int = 10_000_000, max_depth: int = 10_000) -> RunResult:
    program, diags = compile_source(source, comments)
    result = RunResult(diags=diags, compiled=program is not None)
    if program is None:
        return result
    interp = Interpreter(program, input_text, max_steps, max_depth)

    def work() -> None:
        try:
            interp.run()
        except RuntimeFault as fault:
            result.fault = fault

    # 深递归的 PL/0 程序对应很深的 Python 调用栈：放到大栈线程里跑，并放宽递归上限。
    old_limit = sys.getrecursionlimit()
    sys.setrecursionlimit(max(old_limit, 40 * max_depth + 1000))
    try:
        old_stack = threading.stack_size(256 * 1024 * 1024)
    except (ValueError, RuntimeError):
        old_stack = None
    try:
        t = threading.Thread(target=work)
        t.start()
        t.join()
    finally:
        if old_stack is not None:
            threading.stack_size(old_stack)
        sys.setrecursionlimit(old_limit)
    result.output = interp.output
    return result


def has_error(diags: list[Diag]) -> bool:
    return any(d.severity == ERROR for d in diags)
