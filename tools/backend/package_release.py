"""把已编译的 PL/0 后端、阶乘样例和 VS Code 调试扩展放在同一个目录包中。"""
import argparse
import base64
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

# Windows 重定向日志时可能使用 cp1252，打印中文会让已通过的自检报错。
if not sys.stdout.isatty():
    sys.stdout.reconfigure(encoding="utf-8")

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binary", type=Path, help="本机可运行的 pl0 或 pl0.exe")
parser.add_argument("output", type=Path, help="输出 ZIP")
parser.add_argument("--windows-exe", type=Path, help="交叉打包时放入的 Windows 程序，演示数据仍由本机生成")
args = parser.parse_args()

root = Path(__file__).resolve().parents[2]
cli = args.binary.resolve()
binary = args.windows_exe or cli
windows = binary.suffix.lower() == ".exe"
if args.windows_exe and not windows:
    parser.error("--windows-exe 应指向 Windows .exe")
fact = root / "examples/fact.pl0"
loop = root / "tests/cases/opt/licm_header/prog.pl0"
ignored = root / "tests/backend/ignored_result.ir"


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


def add_self_check(archive):
    # 打包前检查本机版本，解压后用同一组命令检查包内程序。
    checks = [
        (fact, "fact.pl0", "--input=5", "120"),
        (loop, "licm_header.pl0", "--input=3 -O2", "6"),
        (ignored, "ignored_result.ir", "-O2 --max-stack=9", "7"),
    ]
    lines = (['@echo off', 'setlocal', 'pushd "%~dp0" || exit /b 1'] if windows else
             ['#!/bin/sh', 'set -eu', 'cd "$(dirname "$0")"'])
    for src, name, options, expected in checks:
        result = run("run", src, *options.split())
        if result.stdout.splitlines() != [expected]:
            raise ValueError(f"{name} 输出错误 {result.stdout!r}")
        command = f"run examples/{name} {options}"
        if windows:
            lines += [
                f'powershell.exe -NoProfile -NonInteractive -Command "$r = @(& .\\bin\\pl0.exe {command}); '
                f"if ($LASTEXITCODE -ne 0 -or $r.Count -ne 1 -or $r[0] -ne '{expected}') {{exit 1}}\"",
                f'if errorlevel 1 (echo FAIL {name} & goto fail)',
            ]
        else:
            lines += [f'result=$(./bin/pl0 {command})',
                      f'[ "$result" = "{expected}" ] || {{ echo "FAIL {name} $result"; exit 1; }}']
        lines.append(f'echo PASS {name} = {expected}')
    lines.append("echo 3/3 PASS")
    if windows:
        lines += ["popd", 'if /i not "%~1"=="--quiet" pause', "exit /b 0", ":fail", "popd",
                  'if /i not "%~1"=="--quiet" pause', "exit /b 1"]
        archive.writestr("self-check.cmd", "\r\n".join(lines) + "\r\n")
    else:
        info = ZipInfo("self-check.command")
        info.create_system = 3
        info.external_attr = 0o100755 << 16
        archive.writestr(info, "\n".join(lines) + "\n")


def verify_archive(path):
    # 用成品压缩包自检，避免只在构建目录里能跑，或漏打脚本与样例。
    with TemporaryDirectory(prefix="PL0 验收 ") as temp, ZipFile(path) as archive:
        bad = archive.testzip()
        if bad:
            raise ValueError(f"压缩包校验失败 {bad}")
        if args.windows_exe and sys.platform != "win32":
            print("交叉打包仅校验 ZIP，Windows 自检需在目标系统运行")
            return
        archive.extractall(temp)
        if windows:
            command = ["cmd.exe", "/d", "/c", r".\self-check.cmd", "--quiet"]
        else:
            # Python 解压时不会还原 ZIP 中的执行权限，先核对，再按记录恢复。
            for name in ("bin/pl0", "self-check.command"):
                mode = archive.getinfo(name).external_attr >> 16
                if not mode & 0o100:
                    raise ValueError(f"{name} 缺少执行权限")
                (Path(temp) / name).chmod(mode & 0o777)
            command = ["./self-check.command"]
        check = subprocess.run(command, cwd=temp, stdout=subprocess.PIPE, timeout=60)
        if check.returncode or b"3/3 PASS" not in check.stdout.splitlines():
            raise ValueError(f"解压自检失败 {check.stdout!r}")
        print("解压自检 3/3 PASS")
        if windows:
            test = root / "tests/backend/windows_demo.py"
            subprocess.run([sys.executable, str(test), temp], check=True, timeout=120)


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


def write_files(archive):
    archive.write(binary, "bin/pl0.exe" if windows else "bin/pl0")
    for file in files:
        archive.write(file, file.relative_to(root))
    archive.write(loop, "examples/licm_header.pl0")
    archive.write(ignored, "examples/ignored_result.ir")
    add_self_check(archive)
    if windows:
        script = Path(__file__).with_name("demo.cmd").read_text(encoding="utf-8")
        archive.writestr("DEMO.cmd", script.replace("\n", "\r\n"))
    archive.writestr("演示.html", demo)
    archive.writestr(".vscode/launch.json", json.dumps(
        {"version": "0.2.0", "configurations": [launch]}, ensure_ascii=False, indent=2))
    archive.writestr("README.txt",
        "PL/0 课程设计 · D 后端（金正扬）\n\n"
        + ("本包交叉编译，Windows 实机运行待核对。演示数据由本机版生成。\n" if args.windows_exe else "")
        + ("请先全部解压。双击 DEMO.cmd，按 1，输入 3 回车，得到 6。按任意键返回菜单，按 0 退出。\n"
           "按 2 看参数地址，3 对比静态链和 Display，4 对比优化，5 故意越界，6 离线回放。\n"
           "如需检查环境，双击 self-check.cmd 用系统 PowerShell 自检。\n"
           if windows else "运行 ./self-check.command 自检。\n")
        + "自检依次核对阶乘、循环优化和忽略函数返回值，成功显示 3/3 PASS。\n"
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
        "用 VS Code 打开解压目录，打开 examples/fact.pl0，第 6 行加条件断点 k == 1。\n"
        "F5 首次停在入口，再按 F5 命中断点，可看到 B=13、9、5 的三层 fact。\n"
        "加练（在 bin/pl0 或 bin\\pl0.exe 后加下列参数）\n"
        "run examples/backend/outer_access.pl0 --json   输出 42，静态链跳 4 次。\n"
        "run examples/backend/stack_limit.pl0 --max-stack=32   预期第 4 行栈溢出。\n"
        "run examples/backend/partial_output.cm --input=2 --json   预期输出 7 后数组越界。\n"
        "用浏览器打开 dap/panel/index.html 可以离线回放阶乘样例。\n")


# 在输出目录内暂存，测试通过前保留上一次发布的包。
args.output.parent.mkdir(parents=True, exist_ok=True)
with TemporaryDirectory(dir=args.output.parent) as folder:
    candidate = Path(folder) / "backend.zip"
    with ZipFile(candidate, "w", ZIP_DEFLATED) as archive:
        write_files(archive)
    verify_archive(candidate)
    candidate.replace(args.output)
print(args.output)
