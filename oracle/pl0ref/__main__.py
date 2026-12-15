"""
程序名：pl0ref（__main__.py）
所属模块：正确性验证——参考解释器（C 负责）
功能：参考解释器的命令行入口，输出格式和 `pl0 run` 一样，方便直接对比。
对应课件：无（验证工具）
主要函数：main  解析命令行参数，运行程序，打印结果
输入：命令行参数；输入默认从标准输入读
输出：标准输出每个 write 的值一行；诊断和运行时错误写到标准错误；
      编译错误或运行时错误时退出码为 1
作者：刘通良（C）    日期：2026-12-14

用法（在仓库根目录执行）：
    python -m oracle.pl0ref [run] <file.pl0> [--input=文本] [--ext=comment]
命令行里的 -O0/-O1/-O2、--profile=… 等 C++ 编译器的选项会被忽略，方便直接用用例里的 args。
"""

import argparse
import sys

from . import run_source


def main(argv=None):
    if hasattr(sys.stdout, "reconfigure"):  # Windows 控制台默认不是 UTF-8，改一下
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(prog="python -m oracle.pl0ref", description="PL/0 参考解释器")
    ap.add_argument("words", nargs="+", metavar="[run] file.pl0")
    ap.add_argument("--input", help="输入文本；不给则读标准输入")
    ap.add_argument("--ext", default="", help="逗号分隔的扩展，目前只支持 comment")
    ap.add_argument("--max-steps", type=int, default=10_000_000)
    ap.add_argument("--max-depth", type=int, default=10_000)
    args, _ignored = ap.parse_known_args(argv)  # 不认识的选项忽略

    words = args.words
    if words[0] == "run" and len(words) > 1:  # 第一个词可以写 run，也可以不写
        words = words[1:]
    extensions = set()
    for e in args.ext.split(","):
        if e:
            extensions.add(e)
    unsupported = extensions - {"comment"}
    if unsupported:
        print(f"pl0ref：不支持扩展 {', '.join(sorted(unsupported))}", file=sys.stderr)
        return 2
    with open(words[0], encoding="utf-8") as f:
        source = f.read()
    if args.input is not None:
        input_text = args.input
    else:
        input_text = sys.stdin.read()

    result = run_source(source, input_text, comments="comment" in extensions,
                        max_steps=args.max_steps, max_depth=args.max_depth)
    for d in result.diags:
        print(d, file=sys.stderr)
    for v in result.output:
        print(v)
    if result.fault is not None:
        print(result.fault, file=sys.stderr)
    return result.exit_code


if __name__ == "__main__":
    sys.exit(main())
