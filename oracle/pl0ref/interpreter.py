"""
程序名：interpreter.py
所属模块：正确性验证——参考解释器（C 负责）
功能：遍历语法树直接执行 PL/0 程序，按 docs/language-spec.md §5 的运行语义给出标准答案。
      - 整数按 32 位补码回绕；除法向零截断；除数为 0 是运行时错误；INT_MIN / -1 回绕。
      - 每次进入过程，局部变量都置 0；值参从左到右求值以后再建活动记录。
      - 非局部变量沿静态链查找：走的步数 = 当前过程体的层 - 变量声明所在的层。
      - read 读空白分隔、可以带正负号的 32 位十进制整数；write 每个表达式输出一行。
对应课件：运行时存储组织（活动记录、静态链）
主要函数：Interpreter.exec   执行一条语句
          Interpreter.eval   计算表达式的值
          Interpreter.call   过程调用：新建活动记录，静态链指向定义它的那个过程的活动记录
          wrap32、divide     32 位回绕、向零截断的除法
输入：语法分析得到的 Program；输入文本
输出：write 输出的整数列表；出错时抛出 RuntimeFault
作者：刘通良（C）    日期：2026-12-14
"""

from .diagnostics import RuntimeFault

INT_MIN = -(2**31)
INT_MAX = 2**31 - 1


def wrap32(v):
    """把任意整数按 32 位补码回绕到 [-2^31, 2^31 - 1]。"""
    return (v + 2**31) % 2**32 - 2**31


def divide(a, b):
    """向零截断的整除（调用的地方保证 b != 0）。Python 的 // 是向下取整，不能直接用。"""
    q = abs(a) // abs(b)
    if (a < 0) != (b < 0):  # 异号，结果是负的
        q = -q
    return wrap32(q)


def is_integer_text(text):
    """text 是不是“可以带一个正负号的十进制数字串”。"""
    digits = text
    if digits[:1] == "+" or digits[:1] == "-":
        digits = digits[1:]
    if digits == "":
        return False
    for ch in digits:
        if ch < "0" or ch > "9":
            return False
    return True


class Frame:
    """一个活动记录。"""

    def __init__(self, nslots, link, level):
        self.slots = [0] * nslots  # 形参和局部变量，进入过程时全部置 0
        self.link = link           # 静态链：直接外层过程的活动记录
        self.level = level         # 这个过程体所在的层


def owner_frame(frame, sym):
    """沿静态链找到变量 sym 所在的活动记录：走 当前层 - 声明层 步。"""
    for _ in range(frame.level - sym.level):
        frame = frame.link
    return frame


class Interpreter:
    def __init__(self, program, input_text="", max_steps=10_000_000, max_depth=10_000):
        self.program = program
        self.inputs = input_text.split()  # 按空白切开的输入
        self.next_input = 0
        self.output = []
        self.steps = 0          # 执行了多少步（防止死循环）
        self.depth = 0          # 过程调用嵌套了多少层（防止无穷递归）
        self.max_steps = max_steps
        self.max_depth = max_depth

    def run(self):
        main = self.program.main
        self.exec(main.body, Frame(main.nslots, None, 0))
        return self.output

    def tick(self, line):
        """数一步，超过上限就报运行时错误。"""
        self.steps += 1
        if self.steps > self.max_steps:
            raise RuntimeFault(line, f"执行步数超过上限 {self.max_steps}")

    # ---------- 语句 ----------
    def exec(self, stmt, frame):
        """执行一条语句。stmt 的格式见 parser.py 里 parse_statement 的说明。"""
        tag = stmt[0]
        if tag == "seq":
            for s in stmt[1]:
                self.exec(s, frame)
        elif tag == "assign":
            sym = stmt[1]
            value = self.eval(stmt[2], frame)
            owner_frame(frame, sym).slots[sym.index] = value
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
                owner_frame(frame, sym).slots[sym.index] = self.read(stmt[2])
        elif tag == "write":
            for e in stmt[1]:
                self.output.append(self.eval(e, frame))
        else:
            raise AssertionError(f"未知语句 {tag}")

    def call(self, sym, args, line, frame):
        """
        函数：call
        功能：调用过程 sym
        输入：sym 过程的符号；args 实参表达式；line 行号；frame 调用者的活动记录
        实现思想：先从左到右算出实参的值（值参），再新建被调过程的活动记录，
                  静态链指向“定义这个过程的那个过程”的活动记录（沿调用者的静态链找），
                  实参的值放进前几个单元，然后执行过程体
        """
        values = []
        for a in args:  # 值参，从左到右求值
            values.append(self.eval(a, frame))
        proc = sym.proc
        if self.depth >= self.max_depth:
            raise RuntimeFault(line, f"过程调用嵌套超过 {self.max_depth} 层")
        callee = Frame(proc.nslots, owner_frame(frame, sym), proc.level)
        for k in range(len(values)):
            callee.slots[k] = values[k]
        self.depth += 1
        self.tick(line)
        try:
            self.exec(proc.body, callee)
        finally:
            self.depth -= 1  # 出错时也要减回来

    def read(self, line):
        """读一个输入的整数。"""
        if self.next_input >= len(self.inputs):
            raise RuntimeFault(line, "输入耗尽")
        text = self.inputs[self.next_input]
        self.next_input += 1
        if not is_integer_text(text) or not INT_MIN <= int(text) <= INT_MAX:
            raise RuntimeFault(line, f"需要 32 位有符号整数，读到“{text}”")
        return int(text)

    # ---------- 条件与表达式 ----------
    def cond(self, c, frame):
        """计算条件，c 是 ("odd", e) 或 ("rel", 运算符, 左, 右)。"""
        if c[0] == "odd":
            return self.eval(c[1], frame) % 2 != 0
        a = self.eval(c[2], frame)
        b = self.eval(c[3], frame)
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

    def eval(self, e, frame):
        """计算表达式的值，每一步运算都按 32 位回绕。"""
        tag = e[0]
        if tag == "num":
            return e[1]
        if tag == "var":
            sym = e[1]
            return owner_frame(frame, sym).slots[sym.index]
        if tag == "neg":
            return wrap32(-self.eval(e[1], frame))
        # ("bin", 运算符, 左, 右, 行号)：先算左边再算右边
        op = e[1]
        a = self.eval(e[2], frame)
        b = self.eval(e[3], frame)
        if op == "+":
            return wrap32(a + b)
        if op == "-":
            return wrap32(a - b)
        if op == "*":
            return wrap32(a * b)
        if b == 0:
            raise RuntimeFault(e[4], "除数为零")
        return divide(a, b)
