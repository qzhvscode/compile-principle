"""树遍历解释器，按 docs/language-spec.md §5 的运行语义执行。

  - 整数 32 位补码回绕；除法向零截断，除数为 0 是运行时错误，INT_MIN / -1 回绕。
  - 每次进入过程，局部变量置 0；值参从左到右求值后再建帧。
  - 非局部变量沿静态链查找：层差 = 当前过程体的层 - 变量声明所在的层。
  - read 读空白分隔、可带正负号的 32 位十进制整数；write 每个表达式输出一行。
"""
from __future__ import annotations

import re

from .diagnostics import RuntimeFault
from .parser import Proc, Program, Symbol

_INTEGER = re.compile(r"[+-]?[0-9]+")
_MIN, _MAX = -(2**31), 2**31 - 1


def wrap32(v: int) -> int:
    return (v + 2**31) % 2**32 - 2**31


def divide(a: int, b: int) -> int:
    """向零截断的整除（调用方保证 b != 0）。Python 的 // 向下取整，不能直接用。"""
    q = abs(a) // abs(b)
    return wrap32(-q if (a < 0) != (b < 0) else q)


class Frame:
    __slots__ = ("slots", "link", "level")

    def __init__(self, nslots: int, link: "Frame | None", level: int):
        self.slots = [0] * nslots  # 局部变量置 0
        self.link = link  # 静态链：直接外层过程的活动记录
        self.level = level


class Interpreter:
    def __init__(self, program: Program, input_text: str = "", max_steps: int = 10_000_000,
                 max_depth: int = 10_000):
        self.program = program
        self.inputs = input_text.split()
        self.next_input = 0
        self.output: list[int] = []
        self.steps = 0
        self.depth = 0
        self.max_steps = max_steps
        self.max_depth = max_depth

    def run(self) -> list[int]:
        main = self.program.main
        self.exec(main.body, Frame(main.nslots, None, 0))
        return self.output

    # ---------- 存储 ----------
    @staticmethod
    def owner(frame: Frame, sym: Symbol) -> Frame:
        for _ in range(frame.level - sym.level):
            frame = frame.link
        return frame

    def tick(self, line: int) -> None:
        self.steps += 1
        if self.steps > self.max_steps:
            raise RuntimeFault(line, f"执行步数超过上限 {self.max_steps}")

    # ---------- 语句 ----------
    def exec(self, stmt: tuple, frame: Frame) -> None:
        tag = stmt[0]
        if tag == "seq":
            for s in stmt[1]:
                self.exec(s, frame)
        elif tag == "assign":
            sym = stmt[1]
            value = self.eval(stmt[2], frame)
            self.owner(frame, sym).slots[sym.index] = value
            self.tick(0)
        elif tag == "if":
            if self.cond(stmt[1], frame):
                self.exec(stmt[2], frame)
            elif stmt[3] is not None:
                self.exec(stmt[3], frame)
        elif tag == "while":
            while self.cond(stmt[1], frame):
                self.tick(0)
                self.exec(stmt[2], frame)
        elif tag == "call":
            self.call(stmt[1], stmt[2], stmt[3], frame)
        elif tag == "read":
            for sym in stmt[1]:
                self.owner(frame, sym).slots[sym.index] = self.read(stmt[2])
        elif tag == "write":
            for e in stmt[1]:
                self.output.append(self.eval(e, frame))
        else:
            raise AssertionError(f"未知语句 {tag}")

    def call(self, sym: Symbol, args: list[tuple], line: int, frame: Frame) -> None:
        values = [self.eval(a, frame) for a in args]  # 值参，从左到右
        proc: Proc = sym.proc
        if self.depth >= self.max_depth:
            raise RuntimeFault(line, f"过程调用嵌套超过 {self.max_depth} 层")
        callee = Frame(proc.nslots, self.owner(frame, sym), proc.level)
        callee.slots[: len(values)] = values
        self.depth += 1
        self.tick(line)
        try:
            self.exec(proc.body, callee)
        finally:
            self.depth -= 1

    def read(self, line: int) -> int:
        if self.next_input >= len(self.inputs):
            raise RuntimeFault(line, "输入耗尽")
        text = self.inputs[self.next_input]
        self.next_input += 1
        if not _INTEGER.fullmatch(text) or not _MIN <= int(text) <= _MAX:
            raise RuntimeFault(line, f"需要 32 位有符号整数，读到“{text}”")
        return int(text)

    # ---------- 条件与表达式 ----------
    def cond(self, c: tuple, frame: Frame) -> bool:
        if c[0] == "odd":
            return self.eval(c[1], frame) % 2 != 0
        a, b = self.eval(c[2], frame), self.eval(c[3], frame)
        op = c[1]
        if op == "=":
            return a == b
        if op == "<>":
            return a != b
        if op == "<":
            return a < b
        if op == "<=":
            return a <= b
        if op == ">":
            return a > b
        return a >= b

    def eval(self, e: tuple, frame: Frame) -> int:
        tag = e[0]
        if tag == "num":
            return e[1]
        if tag == "var":
            sym = e[1]
            return self.owner(frame, sym).slots[sym.index]
        if tag == "neg":
            return wrap32(-self.eval(e[1], frame))
        op, a, b = e[1], self.eval(e[2], frame), self.eval(e[3], frame)
        if op == "+":
            return wrap32(a + b)
        if op == "-":
            return wrap32(a - b)
        if op == "*":
            return wrap32(a * b)
        if b == 0:
            raise RuntimeFault(e[4], "除数为零")
        return divide(a, b)
