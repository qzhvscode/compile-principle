"""用法：python -m oracle.pl0ref [run] <file.pl0> [--input=文本] [--ext=comment]

在仓库根目录执行。输入默认读标准输入；输出与 `pl0 run` 一致：每个 write 的值一行，
诊断和运行时错误写到标准错误。编译错误或运行时错误时退出码为 1。
命令行里的 -O0/-O1/-O2、--profile=… 等 C++ 编译器选项会被忽略，方便直接复用用例的 args。
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

from . import run_source


def main(argv: list[str] | None = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(prog="python -m oracle.pl0ref", description="PL/0 参考解释器")
    ap.add_argument("words", nargs="+", metavar="[run] file.pl0")
    ap.add_argument("--input", help="输入文本；不给则读标准输入")
    ap.add_argument("--ext", default="", help="逗号分隔的扩展，目前只支持 comment")
    ap.add_argument("--max-steps", type=int, default=10_000_000)
    ap.add_argument("--max-depth", type=int, default=10_000)
    args, _ignored = ap.parse_known_args(argv)

    words = args.words[1:] if args.words[0] == "run" and len(args.words) > 1 else args.words
    extensions = {e for e in args.ext.split(",") if e}
    unsupported = extensions - {"comment"}
    if unsupported:
        print(f"pl0ref：不支持扩展 {', '.join(sorted(unsupported))}", file=sys.stderr)
        return 2
    source = Path(words[0]).read_text(encoding="utf-8")
    input_text = args.input if args.input is not None else sys.stdin.read()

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
