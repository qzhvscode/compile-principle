#!/usr/bin/env python3
"""
程序名：server.py
所属模块：在线工作台（C 负责）
功能：在本机 127.0.0.1 上起一个小 HTTP 服务，给 web/ 下的工作台页面用。
      页面把源程序发过来，这里写进临时文件，调用编译器 pl0 导出四元式、
      优化后的四元式、P-code、符号表和溯源信息；运行时再调用 pl0 trace，
      把 D 的虚拟机逐步轨迹交给页面核对。服务本身不做编译，只转一下手。
对应课件：无（工具）
主要函数：main          解析命令行，启动服务
          find_pl0      在 build/ 下找编译好的 pl0 可执行文件
          run_pl0       调用 pl0，返回退出码、标准输出和标准错误
          api_compile   /api/compile：编译并导出各个视图
          api_trace     /api/trace：用 D 的虚拟机跑一遍，返回逐步轨迹和最终结果
          load_examples /api/examples：列出 tests/cases 里能运行的示例程序
输入：浏览器发来的 JSON 请求
输出：JSON 响应；静态文件 index.html、style.css、js/*.js
用法：python web/server.py [--port 8000] [--pl0 build/mingw/bin/pl0.exe] [--no-browser]
作者：刘通良（C）    日期：2026-12-15
"""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

WEB = Path(__file__).resolve().parent  # web/ 目录
ROOT = WEB.parent  # 仓库根目录
CASES = ROOT / "tests" / "cases"

MAX_SOURCE = 200 * 1024  # 源程序最长 200 KB
MAX_REQUEST = 2 * 1024 * 1024  # 一个请求最大 2 MB（源程序加输入）
MAX_INPUTS = 100000  # 最多输入这么多个数，和 D 的虚拟机的限额一样
TRACE_LIMIT = 20000  # 逐步核对最多看前这么多步，页面那边也只记录这么多步
TIMEOUT = 30  # 调用 pl0 最多等 30 秒

# 静态文件的类型，只发这几种
CONTENT_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
}

# pl0 trace 每一步打印一行，比如：step=3 PC=22 B=0 T=4 LOD 0,3 line=11 quad=2 I=21
TRACE_LINE = re.compile(r"^step=(\d+) PC=(-?\d+) B=(-?\d+) T=(-?\d+) (\S+) (-?\d+),(-?\d+)")

PL0 = None  # 编译器可执行文件的路径，main 里确定


def find_pl0():
    """在 build/*/bin/（cmake --preset）和 build/bin/（cmake -B build）下找 pl0，有好几个就取最新编译的那个。"""
    found = []
    for folder in ["build/*/bin/", "build/bin/"]:
        for name in ["pl0.exe", "pl0"]:
            for path in ROOT.glob(folder + name):
                found.append(path)
    if not found:
        return None
    newest = found[0]
    for path in found:
        if path.stat().st_mtime > newest.stat().st_mtime:
            newest = path
    return newest


CHILD_ENV = None  # 试出来能让 pl0 正常启动的环境变量，第一次调用时确定


def pl0_starts(env):
    """用给定的环境变量运行 pl0 version，看能不能正常启动。"""
    try:
        done = subprocess.run([str(PL0), "version"], capture_output=True, timeout=20, env=env)
    except (OSError, subprocess.TimeoutExpired):
        return False
    return done.returncode == 0


def child_env():
    """给 pl0 子进程用的环境变量。

    一般直接用当前的环境变量。我的电脑上用 msys64 编出来的 pl0.exe，PATH 里先找到
    Git 自带的旧版 libstdc++ 会启动失败，这时依次把环境变量 PL0_MINGW_BIN 指定的目录、
    msys64 的 ucrt64 和 mingw64 放到 PATH 最前面再试。
    """
    global CHILD_ENV
    if CHILD_ENV is not None:
        return CHILD_ENV
    env = dict(os.environ)
    if not pl0_starts(env) and os.name == "nt":
        folders = []
        if os.environ.get("PL0_MINGW_BIN"):
            folders.append(os.environ["PL0_MINGW_BIN"])
        folders.append("C:/msys64/ucrt64/bin")
        folders.append("C:/msys64/mingw64/bin")
        for folder in folders:
            if not Path(folder).is_dir():
                continue
            fixed = dict(env)
            fixed["PATH"] = str(Path(folder)) + os.pathsep + env.get("PATH", "")
            if pl0_starts(fixed):
                env = fixed
                break
    CHILD_ENV = env
    return env


def run_pl0(args, stdin_text=""):
    """调用 pl0，返回 (退出码, 标准输出, 标准错误)。超时、启动不了都算失败。

    程序的输入从标准输入给（pl0 run / trace 没有 --input 时读标准输入）。
    不放在命令行里，是因为 Windows 的命令行最长 32767 个字符，输入 2 万个数就超了（WinError 206）。
    """
    try:
        done = subprocess.run([str(PL0)] + args, input=stdin_text, capture_output=True, text=True,
                              encoding="utf-8", errors="replace", timeout=TIMEOUT,
                              env=child_env())
    except subprocess.TimeoutExpired:
        return -1, "", "pl0 运行超过 %d 秒，已停止" % TIMEOUT
    except OSError as e:
        return -1, "", "无法启动 pl0：%s" % e
    err = done.stderr
    code = done.returncode
    if code not in (0, 1) and not err.strip():
        # pl0 自己出错时退出码是 1 并且会说原因；别的退出码又没有输出，多半是没能启动
        err = "pl0 异常退出，退出码 %d（0x%08X）" % (code, code & 0xFFFFFFFF)
        if code & 0xFFFFFFFF in (0xC0000135, 0xC0000139):
            err += "，多半是找不到 MinGW 的运行库：把 msys64\\ucrt64\\bin 加到 PATH 前面，或者设置环境变量 PL0_MINGW_BIN"
    return code, done.stdout, err


def json_lines(text):
    """从标准错误里挑出 JSON 行（诊断和优化备注都是一行一个 JSON），其余行原样留下。"""
    objects = []
    others = []
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("{"):
            try:
                objects.append(json.loads(line))
                continue
            except ValueError:
                pass
        if line:
            others.append(line)
    return objects, others


def read_request(data):
    """检查请求里的源程序、语言、优化级别和输入，返回 (源程序, 语言, 级别, 输入) 或抛出 ValueError。"""
    if not isinstance(data, dict):
        raise ValueError("请求必须是一个 JSON 对象")
    source = data.get("source", "")
    if not isinstance(source, str) or len(source.encode("utf-8")) > MAX_SOURCE:
        raise ValueError("源程序为空或太长")
    lang = data.get("lang", "pl0")
    if lang not in ("pl0", "cminus"):
        raise ValueError("语言只能是 pl0 或 cminus")
    level = data.get("level", 0)
    if level not in (0, 1, 2):
        raise ValueError("优化级别只能是 0、1、2")
    text = str(data.get("input", ""))
    # 空格、逗号、换行都当分隔符，交给 pl0 时一行一个（从标准输入给）
    tokens = []
    for part in re.split(r"[\s,]+", text):
        if part:
            tokens.append(part)
    if len(tokens) > MAX_INPUTS:
        raise ValueError("输入最多 %d 个数" % MAX_INPUTS)
    return source, lang, level, "\n".join(tokens) + "\n"


def write_source(folder, source, lang):
    """把源程序写进临时目录，返回文件路径。C− 用 .cm 扩展名，pl0 会按扩展名认语言。"""
    name = "prog.cm" if lang == "cminus" else "prog.pl0"
    path = Path(folder) / name
    path.write_text(source, encoding="utf-8", newline="\n")
    return str(path)


def api_compile(data):
    """编译源程序，返回各视图。

    返回的 JSON：ok 是否编译成功；dump 是 pl0 dump --json 的结果；
    stats 有优化前后的四元式条数，remarks 是优化备注；diagnostics 是编译错误和警告。
    """
    source, lang, level, _ = read_request(data)
    views = "quad,opt_quad,pcode,symtab,prov"
    if lang == "cminus":
        views = "quad,opt_quad,pcode,symtab"  # C− 现在没有 prov 视图，页面改用行号联动
    with tempfile.TemporaryDirectory() as folder:
        path = write_source(folder, source, lang)
        code, out, err = run_pl0(["dump", path, "-O%d" % level, "--remarks",
                                  "--what=" + views, "--json"])
    objects, others = json_lines(err)
    result = {"ok": code == 0, "lang": lang, "level": level, "diagnostics": [],
              "remarks": [], "stats": None, "messages": others}
    for obj in objects:
        if "diagnostics" in obj:
            result["diagnostics"] += obj["diagnostics"]
        if "remarks" in obj:
            result["remarks"] = obj["remarks"]
            result["stats"] = {"level": obj.get("level"), "before": obj.get("quads_before"),
                               "after": obj.get("quads_after")}
    if code == 0:
        result["dump"] = json.loads(out)
    return result


def api_trace(data):
    """用 D 的虚拟机运行一遍，给页面做逐步核对。

    records 是前 TRACE_LIMIT 步每一步执行前的 [PC, B, T]；
    final 是 pl0 run --json 给的最终结果（输出、总步数、出错信息）。
    """
    source, lang, level, tokens = read_request(data)
    level_flag = "-O%d" % level
    with tempfile.TemporaryDirectory() as folder:
        path = write_source(folder, source, lang)
        code1, _, err1 = run_pl0(["trace", path, level_flag, "--max-steps=%d" % TRACE_LIMIT], tokens)
        code2, out2, err2 = run_pl0(["run", path, level_flag, "--json"], tokens)
    records = []
    trace_error = ""
    for line in err1.splitlines():
        match = TRACE_LINE.match(line)
        if match:
            records.append([int(match.group(2)), int(match.group(3)), int(match.group(4))])
        elif line.strip():
            trace_error = line.strip()
    final = None
    objects, others = json_lines(out2 + "\n" + err2)
    for obj in objects:
        if "output" in obj or "error" in obj:
            final = obj
    if final is None:
        final = {"error": " ".join(others) or "pl0 run 没有给出结果"}
    return {"records": records, "limit": TRACE_LIMIT, "traceError": trace_error, "final": final}


def load_examples():
    """列出示例程序：examples/fact.pl0 和 tests/cases 里 status 为 active、期望运行（含运行出错）的用例。"""
    examples = []
    fact = ROOT / "examples" / "fact.pl0"
    if fact.is_file():
        examples.append({"group": "贯穿例", "name": "fact", "title": "阶乘（报告贯穿例）",
                         "lang": "pl0", "level": 0, "input": "5",
                         "source": fact.read_text(encoding="utf-8")})
    for meta_path in sorted(CASES.rglob("meta.json")):  # 有的用例在 runtime/backend/ 这样更深的目录里
        try:
            meta = json.loads(meta_path.read_text(encoding="utf-8"))
        except ValueError:
            continue
        if meta.get("status") != "active" or meta.get("expect", "run") not in ("run", "runtime-error"):
            continue  # 编译出错的用例不放进示例；运行出错的放进来，可以看出错时的栈
        lang = meta.get("lang", "pl0")
        source_name = meta.get("source", "prog.pl0")
        source_path = meta_path.parent / source_name
        if not source_path.is_file():
            continue
        level = 0
        for arg in meta.get("args", []):
            if arg in ("-O1", "-O2"):
                level = int(arg[2])
        runs = meta.get("runs", [])
        first_input = runs[0].get("input", "") if runs else ""
        group = meta_path.parent.parent.relative_to(CASES).as_posix()
        examples.append({"group": group, "name": meta_path.parent.name,
                         "title": meta.get("title", meta_path.parent.name), "lang": lang,
                         "level": level, "input": first_input.strip(),
                         "source": source_path.read_text(encoding="utf-8")})
    return examples


class Handler(BaseHTTPRequestHandler):
    """处理浏览器的请求：GET 发静态文件和示例列表，POST 调编译器。"""

    def host_ok(self):
        """只接受地址栏是 127.0.0.1 或 localhost 的请求。

        服务只监听本机，但别的网站可以把自己的域名解析到 127.0.0.1（DNS 重绑定），
        所以还要看 Host；POST 带了 Origin 的话，也必须是本机这个端口。
        """
        port = self.server.server_address[1]
        allowed = ["127.0.0.1:%d" % port, "localhost:%d" % port]
        if self.headers.get("Host", "") not in allowed:
            return False
        origin = self.headers.get("Origin")
        if origin is None:
            return True
        for host in allowed:
            if origin == "http://" + host:
                return True
        return False

    def send_json(self, status, obj):
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def send_static(self, relative):
        # 只发 web/ 目录里的 html、css、js，防止用 ../ 读到别的文件
        path = (WEB / relative).resolve()
        if WEB not in path.parents or path.suffix not in CONTENT_TYPES or not path.is_file():
            self.send_json(404, {"error": "没有这个文件"})  # send_error 的说明写在状态行里，不能有中文
            return
        body = path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", CONTENT_TYPES[path.suffix])
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if not self.host_ok():
            self.send_json(403, {"error": "只能从本机访问"})
            return
        path = self.path.split("?")[0]
        if path == "/api/examples":
            self.send_json(200, {"examples": load_examples()})
        elif path == "/" or path == "/index.html":
            self.send_static("index.html")
        else:
            self.send_static(path.lstrip("/"))

    def do_POST(self):
        if not self.host_ok():
            self.send_json(403, {"error": "只能从本机访问"})
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            length = -1
        if length < 0:
            self.send_json(400, {"error": "请求头 Content-Length 不对"})
            return
        if length > MAX_REQUEST:
            self.send_json(413, {"error": "请求太大"})
            return
        try:
            data = json.loads(self.rfile.read(length).decode("utf-8"))
            if self.path == "/api/compile":
                self.send_json(200, api_compile(data))
            elif self.path == "/api/trace":
                self.send_json(200, api_trace(data))
            else:
                self.send_json(404, {"error": "没有这个接口"})
        except ValueError as e:
            self.send_json(400, {"error": str(e)})

    def log_message(self, fmt, *args):
        # 只打印出错的请求，正常请求不刷屏
        if len(args) > 1 and str(args[1]).startswith(("4", "5")):
            sys.stderr.write("%s\n" % (fmt % args))


def main():
    global PL0
    parser = argparse.ArgumentParser(description="PL/0 编译工作台的本地服务")
    parser.add_argument("--port", type=int, default=8000, help="端口，默认 8000")
    parser.add_argument("--pl0", help="pl0 可执行文件，默认在 build/*/bin/ 或 build/bin/ 下找")
    parser.add_argument("--no-browser", action="store_true", help="不自动打开浏览器")
    args = parser.parse_args()

    PL0 = Path(args.pl0).resolve() if args.pl0 else find_pl0()
    if PL0 is None or not PL0.is_file():
        print("找不到 pl0 可执行文件，请先编译（cmake --build --preset mingw），或用 --pl0 指定。")
        return 1
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    url = "http://127.0.0.1:%d/" % args.port
    print("编译器：%s" % PL0)
    print("工作台：%s    （Ctrl+C 退出）" % url)
    if not args.no_browser:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
