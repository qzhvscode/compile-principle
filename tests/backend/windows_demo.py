"""核对已解压 Windows 成品里的演示菜单和 VSIX。"""
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

import debug_protocol as dap


def check_menu(folder):
    # 从包外启动，覆盖中文、空格和当前目录不在包内的情况。
    proc = subprocess.run(["cmd.exe", "/d", "/c", str(folder / "DEMO.cmd"), "--test"],
                          cwd=folder.parent, input=b"3\r\n", capture_output=True, timeout=45)
    text = proc.stdout.decode("utf-8", errors="replace")
    print(text)
    assert proc.returncode == 0, proc.stderr
    assert "6" in text.splitlines() and "递归阶乘" in text
    for base in (5, 9, 13):
        assert f"B={base} addr={base + 3}" in text
    rows = [json.loads(line) for line in text.splitlines() if line.startswith("{")]
    chain, display, plain, opt, ok, error = rows
    assert chain["output"] == display["output"] == [42]
    assert chain["linkHops"] > 0 and display["linkHops"] == 0
    assert plain["output"] == opt["output"] == [6] and opt["steps"] < plain["steps"]
    assert ok["output"] == [7, 10]
    assert error["output"] == [7] and error["inputsRead"] == 1
    assert "line=6 " in error["error"] and "越界" in error["error"]
    print("PASS Windows demo: stdin, frames, nonlocal access, optimization, bounds")


def check_debugger(folder):
    # 使用运行包的配置、程序和 VSIX，避免误用仓库里的副本。
    config = json.loads((folder / ".vscode/launch.json").read_text(encoding="utf-8"))
    launch = config["configurations"][0]
    assert launch["input"] == [3] and launch["stopOnEntry"]
    assert launch["program"] == launch["source"] == "${workspaceFolder}/examples/fact.pl0"
    assert launch["windows"]["pl0"] == "${workspaceFolder}/bin/pl0.exe"
    vsix, = (folder / "dap").glob("*.vsix")
    with TemporaryDirectory(prefix="VSIX 验收 ") as temp:
        with ZipFile(vsix) as archive:
            for name in ("adapter.js", "session.js", "extension.js", "package.json"):
                archive.extract("extension/" + name, temp)
        if not shutil.which("node"):
            print("VSIX checked. Node unavailable, skipped protocol test.")
            return
        dap.BIN = folder / "bin/pl0.exe"
        dap.ADAPTER = Path(temp) / "extension/adapter.js"
        dap.SOURCE = folder / "examples/fact.pl0"
        dap.run(dap.SOURCE)
        print("PASS Windows VSIX: " + vsix.name)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    root = Path(sys.argv[1]).resolve()
    check_menu(root)
    check_debugger(root)
