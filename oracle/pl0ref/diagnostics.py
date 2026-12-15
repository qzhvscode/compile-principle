"""
程序名：diagnostics.py
所属模块：正确性验证——参考解释器（C 负责）
功能：定义诊断信息和运行时错误。错误编号沿用 docs/error-codes.md，方便和 C++ 编译器对拍。
对应课件：出错处理（错误编号按小组的错误码表）
主要内容：Diag          一条诊断：编号、级别、行、列、内容
          DiagList      诊断列表，词法、语法、语义检查都往里加
          SyntaxStop    语法错误：参考解释器只报第一个语法错误，然后停止分析
          RuntimeFault  运行时错误，统一编号 E5000
作者：刘通良（C）    日期：2026-12-14
"""

# 诊断的三种级别
ERROR = "error"
WARNING = "warning"
NOTE = "note"


class Diag:
    """一条诊断。打印出来的格式和 C++ 编译器一样。"""

    def __init__(self, code, severity, line, col, message):
        self.code = code          # 错误编号，如 3001
        self.severity = severity  # ERROR、WARNING 或 NOTE
        self.line = line
        self.col = col
        self.message = message

    def __str__(self):
        return f"source {self.line}:{self.col} {self.severity} E{self.code}  {self.message}"


class DiagList:
    """诊断列表。"""

    def __init__(self):
        self.items = []

    def add(self, code, severity, line, col, message):
        self.items.append(Diag(code, severity, line, col, message))

    def error(self, code, line, col, message):
        self.add(code, ERROR, line, col, message)

    def has_errors(self):
        """有没有 error 级的诊断（警告和提示不算）。"""
        for d in self.items:
            if d.severity == ERROR:
                return True
        return False


class SyntaxStop(Exception):
    """语法错误：参考解释器不做错误恢复，报告第一个语法错误后停止分析。"""


class RuntimeFault(Exception):
    """运行时错误，统一编号 E5000（和 C++ 栈式机一样），附上源程序的行号。"""

    code = 5000

    def __init__(self, line, message):
        super().__init__(message)
        self.line = line
        self.message = message

    def __str__(self):
        return f"pl0ref: E{self.code} line={self.line} {self.message}"
