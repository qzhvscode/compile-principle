"""在本机检查 VM：Clang 消毒器、源码覆盖率、发布配置执行速度。"""
from pathlib import Path
import os
import platform
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
VM = ROOT / "src/vm/vm.cpp"
SUITE = ROOT / "tests/backend/vm_tests.cpp"
CLANG = os.environ.get("CXX", "clang++")


def run(*args, env=None):
    return subprocess.check_output(args, env=env, text=True).strip()


def llvm(tool):
    return shutil.which(tool) or run("xcrun", "--find", tool)


def main():
    print(platform.platform(), platform.machine())
    print(run(CLANG, "--version").splitlines()[0])
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        suite = tmp / "tests"
        common = [CLANG, "-std=c++20", "-Wall", "-Wextra", "-Wpedantic", "-I", ROOT/"include", ROOT/"src/core/contracts.cpp", VM]
        run(*common, SUITE, "-O1", "-g", "-fsanitize=address,undefined",
            "-fno-sanitize-recover=all", "-o", suite)
        print("ASan + UBSan:", run(suite))
        run(*common, SUITE, "-O0", "-fprofile-instr-generate", "-fcoverage-mapping", "-o", suite)
        raw = tmp / "default.profraw"
        print("Coverage suite:", run(suite, env={**os.environ, "LLVM_PROFILE_FILE": str(raw)}))
        profile = tmp / "tests.profdata"
        run(llvm("llvm-profdata"), "merge", "-sparse", raw, "-o", profile)
        print(run(llvm("llvm-cov"), "report", suite, "-instr-profile", profile, VM))
        bench = tmp / "bench"
        run(*common, ROOT / "tests/backend/vm_bench.cpp", "-O2", "-o", bench)
        print("VM benchmark (-O2, direct C++ API)")
        print(run(bench))


if __name__ == "__main__":
    main()
