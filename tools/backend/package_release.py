"""把已编译的 PL/0 后端、阶乘样例和 VS Code 调试扩展放在同一个目录包中。"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from zipfile import ZIP_DEFLATED, ZipFile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binary", type=Path, help="本机可运行的 pl0 或 pl0.exe")
parser.add_argument("output", type=Path, help="输出 ZIP")
args = parser.parse_args()

root = Path(__file__).resolve().parents[2]
cli = args.binary.resolve()
fact = root / "examples/fact.pl0"
result = subprocess.run([str(cli), "run", str(fact), "--input=3"],
                        capture_output=True, text=True, check=True)
if result.stdout.strip() != "6":
    sys.exit(f"阶乘样例输出异常：{result.stdout!r}")

dap = root / "dap"
subprocess.run([sys.executable, str(dap / "package_vsix.py")], check=True)
manifest = json.loads((dap / "package.json").read_text(encoding="utf-8"))
extension = dap / f"{manifest['name']}-{manifest['version']}.vsix"
launch = manifest["contributes"]["debuggers"][0]["initialConfigurations"][0]
launch["pl0"] = "${workspaceFolder}/bin/pl0"
launch["windows"]["pl0"] = "${workspaceFolder}/bin/pl0.exe"

files = [fact, extension, *sorted((root / "examples/backend").glob("*")),
         *sorted((dap / "panel").glob("*"))]
args.output.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(args.output, "w", ZIP_DEFLATED) as archive:
    archive.write(cli, f"bin/{cli.name}")
    for file in files:
        archive.write(file, file.relative_to(root))
    archive.writestr(".vscode/launch.json", json.dumps(
        {"version": "0.2.0", "configurations": [launch]}, ensure_ascii=False, indent=2))
    archive.writestr("README.txt",
        "PL/0 课程设计 · D 后端（金正扬）\n\n"
        "解压全部文件，在这个目录打开终端。\n"
        "Windows：.\\bin\\pl0.exe run examples/fact.pl0 --input=3\n"
        "macOS / Linux：./bin/pl0 run examples/fact.pl0 --input=3\n"
        "输出应为 6。去掉 --input=3 就可以从键盘输入。\n\n"
        "导出小组四元式和符号表，将 run 及其参数换成下面这一行：\n"
        "dump examples/fact.pl0 --what=symtab,xref,quad,backpatch --json -o fact.json\n"
        "核对两种翻译，将参数换成 dump examples/fact.pl0 --profile=advanced --what=bottom_up_equal --json。\n\n"
        "在 VS Code 的扩展菜单选「从 VSIX 安装」，选择 dap 下的 .vsix。\n"
        "用 VS Code 打开解压目录，按 F5 单步看阶乘。\n"
        "用浏览器打开 dap/panel/index.html 可以离线回放同一个样例。\n")
print(args.output)
