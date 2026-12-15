"""用参考解释器核对 VM、Wasm 和可选的 LLVM。用法见 docs/report/D/targets.md。"""
import argparse
import json
import re
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from oracle.check_cases import CASES, supported
from oracle.pl0ref import RuntimeFault, compile_source
from oracle.pl0ref.interpreter import Interpreter


class Reference(Interpreter):
    """只计成功读入的整数。输入耗尽、非法整数本身不计数。"""
    inputs_read = 0

    def read(self, line):
        value = super().read(line)
        self.inputs_read += 1
        return value


def run(*args, data=""):
    return subprocess.run(args, input=data, capture_output=True, encoding="utf-8", timeout=30)


def require(ok, message):
    if not ok:
        raise ValueError(message)


def fault(message, line):
    if "数组下标越界" in message or "array index out of bounds" in message:
        return ("bounds", line)
    if "除数为零" in message or "division by zero" in message:
        return ("division", line)
    if any(s in message for s in ("输入耗尽", "32 位有符号整数", "expected int32 input")):
        return ("input", line)
    raise ValueError("未识别的运行错误 " + message)


def reference(program, data):
    ref = Reference(program, data)
    error = None
    try:
        ref.run()
    except RuntimeFault as e:
        error = fault(e.message, e.line)
    return ref.output, ref.inputs_read, error


def vm_result(p):
    if p.returncode == 0:
        result = json.loads(p.stdout)
        error = None
    else:
        require(p.returncode == 1 and not p.stdout, p.stderr)
        result = json.loads(p.stderr.splitlines()[-1])
        match = re.match(r"E5000 PC=\d+ line=(\d+) (.+)", result.get("error", ""))
        require(match, p.stderr)
        error = fault(match[2], int(match[1]))
    return result["output"], result["inputsRead"], error


def target_result(p):
    # 不管运行是否成功，宿主均报告已读整数数目。错误前已输出的行也必须一致。
    stats = next((json.loads(s) for s in p.stderr.splitlines() if s.startswith("{")), None)
    require(stats is not None, p.stderr)
    error = None
    if p.returncode:
        match = re.search(r"PC=\d+ line (\d+): (.+)", p.stderr)
        require(p.returncode == 1 and match, p.stderr)
        error = fault(match[2], int(match[1]))
    return [int(s) for s in p.stdout.splitlines()], stats["inputsRead"], error


def is_cminus(meta):
    return meta.get("lang") == "cminus" or meta.get("source", "").endswith(".cm")


def check_case(opts, folder, meta, work):
    src = folder / meta.get("source", "prog.pl0")
    args = [a for a in meta.get("args", []) if a not in ("-O0", "-O1", "-O2")]
    cm = is_cminus(meta)
    if cm:
        if src.suffix != ".cm" and "--lang=cminus" not in args:
            args.append("--lang=cminus")
    else:
        ok, comments = supported(args)
        require(ok, f"参考解释器暂不支持 {args}")
        program, diags = compile_source(src.read_text(encoding="utf-8"), comments)
    expected = meta.get("expect", "run")
    if expected == "compile-error":
        codes = set(meta.get("diags", []))
        if not cm:
            require(program is None and codes <= {d.code for d in diags}, "参考解释器编译诊断不符")
        dest = work / "invalid.wasm"
        p = run(opts.pl0, "build", src, *args, "-O2", "--target=wasm", "-o", dest)
        require(p.returncode == 1 and not dest.exists() and " error E" in p.stderr
                and all(f"E{c}" in p.stderr for c in codes), p.stderr)
        return 0
    # C− 没有 Python 参考解释器，先按用例期望检查 -O0，再比较其他后端。
    levels = ("-O0", "-O1", "-O2")
    if cm:
        for level in levels:
            p = run(opts.pl0, "build", src, *args, level, "-o", work / (level + ".pcode"))
            require(p.returncode == 0, p.stderr)
    else:
        require(program is not None, diags)
    targets = {}
    for mode in (("chain",) if cm else ("chain", "lambda")):
        for kind in (("wasm", "llvm") if opts.llvm else ("wasm",)):
            dest = work / f"{mode}.{kind}"
            p = run(opts.pl0, "build", src, *args, "-O2", "--target=" + kind, "--nonlocal=" + mode, "-o", dest)
            require(p.returncode == 0 and dest.is_file(), p.stderr)
            if kind == "wasm":
                cmd = ["node", ROOT / "tools/backend/targets_node.mjs", dest, "--stats"]
            else:
                native = work / (mode + (".exe" if sys.platform == "win32" else ".out"))
                p = run("clang", "-O2", "-x", "ir", dest, "-x", "c", "-DPL0_TEST_STATS",
                        ROOT / "tools/backend/targets_runtime.c", "-o", native)
                require(p.returncode == 0, p.stderr)
                cmd = [native]
            targets[kind + "/" + mode] = cmd

    # C− 的对照组执行导出的指令，工作台使用的 run 路径也要单独核对。
    def execute(level, mode, data):
        flags = ["--nonlocal=" + mode, "--json"]
        got = vm_result(run(opts.pl0, "run", src, *args, level, *flags, data=data))
        if cm:
            exported = vm_result(run(opts.pl0, "exec", work / (level + ".pcode"), *flags, data=data))
            require(got == exported, f"{level}/{mode} 直接运行 {got}，导出后执行 {exported}")
        return got

    runs = meta.get("runs") or [{}]
    for row in runs:
        data = row.get("input", "")
        want = execute("-O0", "chain", data) if cm else reference(program, data)
        require((want[2] is not None) == (expected == "runtime-error"), f"基准运行状态异常 {want}")
        if expected == "run":
            require(want[0] == [int(s) for s in row.get("output", "").splitlines()], f"用例期望不符 {want}")
        elif "outputBeforeError" in row:
            partial = [int(s) for s in row["outputBeforeError"].splitlines()]
            require(want == (partial, row["inputsRead"], (row["fault"], row["line"])),
                    f"出错前的输入输出或错误位置不符 {want}")
        for level in levels:
            for mode in ("chain", "display"):
                if cm and level == "-O0" and mode == "chain":
                    continue
                got = execute(level, mode, data)
                require(got == want, f"{level}/{mode} 输入 {data!r}，实际 {got}，参考 {want}")
        for name, cmd in targets.items():
            got = target_result(run(*cmd, data=data))
            require(got == want, f"{name} 输入 {data!r}，实际 {got}，参考 {want}")
    return len(runs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pl0", type=Path)
    parser.add_argument("--llvm", action="store_true", help="另外用 clang 编译 LLVM IR")
    parser.add_argument("-k", default="", help="只测试相对路径含指定文本的用例")
    opts = parser.parse_args()
    opts.pl0 = opts.pl0.resolve()
    sys.setrecursionlimit(30000)  # 覆盖 runtime/deep_recursion 的千层递归。
    cases, runs = Counter(), Counter()
    cm_cases = 0
    failures = 0
    for path in sorted(CASES.rglob("meta.json")):
        name = path.parent.relative_to(CASES).as_posix()
        meta = json.loads(path.read_text(encoding="utf-8"))
        if meta["status"] != "active" or opts.k not in name:
            continue
        try:
            with tempfile.TemporaryDirectory() as tmp:
                count = check_case(opts, path.parent, meta, Path(tmp))
        except (ValueError, KeyError, IndexError, OSError, subprocess.TimeoutExpired) as e:
            print(f"FAIL {name} {e}", flush=True)
            failures += 1
            continue
        kind = meta.get("expect", "run")
        cases[kind] += 1
        cm_cases += is_cminus(meta)
        runs[kind] += count
        print(f"PASS {name} {kind} {count}", flush=True)
    if not cases:
        parser.error("没有成功核对任何 active 用例")
    if sum(cases.values()) > cm_cases:
        print("PL/0 参考解释器 / VM -O0,-O1,-O2 × chain,display / Wasm -O2 × chain,lambda"
              + (" / LLVM -O2 × chain,lambda" if opts.llvm else ""))
    if cm_cases:
        print(f"其中 C− {cm_cases} 个，按用例期望和 P-code 核对，真实目标仅用 chain，无 PL/0 参考解释器。")
    print(f"通过 {sum(cases.values())} 个用例，失败 {failures} 个。编译拒绝 {cases['compile-error']} 个，"
          f"正常运行 {runs['run']} 组，运行时错误 {runs['runtime-error']} 组。")
    return int(failures != 0)


if __name__ == "__main__":
    sys.exit(main())
