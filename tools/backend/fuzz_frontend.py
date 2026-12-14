"""从仓库根目录运行 python3 tools/backend/fuzz_frontend.py；语料变异在临时目录完成。"""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as temp:
    scratch = Path(temp)
    corpus = scratch / "corpus"
    corpus.mkdir()
    for source in (root / "examples").rglob("*.pl0"):
        shutil.copy(source, corpus)
    program = scratch / "frontend-fuzz"
    sources = [root / f for f in ("src/backend/strict_source.cpp","src/backend/backend.cpp","src/vm/vm.cpp","src/core/contracts.cpp")]
    library = os.getenv("LIBFUZZER_ARCHIVE")
    mode = "fuzzer-no-link" if library else "fuzzer"
    subprocess.run([os.getenv("CXX", "clang++"), "-std=c++20", "-O1", "-g",
                    f"-fsanitize={mode},address,undefined", "-fno-sanitize-recover=all",
                    "-I", root / "include", root / "tests/backend/fuzz_frontend.cpp", *sources, *([library] if library else []),
                    "-o", program], check=True)
    result = subprocess.run([program, corpus, "-runs=10000", "-seed=20261212",
                             "-max_len=4096", "-max_total_time=120"], cwd=scratch,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    log = result.stdout.splitlines()
    if result.returncode:
        raise SystemExit("\n".join(log[-80:]))
    for line in log:
        if "DONE" in line or "Done " in line:
            print(line)
