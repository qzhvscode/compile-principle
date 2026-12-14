"""python3 tools/backend/benchmark.py build/debug/bin/pl0。三个目标在同一输入上逐行核对后再计时。"""
import argparse
import os
from pathlib import Path
import platform
import statistics
import subprocess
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
    ap.add_argument("--lines", type=int, nargs="+", default=[10000, 100000, 1000000])
    opts = ap.parse_args()
    cli = opts.bin.resolve()
    print("平台", platform.platform(), platform.machine(), flush=True)
    print("编译吞吐   源文件行数   四元式行数   秒   行/秒", flush=True)
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        source, pcode = tmp/"scale.pl0", tmp/"program.pcode"
        for n in opts.lines:
            # 每行一个 write，含一个数和一条语句，避免用空白行虚增吞吐。
            if n < 4:
                ap.error("--lines 必须至少为 4")
            with source.open("w") as s:
                s.write("program scale;\nbegin\n")
                for _ in range(n-4):
                    s.write("write(1);\n")
                s.write("write(2)\nend\n")
            secs, _ = measure([cli,"build",source,"-o",pcode])
            print(f"PL/0→P-code {n:10} {n-2:10} {secs:7.3f} {n/secs:.0f}",flush=True)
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
            measure([cli,"build",source,"--target="+target,"-o",dest])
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
