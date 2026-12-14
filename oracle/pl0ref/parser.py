"""递归下降语法分析 + 静态语义检查，生成带已解析符号的语法树。

文法逐字按 docs/language-spec.md §1（严格模式）：
  prog      → program id ; block
  block     → [condecl] [vardecl] [proc] body
  condecl   → const id := integer {, id := integer}
  vardecl   → var id {, id}
  proc      → procedure id ( [id {, id}] ) ; block {; proc}
  body      → begin statement {; statement} end
  statement → id := exp | if lexp then statement [else statement] | while lexp do statement
            | call id [( exp {, exp} )] | body | read ( id {, id} ) | write ( exp {, exp} )
  lexp      → exp lop exp | odd exp
  exp       → [+|-] term {aop term}      term → factor {mop factor}
  factor    → id | integer | ( exp )

语法树用带标签的元组表示（见各 parse_* 的文档）。名字在分析时就按最近嵌套作用域解析成 Symbol，
解释器只按 Symbol 的层次和序号沿静态链取值，不再查名字。
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Optional

from .diagnostics import NOTE, WARNING, DiagList, SyntaxStop
from .lexer import Token


@dataclass(eq=False)
class Symbol:
    name: str
    kind: str  # const | var | param | proc
    level: int  # 声明所在层：主程序块中声明的为 0
    line: int
    col: int
    value: int = 0  # const 的值
    index: int = 0  # var / param 在所属过程帧中的序号（形参在前）
    proc: Optional["Proc"] = None  # kind == "proc" 时的过程
    reads: int = 0
    writes: int = 0
    calls: int = 0


@dataclass(eq=False)
class Proc:
    name: str
    level: int  # 过程体所在层：主程序为 0，主程序中声明的过程为 1
    params: list[Symbol] = field(default_factory=list)
    nslots: int = 0  # 形参 + 局部变量个数
    body: tuple = ("seq", [])


@dataclass
class Program:
    main: Proc
    symbols: list[Symbol]


class Parser:
    def __init__(self, tokens: list[Token], diags: DiagList):
        self.toks = tokens
        self.pos = 0
        self.diags = diags
        self.scopes: list[dict[str, Symbol]] = []
        self.procs: list[Proc] = []
        self.all_symbols: list[Symbol] = []

    # ---------- 单词流 ----------
    @property
    def tok(self) -> Token:
        return self.toks[self.pos]

    def advance(self) -> Token:
        t = self.tok
        if t.kind != "eof":
            self.pos += 1
        return t

    def at(self, text: str) -> bool:
        return self.tok.kind in ("op", "keyword") and self.tok.text == text

    def accept(self, text: str) -> bool:
        if self.at(text):
            self.advance()
            return True
        return False

    def fail(self, code: int, message: str) -> None:
        t = self.tok
        found = "文件结尾" if t.kind == "eof" else f"“{t.text}”"
        self.diags.error(code, t.line, t.col, f"{message}，遇到{found}")
        raise SyntaxStop()

    def expect(self, text: str, code: int) -> Token:
        if not self.at(text):
            self.fail(code, f"缺少“{text}”")
        return self.advance()

    def ident(self) -> Token:
        if self.tok.kind != "ident":
            self.fail(2002, "缺少标识符")
        return self.advance()

    # ---------- 作用域 ----------
    @property
    def level(self) -> int:
        return len(self.scopes) - 1

    def declare(self, t: Token, kind: str, **extra) -> Symbol:
        sym = Symbol(t.text, kind, self.level, t.line, t.col, **extra)
        scope = self.scopes[-1]
        if t.text in scope:
            prev = scope[t.text]
            self.diags.error(3002, t.line, t.col,
                             f"“{t.text}”在同一作用域内重复声明（前次在 {prev.line}:{prev.col}）")
            return sym  # 保留第一次声明
        for outer in reversed(self.scopes[:-1]):
            if t.text in outer:
                prev = outer[t.text]
                self.diags.add(3009, NOTE, t.line, t.col,
                               f"“{t.text}”遮蔽外层声明（在 {prev.line}:{prev.col}）")
                break
        scope[t.text] = sym
        self.all_symbols.append(sym)
        return sym

    def lookup(self, t: Token) -> Optional[Symbol]:
        for scope in reversed(self.scopes):
            if t.text in scope:
                return scope[t.text]
        self.diags.error(3001, t.line, t.col, f"未声明名字“{t.text}”")
        return None

    # ---------- 程序与分程序 ----------
    def parse_program(self) -> Program:
        self.expect("program", 2003)
        name = self.ident()
        self.expect(";", 2003)
        main = Proc(name.text, 0)
        self.scopes.append({})
        self.parse_block(main)
        self.scopes.pop()
        if self.tok.kind != "eof":
            self.fail(2012, "程序结束后仍有单词")
        self.report_unused()
        return Program(main, self.all_symbols)

    def parse_block(self, proc: Proc) -> None:
        slots = len(proc.params)
        if self.accept("const"):
            while True:
                t = self.ident()
                self.expect(":=", 2008)
                if self.tok.kind != "number":
                    self.fail(2014, "常量定义的“:=”后缺少整数")
                self.declare(t, "const", value=self.advance().value)
                if not self.accept(","):
                    break
        if self.accept("var"):
            while True:
                self.declare(self.ident(), "var", index=slots)
                slots += 1
                if not self.accept(","):
                    break
        proc.nslots = slots
        if self.at("procedure"):
            while True:
                self.parse_procedure()
                if not self.accept(";"):
                    break
        proc.body = self.parse_body()

    def parse_procedure(self) -> None:
        self.expect("procedure", 2001)
        t = self.ident()
        proc = Proc(t.text, self.level + 1)
        self.declare(t, "proc", proc=proc)  # 过程名在过程头处登记，可以自递归
        self.expect("(", 2013)
        self.scopes.append({})
        if self.tok.kind == "ident":
            while True:
                proc.params.append(self.declare(self.ident(), "param", index=len(proc.params)))
                if not self.accept(","):
                    break
        self.expect(")", 2004)
        self.expect(";", 2003)
        self.procs.append(proc)
        self.parse_block(proc)
        self.scopes.pop()

    # ---------- 语句 ----------
    def parse_body(self) -> tuple:
        """("seq", [语句...])"""
        self.expect("begin", 2001)
        stmts = [self.parse_statement()]
        while True:
            if self.accept(";"):
                stmts.append(self.parse_statement())
            elif self.accept("end"):
                return ("seq", stmts)
            elif self.tok.kind == "eof":
                self.fail(2007, "语句体缺少“end”")
            else:
                self.fail(2003, "语句之间缺少“;”")

    def parse_statement(self) -> tuple:
        t = self.tok
        if t.kind == "ident":
            self.advance()
            self.expect(":=", 2008)
            value = self.parse_exp()
            sym = self.lookup(t)
            if sym and self.writable(sym, t, "赋值"):
                return ("assign", sym, value)
            return ("seq", [])
        if self.accept("if"):
            cond = self.parse_lexp()
            self.expect("then", 2005)
            then = self.parse_statement()
            other = self.parse_statement() if self.accept("else") else None
            return ("if", cond, then, other)
        if self.accept("while"):
            cond = self.parse_lexp()
            self.expect("do", 2006)
            return ("while", cond, self.parse_statement())
        if self.accept("call"):
            name = self.ident()
            args: list[tuple] = []
            if self.accept("("):
                args.append(self.parse_exp())
                while self.accept(","):
                    args.append(self.parse_exp())
                self.expect(")", 2004)
            sym = self.lookup(name)
            if sym is None:
                return ("seq", [])
            if sym.kind != "proc":
                self.diags.error(3004, name.line, name.col, f"“{name.text}”不是过程，不能调用")
                return ("seq", [])
            sym.calls += 1
            if len(args) != len(sym.proc.params):
                self.diags.error(3006, name.line, name.col,
                                 f"过程“{name.text}”需要 {len(sym.proc.params)} 个实参，给了 {len(args)} 个")
                return ("seq", [])
            return ("call", sym, args, name.line)
        if self.at("begin"):
            return self.parse_body()
        if self.accept("read"):
            line = t.line
            self.expect("(", 2013)
            targets: list[Symbol] = []
            while True:
                n = self.ident()
                sym = self.lookup(n)
                if sym and self.writable(sym, n, "输入"):
                    targets.append(sym)
                if not self.accept(","):
                    break
            self.expect(")", 2004)
            return ("read", targets, line)
        if self.accept("write"):
            self.expect("(", 2013)
            values = [self.parse_exp()]
            while self.accept(","):
                values.append(self.parse_exp())
            self.expect(")", 2004)
            return ("write", values)
        self.fail(2010, "需要语句")
        raise AssertionError("unreachable")

    def writable(self, sym: Symbol, t: Token, what: str) -> bool:
        if sym.kind in ("var", "param"):
            sym.writes += 1
            return True
        kind = "常量" if sym.kind == "const" else "过程"
        self.diags.error(3003, t.line, t.col, f"{kind}“{t.text}”不能作为{what}目标")
        return False

    # ---------- 条件与表达式 ----------
    def parse_lexp(self) -> tuple:
        """("odd", e) 或 ("rel", 运算符, 左, 右)"""
        if self.accept("odd"):
            return ("odd", self.parse_exp())
        left = self.parse_exp()
        if self.tok.kind == "op" and self.tok.text in ("=", "<>", "<", "<=", ">", ">="):
            op = self.advance().text
            return ("rel", op, left, self.parse_exp())
        self.fail(2011, "条件缺少关系运算符")
        raise AssertionError("unreachable")

    def parse_exp(self) -> tuple:
        """("num", 值) | ("var", Symbol) | ("neg", e) | ("bin", 运算符, 左, 右, 行)"""
        sign = None
        if self.at("+") or self.at("-"):
            sign = self.advance().text
        node = self.parse_term()
        if sign == "-":
            node = ("neg", node)
        while self.at("+") or self.at("-"):
            op = self.advance()
            node = ("bin", op.text, node, self.parse_term(), op.line)
        return node

    def parse_term(self) -> tuple:
        node = self.parse_factor()
        while self.at("*") or self.at("/"):
            op = self.advance()
            right = self.parse_factor()
            if op.text == "/" and constant_value(right) == 0:
                self.diags.add(3007, WARNING, op.line, op.col, "编译期已知除数为零")
            node = ("bin", op.text, node, right, op.line)
        return node

    def parse_factor(self) -> tuple:
        t = self.tok
        if t.kind == "number":
            self.advance()
            return ("num", t.value)
        if t.kind == "ident":
            self.advance()
            sym = self.lookup(t)
            if sym is None:
                return ("num", 0)
            if sym.kind == "proc":
                self.diags.error(3005, t.line, t.col, f"过程“{t.text}”不能用作值")
                return ("num", 0)
            sym.reads += 1
            if sym.kind == "const":
                return ("num", sym.value)
            return ("var", sym)
        if self.accept("("):
            node = self.parse_exp()
            self.expect(")", 2004)
            return node
        self.fail(2009, "需要表达式")
        raise AssertionError("unreachable")

    # ---------- S08：无引用、只写不读、未调用 ----------
    def report_unused(self) -> None:
        for s in self.all_symbols:
            if s.kind == "var" and s.reads == 0:
                what = "只写不读" if s.writes else "声明后没有引用"
            elif s.kind == "const" and s.reads == 0:
                what = "声明后没有引用"
            elif s.kind == "proc" and s.calls == 0:
                what = "过程没有被调用"
            else:
                continue
            self.diags.add(3008, WARNING, s.line, s.col, f"“{s.name}”{what}")


def constant_value(node: tuple) -> Optional[int]:
    """编译期能算出的表达式值（只用于 S07 除数检查），算不出返回 None。"""
    from .interpreter import divide, wrap32

    tag = node[0]
    if tag == "num":
        return node[1]
    if tag == "neg":
        v = constant_value(node[1])
        return None if v is None else wrap32(-v)
    if tag == "bin":
        a, b = constant_value(node[2]), constant_value(node[3])
        if a is None or b is None:
            return None
        op = node[1]
        if op == "+":
            return wrap32(a + b)
        if op == "-":
            return wrap32(a - b)
        if op == "*":
            return wrap32(a * b)
        return None if b == 0 else divide(a, b)
    return None
