"""
程序名：lexer.py
所属模块：正确性验证——参考解释器（C 负责）
功能：词法分析。按 docs/language-spec.md §1 的严格模式逐个字符扫描，最长匹配，
      把源程序切成单词。和 C++ 的词法分析器分开写，只用来给出标准答案。
对应课件：词法分析（状态转换图、最长匹配）
主要函数：tokenize       把源程序切成单词列表
          Scanner        记住扫描到的位置（下标、行、列）
输入：源程序字符串；comments 为 True 时允许 { }、(* *)、// 三种注释（--ext=comment）
输出：Token 列表，最后一个是 eof；词法错误写进 diags
作者：刘通良（C）    日期：2026-12-14
"""

KEYWORDS = {
    "program", "const", "var", "procedure", "begin", "end", "if", "then", "else",
    "while", "do", "call", "read", "write", "odd",
}
INT32_MAX = 2**31 - 1


class Token:
    """一个单词。

    kind 是种别：ident（标识符）、number（整数）、keyword（关键字）、op（运算符和界符）、eof（文件结尾）。
    关键字和运算符的 text 就是它本身，比如 "begin"、":="。
    """

    def __init__(self, kind, text, line, col, value=0):
        self.kind = kind
        self.text = text
        self.line = line
        self.col = col
        self.value = value  # 整数的值，只有 number 用


class Scanner:
    """扫描位置：下标 i，以及它对应的行号和列号。"""

    def __init__(self, source):
        self.source = source
        self.i = 0
        self.line = 1
        self.col = 1

    def advance(self, k=1):
        """往后走 k 个字符，遇到换行就换到下一行。"""
        for _ in range(k):
            if self.source[self.i] == "\n":
                self.line += 1
                self.col = 1
            else:
                self.col += 1
            self.i += 1


def is_letter(c):
    return c.isascii() and c.isalpha()


def is_digit(c):
    return c.isascii() and c.isdigit()


def tokenize(source, diags, comments=False):
    """
    函数：tokenize
    功能：把源程序切成单词
    输入：source 源程序；diags 诊断列表；comments 是否允许注释
    输出：Token 列表（最后一个是 eof）
    实现思想：看当前字符决定走哪个分支：空白跳过；字母开头读完字母数字串，再查是不是关键字；
              数字开头读完数字串，超过 2147483647 报 E1003；先试两个字符的运算符
              （:= <= >= <>），再试一个字符的；单独的“:”报 E1002；其余是非法字符，
              连在一起的非法字符合成一条 E1001
    """
    tokens = []
    sc = Scanner(source)
    n = len(source)
    while sc.i < n:
        i = sc.i
        c = source[i]
        # 空白
        if c in " \t\r\n":
            sc.advance()
            continue
        start_line = sc.line
        start_col = sc.col
        # 注释（只有打开注释扩展时才认）
        if comments and (c == "{" or source.startswith("(*", i) or source.startswith("//", i)):
            if c == "/":  # 行注释：跳到行尾
                while sc.i < n and source[sc.i] != "\n":
                    sc.advance()
                continue
            if c == "{":
                close = "}"
                end = source.find(close, i + 1)
            else:
                close = "*)"
                end = source.find(close, i + 2)
            if end < 0:
                diags.error(1004, start_line, start_col, "注释未闭合")
                break
            sc.advance(end + len(close) - i)
            continue
        # 标识符或关键字
        if is_letter(c):
            j = i
            while j < n and source[j].isascii() and source[j].isalnum():
                j += 1
            text = source[i:j]
            if text in KEYWORDS:
                tokens.append(Token("keyword", text, start_line, start_col))
            else:
                tokens.append(Token("ident", text, start_line, start_col))
            sc.advance(j - i)
            continue
        # 整数
        if is_digit(c):
            j = i
            while j < n and is_digit(source[j]):
                j += 1
            text = source[i:j]
            value = int(text)
            if value > INT32_MAX:
                diags.error(1003, start_line, start_col, f"整数 {text} 超过 2147483647")
                value = 0
            tokens.append(Token("number", text, start_line, start_col, value))
            sc.advance(j - i)
            continue
        # 两个字符的运算符
        two = source[i:i + 2]
        if two in (":=", "<=", ">=", "<>"):
            tokens.append(Token("op", two, start_line, start_col))
            sc.advance(2)
            continue
        # 一个字符的运算符和界符
        if c in "+-*/=<>(),;":
            tokens.append(Token("op", c, start_line, start_col))
            sc.advance()
            continue
        if c == ":":
            diags.error(1002, start_line, start_col, "孤立的“:”，需要“:=”")
            sc.advance()
            continue
        # 非法字符：连续的非法字符合并成一条诊断
        j = i
        while j < n and not starts_valid(source, j, comments):
            j += 1
        diags.error(1001, start_line, start_col, f"非法字符“{source[i:j]}”")
        sc.advance(j - i)
    tokens.append(Token("eof", "", sc.line, sc.col))
    return tokens


def starts_valid(source, i, comments):
    """第 i 个字符能不能作为一个合法单词（或空白、注释）的开头。"""
    c = source[i]
    if c in " \t\r\n:+-*/=<>(),;" or (c.isascii() and c.isalnum()):
        return True
    return comments and c == "{"
