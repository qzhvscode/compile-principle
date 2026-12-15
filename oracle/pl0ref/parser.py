"""
程序名：parser.py
所属模块：正确性验证——参考解释器（C 负责）
功能：递归下降语法分析，同时做静态语义检查，生成名字已经解析好的语法树。
对应课件：语法分析中的递归下降分析法；语义检查和符号表（作用域、层次）
主要函数：Parser.parse_program    分析整个程序
          Parser.parse_block      分析分程序（常量、变量、过程说明和语句体）
          Parser.parse_statement  分析一条语句
          Parser.parse_exp        分析表达式
          Parser.declare / lookup 登记名字、按最近嵌套的作用域查名字
          constant_value          编译时能算出来的表达式的值（除数为 0 的警告用）
输入：词法分析得到的 Token 列表
输出：Program（主程序、全部符号）；错误和警告写进 diags
作者：刘通良（C）    日期：2026-12-14

文法逐字按照 docs/language-spec.md §1（严格模式）：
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

语法树用元组表示，第一个元素是标签（见各个 parse_ 函数的说明）。名字在分析时就按最近嵌套的
作用域解析成 Symbol，解释器只按 Symbol 的层次和序号沿静态链取值，不用再查名字。
"""

from .diagnostics import NOTE, WARNING, SyntaxStop
from .interpreter import divide, wrap32


class Symbol:
    """符号表的一项。"""

    def __init__(self, name, kind, level, line, col, value=0, index=0, proc=None):
        self.name = name
        self.kind = kind    # const、var、param（形参）、proc
        self.level = level  # 声明所在的层：主程序里声明的是 0
        self.line = line
        self.col = col
        self.value = value  # 常量的值
        self.index = index  # 变量、形参在所属过程的活动记录里的序号（形参在前）
        self.proc = proc    # kind 是 proc 时，对应的过程
        # 下面三个计数用来报“声明了没用”的警告
        self.reads = 0
        self.writes = 0
        self.calls = 0


class Proc:
    """一个过程（主程序也当作一个过程）。"""

    def __init__(self, name, level):
        self.name = name
        self.level = level      # 过程体所在的层：主程序是 0，主程序里说明的过程是 1
        self.params = []        # 形参的 Symbol
        self.nslots = 0         # 形参加局部变量的个数
        self.body = ("seq", [])


class Program:
    def __init__(self, main, symbols):
        self.main = main        # 主程序的 Proc
        self.symbols = symbols  # 所有声明过的符号


class Parser:
    def __init__(self, tokens, diags):
        self.toks = tokens
        self.pos = 0
        self.tok = tokens[0]  # 当前单词
        self.diags = diags
        self.scopes = []      # 作用域栈，每层是一个“名字 → Symbol”的字典
        self.procs = []
        self.all_symbols = []

    # ---------- 单词流 ----------
    def advance(self):
        """读下一个单词，返回读之前的当前单词。到了 eof 就停在 eof。"""
        t = self.tok
        if t.kind != "eof":
            self.pos += 1
            self.tok = self.toks[self.pos]
        return t

    def at(self, text):
        """当前单词是不是关键字或运算符 text。"""
        return self.tok.kind in ("op", "keyword") and self.tok.text == text

    def accept(self, text):
        """当前单词是 text 就读掉它并返回 True。"""
        if self.at(text):
            self.advance()
            return True
        return False

    def fail(self, code, message):
        """报一个语法错误，然后停止分析。"""
        t = self.tok
        if t.kind == "eof":
            found = "文件结尾"
        else:
            found = f"“{t.text}”"
        self.diags.error(code, t.line, t.col, f"{message}，遇到{found}")
        raise SyntaxStop()

    def expect(self, text, code):
        """当前单词必须是 text，否则报错 code。"""
        if not self.at(text):
            self.fail(code, f"缺少“{text}”")
        return self.advance()

    def ident(self):
        if self.tok.kind != "ident":
            self.fail(2002, "缺少标识符")
        return self.advance()

    # ---------- 作用域 ----------
    def level(self):
        """当前在第几层。"""
        return len(self.scopes) - 1

    def declare(self, t, kind, value=0, index=0, proc=None):
        """
        函数：declare
        功能：在当前作用域登记一个名字
        输入：t 名字所在的单词；kind 种类；value、index、proc 见 Symbol
        输出：新建的 Symbol
        实现思想：同一层已经有这个名字，报 E3002 重复声明，保留第一次的；
                  外层有同名的，报 E3009 提示（内层遮蔽外层）
        """
        sym = Symbol(t.text, kind, self.level(), t.line, t.col, value, index, proc)
        scope = self.scopes[-1]
        if t.text in scope:
            prev = scope[t.text]
            self.diags.error(3002, t.line, t.col,
                             f"“{t.text}”在同一作用域内重复声明（前次在 {prev.line}:{prev.col}）")
            return sym  # 保留第一次声明
        # 从里往外看外层作用域（不含当前这层）
        for k in range(len(self.scopes) - 2, -1, -1):
            outer = self.scopes[k]
            if t.text in outer:
                prev = outer[t.text]
                self.diags.add(3009, NOTE, t.line, t.col,
                               f"“{t.text}”遮蔽外层声明（在 {prev.line}:{prev.col}）")
                break
        scope[t.text] = sym
        self.all_symbols.append(sym)
        return sym

    def lookup(self, t):
        """从最里层往外查名字，查不到报 E3001 并返回 None。"""
        for k in range(len(self.scopes) - 1, -1, -1):
            if t.text in self.scopes[k]:
                return self.scopes[k][t.text]
        self.diags.error(3001, t.line, t.col, f"未声明名字“{t.text}”")
        return None

    # ---------- 程序与分程序 ----------
    def parse_program(self):
        """prog → program id ; block"""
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

    def parse_block(self, proc):
        """
        函数：parse_block
        功能：分析分程序 block → [condecl] [vardecl] [proc] body
        输入：proc 这个分程序属于哪个过程
        输出：填好 proc.nslots 和 proc.body
        实现思想：变量按出现的顺序编号，接在形参后面，编号就是它在活动记录里的位置
        """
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

    def parse_procedure(self):
        """proc → procedure id ( [id {, id}] ) ; block"""
        self.expect("procedure", 2001)
        t = self.ident()
        proc = Proc(t.text, self.level() + 1)
        self.declare(t, "proc", proc=proc)  # 过程名在过程头处登记，所以可以自己递归调用自己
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
    def parse_body(self):
        """body → begin statement {; statement} end，返回 ("seq", [语句...])"""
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

    def parse_statement(self):
        """
        函数：parse_statement
        功能：分析一条语句
        输出：语句的元组，有这几种：
              ("assign", Symbol, 表达式)          ("if", 条件, then 语句, else 语句或 None)
              ("while", 条件, 语句)               ("call", Symbol, [实参...], 行号)
              ("seq", [语句...])                  ("read", [Symbol...], 行号)
              ("write", [表达式...])
              有语义错误的语句换成空的 ("seq", [])，继续往下分析，好把错误都报出来
        实现思想：看第一个单词是什么决定是哪种语句（递归下降）
        """
        t = self.tok
        if t.kind == "ident":
            self.advance()
            self.expect(":=", 2008)
            value = self.parse_exp()
            sym = self.lookup(t)
            if sym is not None and self.writable(sym, t, "赋值"):
                return ("assign", sym, value)
            return ("seq", [])
        if self.accept("if"):
            cond = self.parse_lexp()
            self.expect("then", 2005)
            then = self.parse_statement()
            other = None
            if self.accept("else"):
                other = self.parse_statement()
            return ("if", cond, then, other)
        if self.accept("while"):
            cond = self.parse_lexp()
            self.expect("do", 2006)
            return ("while", cond, self.parse_statement())
        if self.accept("call"):
            name = self.ident()
            args = []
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
            targets = []
            while True:
                n = self.ident()
                sym = self.lookup(n)
                if sym is not None and self.writable(sym, n, "输入"):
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

    def writable(self, sym, t, what):
        """sym 能不能被赋值（只有变量和形参能）。不能时报 E3003。"""
        if sym.kind == "var" or sym.kind == "param":
            sym.writes += 1
            return True
        if sym.kind == "const":
            kind = "常量"
        else:
            kind = "过程"
        self.diags.error(3003, t.line, t.col, f"{kind}“{t.text}”不能作为{what}目标")
        return False

    # ---------- 条件与表达式 ----------
    def parse_lexp(self):
        """lexp → exp lop exp | odd exp，返回 ("odd", 表达式) 或 ("rel", 运算符, 左, 右)"""
        if self.accept("odd"):
            return ("odd", self.parse_exp())
        left = self.parse_exp()
        if self.tok.kind == "op" and self.tok.text in ("=", "<>", "<", "<=", ">", ">="):
            op = self.advance().text
            return ("rel", op, left, self.parse_exp())
        self.fail(2011, "条件缺少关系运算符")

    def parse_exp(self):
        """
        exp → [+|-] term {aop term}
        表达式的元组有这几种：("num", 值)、("var", Symbol)、("neg", 表达式)、
        ("bin", 运算符, 左, 右, 行号)。左结合：a - b - c 是 (a - b) - c
        """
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

    def parse_term(self):
        """term → factor {mop factor}；除数在编译时就知道是 0 的，报 E3007 警告"""
        node = self.parse_factor()
        while self.at("*") or self.at("/"):
            op = self.advance()
            right = self.parse_factor()
            if op.text == "/" and constant_value(right) == 0:
                self.diags.add(3007, WARNING, op.line, op.col, "编译期已知除数为零")
            node = ("bin", op.text, node, right, op.line)
        return node

    def parse_factor(self):
        """factor → id | integer | ( exp )；常量直接换成它的值"""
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

    # ---------- 没有用到的名字 ----------
    def report_unused(self):
        """报 E3008 警告：变量、常量声明了没引用，变量只写不读，过程没被调用。"""
        for s in self.all_symbols:
            if s.kind == "var" and s.reads == 0:
                if s.writes:
                    what = "只写不读"
                else:
                    what = "声明后没有引用"
            elif s.kind == "const" and s.reads == 0:
                what = "声明后没有引用"
            elif s.kind == "proc" and s.calls == 0:
                what = "过程没有被调用"
            else:
                continue
            self.diags.add(3008, WARNING, s.line, s.col, f"“{s.name}”{what}")


def constant_value(node):
    """编译时能算出来的表达式的值（只用于除数为 0 的检查），算不出来返回 None。"""
    tag = node[0]
    if tag == "num":
        return node[1]
    if tag == "neg":
        v = constant_value(node[1])
        if v is None:
            return None
        return wrap32(-v)
    if tag == "bin":
        a = constant_value(node[2])
        b = constant_value(node[3])
        if a is None or b is None:
            return None
        op = node[1]
        if op == "+":
            return wrap32(a + b)
        if op == "-":
            return wrap32(a - b)
        if op == "*":
            return wrap32(a * b)
        if b == 0:
            return None
        return divide(a, b)
    return None
