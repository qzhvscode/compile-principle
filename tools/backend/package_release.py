"""把已编译的 PL/0 后端、阶乘样例和 VS Code 调试扩展放在同一个目录包中。"""
import argparse
import base64
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binary", type=Path, help="本机可运行的 pl0 或 pl0.exe")
parser.add_argument("output", type=Path, help="输出 ZIP")
args = parser.parse_args()

root = Path(__file__).resolve().parents[2]
cli = args.binary.resolve()
fact = root / "examples/fact.pl0"
loop = root / "tests/cases/opt/licm_header/prog.pl0"


def run(*args):
    return subprocess.run([str(cli), *map(str, args)], cwd=root, capture_output=True,
                          text=True, encoding="utf-8", check=True)


def build_demo():
    samples = {}
    for n, expected in [(3, 6), (5, 120), (8, 40320)]:
        modes = {mode: json.loads(run("run", fact, "--nonlocal=" + mode, f"--input={n}", "--json").stdout)
                 for mode in ("chain", "display")}
        if any(row["output"] != [expected] for row in modes.values()):
            raise ValueError(f"阶乘样例输入 {n}，期望 {expected}")
        samples[n] = modes

    levels = []
    for level in range(3):
        result = run("run", loop, f"-O{level}", "--input=3", "--json", "--remarks")
        stats = json.loads(result.stdout)
        if stats["output"] != [6]:
            raise ValueError(f"循环样例 -O{level} 输出异常")
        levels.append({**stats, **json.loads(result.stderr)})
    with TemporaryDirectory() as folder:
        wasm = Path(folder) / "fact.wasm"
        run("build", fact, "--target=wasm", "--nonlocal=lambda", "-o", wasm)
        module = base64.b64encode(wasm.read_bytes()).decode("ascii")
    data = json.dumps({"samples": samples, "levels": levels, "wasm": module}, ensure_ascii=False)
    template = Path(__file__).with_name("course_demo.html").read_text(encoding="utf-8")
    return template.replace("__PL0_DEMO_DATA__", data.replace("<", "\\u003c"))


demo = build_demo()

dap = root / "dap"
subprocess.run([sys.executable, str(dap / "package_vsix.py")], check=True)
manifest = json.loads((dap / "package.json").read_text(encoding="utf-8"))
extension = dap / f"{manifest['name']}-{manifest['version']}.vsix"
launch = manifest["contributes"]["debuggers"][0]["initialConfigurations"][0]
launch["pl0"] = "${workspaceFolder}/bin/pl0"
launch["windows"]["pl0"] = "${workspaceFolder}/bin/pl0.exe"

files = [fact, extension, root / "grammar/pl0.grammar", *sorted((root / "examples/backend").glob("*")),
         *sorted((dap / "panel").glob("*"))]
args.output.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(args.output, "w", ZIP_DEFLATED) as archive:
    archive.write(cli, f"bin/{cli.name}")
    for file in files:
        archive.write(file, file.relative_to(root))
    archive.write(loop, "examples/licm_header.pl0")
    archive.writestr("演示.html", demo)
    archive.writestr(".vscode/launch.json", json.dumps(
        {"version": "0.2.0", "configurations": [launch]}, ensure_ascii=False, indent=2))
    archive.writestr("README.txt",
        "PL/0 课程设计 · D 后端（金正扬）\n\n"
        "双击「演示.html」查看三种寻址方法与循环优化。可直接离线运行。\n"
        "要在终端复现，请进入同时含有 bin 和 examples 的目录。\n"
        "Windows：.\\bin\\pl0.exe run examples/fact.pl0 --input=3\n"
        "macOS / Linux：./bin/pl0 run examples/fact.pl0 --input=3\n"
        "输出应为 6。去掉 --input=3 就可以从键盘输入。\n\n"
        "导出小组四元式和符号表，将 run 及其参数换成下面这一行：\n"
        "dump examples/fact.pl0 --what=symtab,xref,quad,backpatch --json -o fact.json\n"
        "核对两种翻译，将参数换成 dump examples/fact.pl0 --profile=advanced --what=bottom_up_equal --json。\n\n"
        "核对循环优化：run examples/licm_header.pl0 --input=3 -O2 --remarks --json\n"
        "查看递归地址：explain examples/fact.pl0 --at 6:8 --input=3\n\n"
        "在 VS Code 的扩展菜单选「从 VSIX 安装」，选择 dap 下的 .vsix。\n"
        "用 VS Code 打开解压目录，按 F5 单步看阶乘。\n"
        "用浏览器打开 dap/panel/index.html 可以离线回放同一个样例。\n")
print(args.output)
