"""诊断与运行时错误。编号沿用 docs/error-codes.md，便于和 C++ 实现对拍。"""
from __future__ import annotations

from dataclasses import dataclass, field

ERROR = "error"
WARNING = "warning"
NOTE = "note"


@dataclass(frozen=True)
class Diag:
    code: int
    severity: str
    line: int
    col: int
    message: str

    def __str__(self) -> str:
        return f"source {self.line}:{self.col} {self.severity} E{self.code}  {self.message}"


@dataclass
class DiagList:
    items: list[Diag] = field(default_factory=list)

    def add(self, code: int, severity: str, line: int, col: int, message: str) -> None:
        self.items.append(Diag(code, severity, line, col, message))

    def error(self, code: int, line: int, col: int, message: str) -> None:
        self.add(code, ERROR, line, col, message)

    @property
    def has_errors(self) -> bool:
        return any(d.severity == ERROR for d in self.items)


class SyntaxStop(Exception):
    """语法错误：参考解释器不做错误恢复，报告第一个语法错误后停止分析。"""


class RuntimeFault(Exception):
    """运行时错误，统一编号 E5000（与 C++ 栈式机一致），附源码行。"""

    code = 5000

    def __init__(self, line: int, message: str):
        super().__init__(message)
        self.line = line
        self.message = message

    def __str__(self) -> str:
        return f"pl0ref: E{self.code} line={self.line} {self.message}"
