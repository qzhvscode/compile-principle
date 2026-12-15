"""python3 tests/backend/package_release.py build/release/bin/pl0"""
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch
from zipfile import ZipFile

script = str(Path(__file__).resolve().parents[2] / "tools/backend/package_release.py")
cli = str(Path(sys.argv[1]).resolve())
run = subprocess.run


def fail_check(command, **kwargs):
    # 样例编译照常执行，只让解压后的自检失败。
    if any(str(arg).endswith(("self-check.cmd", "self-check.command")) for arg in command):
        return subprocess.CompletedProcess(command, 1, b"FAIL fact.pl0")
    return run(command, **kwargs)


with TemporaryDirectory(prefix="PL0 发布 ") as folder:
    output = Path(folder) / "backend.zip"
    for previous in (None, b"previous"):
        if previous:
            output.write_bytes(previous)
        args = [script, cli, str(output)]
        with patch.object(sys, "argv", args), patch.object(subprocess, "run", fail_check):
            try:
                runpy.run_path(script, run_name="__main__")
            except ValueError as error:
                assert "FAIL fact.pl0" in str(error)
            else:
                raise AssertionError("自检失败时仍发布了压缩包")
        assert (output.read_bytes() if output.exists() else None) == previous
        assert set(Path(folder).iterdir()) == ({output} if previous else set())

    run([sys.executable, script, cli, str(output)], check=True)
    with ZipFile(output) as archive:
        assert not archive.testzip() and "examples/fact.pl0" in archive.namelist()
    assert set(Path(folder).iterdir()) == {output}
    print("PASS package: failed checks preserve old files, successful checks replace them")
