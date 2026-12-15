"""用法：python3 tests/backend/targets_check.py build/debug/bin/pl0。依赖 Node 和支持 opaque pointer 的 clang。"""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
CLI = Path(sys.argv[1]).resolve()


def run(*args, data="", success=True):
    p = subprocess.run([str(x) for x in args], input=data, capture_output=True,
                       text=True, timeout=20)
    if (p.returncode == 0) != success:
        raise RuntimeError(f"{args}\n{p.stdout}\n{p.stderr}")
    return p


def main():
    count = 0
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        edge = work / "edges.ir"
        edge.write_text("""proc main -
1 2 + 2147483647 1 %wrap
2 2 write %wrap - -
3 3 / -2147483648 -1 %div
4 3 write %div - -
5 4 mod -2147483648 -1 %rem
6 4 write %rem - -
7 5 / -7 3 %trunc
8 5 write %trunc - -
9 6 odd -3 - %odd
10 6 write %odd - -
11 7 ret - - -
end
""")
        trap = work / "errors.ir"
        trap.write_text("""proc main -
local x
local a 2
1 27 read - - x
2 28 / 1 x %val
3 29 storeidx a x %val
4 30 ret - - -
end
""")
        bad_slot = work / "slot.pcode"
        bad_slot.write_text(".proc 0 0 3 main\nINT 0 3 11 -1\nLOD 0 9 13 -1\nOPR 0 0 14 -1\n")
        bad_ref = work / "ref.pcode"
        bad_ref.write_text(".proc 0 0 3 main\nINT 0 3 10 -1\nLIT 0 99 14 -1\nLDI 0 0 15 -1\nOPR 0 0 16 -1\n")
        examples = ROOT / "examples/backend"
        programs = [
            (ROOT / "examples/fact.pl0", [("3", "6"), ("0", "1"), ("1", "1"), ("11", "0")]),
            (examples / "captures.ir", [("", "3\n6")]),
            (examples / "references.ir", [("", "20")]),
            (ROOT / "tests/backend/ignored_result.ir", [("", "7")]),
            (edge, [("", "-2147483648\n-2147483648\n0\n-2\n1")]),
            (bad_slot, [("", 13)]), (bad_ref, [("", 15)]),
            (trap, [("0", 28), ("2", 29), ("12x", 27), ("", 27), ("1", "")]),
        ]
        for program, cases in programs:
            for lifted in (False, True):
                strategy = "--nonlocal=lambda" if lifted else "--nonlocal=chain"
                wasm, ll = work / "app.wasm", work / "app.ll"
                native = work / ("app.exe" if sys.platform == "win32" else "app")
                run(CLI, "build", program, "--target=wasm", strategy, "-o", wasm)
                run(CLI, "build", program, "--target=llvm", strategy, "-o", ll)
                run("clang", "-O2", ll, ROOT / "tools/backend/targets_runtime.c", "-o", native)
                for data, expected in cases:
                    good = isinstance(expected, str)
                    a = run("node", ROOT / "tools/backend/targets_node.mjs", wasm, "--stats", data=data, success=good)
                    b = run(native, data=data, success=good)
                    vm = run(CLI, "run", program, "--json", data=data, success=good)
                    if good:
                        reference = json.loads(vm.stdout)
                        assert expected.splitlines() == [str(x) for x in reference["output"]]
                        assert expected == a.stdout.strip() == b.stdout.strip(), (a,b)
                        stats = json.loads(a.stderr)
                        assert stats["steps"] == reference["steps"] and stats["calls"] == reference["calls"]
                        assert stats["hops"] == (0 if lifted else reference["linkHops"])
                    else:
                        assert f"line {expected}:" in a.stderr and f"line {expected}:" in b.stderr
                        assert f"line={expected} " in vm.stderr
                    count += 1
    print(f"PASS {count} VM / WebAssembly / LLVM comparisons")


if __name__ == "__main__":
    main()
