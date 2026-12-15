"""python3 tools/backend/benchmark.py build/release/bin/pl0。默认与主程序一样使用 rd。"""
import argparse
import os
from pathlib import Path
import platform
import random
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]


def measure(args, input_text=""):
    start = time.perf_counter()
    p = subprocess.run(list(map(str, args)), input=input_text, text=True,
                       capture_output=True, check=True)
    return time.perf_counter()-start, p.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bin", type=Path)
    ap.add_argument("--parser", choices=["rd", "ll1", "slr", "opg", "strict"], default="rd",
                    help="基准使用的解析器，可用 ll1 对照默认的 rd")
    ap.add_argument("--seed", type=int, help="用固定种子随机生成 write 的整数实参")
    ap.add_argument("--lines", type=int, nargs="+", default=[10000, 100000, 1000000])
    opts = ap.parse_args()
    cli = opts.bin.resolve()
    parser = "--parser=" + opts.parser
    measure([cli, "build", ROOT / "examples/fact.pl0", parser])  # 预热，避免首次启动影响第一组
    print("平台", platform.platform(), platform.machine(), flush=True)
    if opts.seed is not None:
        print("随机整数实参，种子", opts.seed, flush=True)
    print("编译吞吐", parser, " 源文件行数   P-code 指令数   秒   行/秒", flush=True)
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        source, pcode = tmp/"scale.pl0", tmp/"program.pcode"
        for n in opts.lines:
            # 每行一个 write，含一个数和一条语句，避免用空白行虚增吞吐。
            if n < 4:
                ap.error("--lines 必须至少为 4")
            rng = random.Random(opts.seed)
            with source.open("w") as s:
                s.write("program scale;\nbegin\n")
                for _ in range(n-4):
                    value = 1 if opts.seed is None else rng.randrange(10)
                    s.write(f"write({value});\n")
                s.write("write(2)\nend\n")
            secs, _ = measure([cli, "build", source, parser, "-o", pcode])
            # 在计时结束后核对实际指令数。每条 write 两条指令，另有 JMP、INT、OPR。
            with pcode.open(encoding="utf-8") as listing:
                count = sum(1 for line in listing if line.strip() and not line.startswith("."))
            if count != 2 * (n - 3) + 3:
                raise ValueError(f"{n} 行源程序实际生成 {count} 条指令")
            memory = ""
            if sys.platform in ("darwin", "linux"):
                import resource
                peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
                mib = peak / (1024 ** 2 if sys.platform == "darwin" else 1024)
                memory = f"  截至本轮子进程峰值 {mib:.1f} MiB"
            print(f"PL/0→P-code {n:10} {count:13} {secs:7.3f} {n/secs:.0f}{memory}", flush=True)
        # 固定目标，不将编译 .wasm / .ll 的时间计入执行比较。
        source.write_text("""program perf;
var i, total
begin
  read(i);
  while i > 0 do begin total := total+i; write(total); i := i-1 end
end
""", encoding="utf-8")
        wasm, ll = tmp/"program.wasm", tmp/"program.ll"
        native = tmp/("native.exe" if os.name=="nt" else "native")
        for target, dest in (("pcode",pcode),("wasm",wasm),("llvm",ll)):
            measure([cli,"build",source,parser,"--target="+target,"-o",dest])
        measure(["clang","-O2",ll,ROOT/"tools/backend/targets_runtime.c","-o",native])
        runs = {"VM": [cli,"exec",pcode],
                "Node/Wasm": ["node",ROOT/"tools/backend/targets_node.mjs",wasm],
                "LLVM/clang -O2": [native]}
        print("执行含进程启动与标准输出，每项三次中位数，已逐行校对",flush=True)
        print("目标            输出行数        秒   输出行/秒",flush=True)
        for n in (1000,10000,50000):
            total = 0
            rows = []
            for i in range(n,0,-1):
                total += i
                rows.append(str(total))
            data = str(n)+"\n"
            for label, cmd in runs.items():
                samples = []
                for _ in range(3):
                    seconds, actual = measure(cmd,data)
                    if actual.splitlines() != rows: raise ValueError(f"输出不一致 {label} {n}")
                    samples.append(seconds)
                t = statistics.median(samples)
                print(f"{label:15} {n:8}  {t:8.4f} {n/t:11.0f}",flush=True)


if __name__ == "__main__":
    main()
