"""固定种子的 96 个四元式程序，对拍 Python 预言值与两档 P-code 输出。"""
import argparse
import operator
from pathlib import Path
from random import Random
import subprocess
from tempfile import TemporaryDirectory

OPS = {"+": operator.add, "-": operator.sub, "*": operator.mul,
       "<>": operator.ne, "<=": operator.le}

def wrap(n):
    return (n + 2**31) % 2**32 - 2**31

def make_program(rng):
    env, code, output = {}, [], []
    names = ["x", "y", "z"]
    def emit(op, a="-", b="-", dst="-"):
        i = len(code)
        code.append(f"{i} {i+1} {op} {a} {b} {dst}")
    def new_temp():
        name = "%t" + str(len(names) - 3)
        names.append(name)
        return name
    for name in names:
        env[name] = rng.randrange(-100, 100)
        emit(":=", env[name], "-", name)
    for _ in range(25):
        left = rng.choice(names)
        right = rng.randrange(-30, 30)
        op = rng.choice(list(OPS))
        dest = new_temp() if rng.random() < .7 else rng.choice(names[:3])
        env[dest] = wrap(OPS[op](env[left], right))
        emit(op, left, right, dest)
        if rng.random() < .25:
            emit("storeidx", "arr", 0, dest)
            env["arr[0]"] = env[dest]
        if rng.random() < .14 and "arr[0]" in env:
            temp = new_temp()
            env[temp] = env["arr[0]"]
            emit("loadidx", "arr", 0, temp)
        if rng.random() < .2:
            emit("write", dest)
            output.append(env[dest])
    for name in names:
        emit("write", name)
        output.append(env[name])
    emit("ret")
    source = "proc main -\nlocal x\nlocal y\nlocal z\nlocal arr 2\n" + "\n".join(code) + "\nend\n"
    return source, output

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pl0", type=Path)
    parser.add_argument("--seed", type=int, default=9817)
    args = parser.parse_args()
    rng = Random(args.seed)
    with TemporaryDirectory() as directory:
        ir = Path(directory) / "generated.ir"
        for case in range(96):
            src, expected = make_program(rng)
            ir.write_text(src, encoding="utf-8")
            for level in ("-O0", "-O2"):
                run = subprocess.run([str(args.pl0.resolve()), "run", str(ir), level],
                                     text=True, capture_output=True, timeout=10)
                if run.returncode or list(map(int, run.stdout.split())) != expected:
                    raise AssertionError(f"seed={args.seed}, case={case}, {level}\n{src}\n"
                                         f"expected={expected}\nactual={run.stdout}\n{run.stderr}")
    print(f"PASS seed={args.seed}，96 个程序，-O0/-O2 共 192 次独立输出对拍")

if __name__ == "__main__":
    main()
