"""从真实会话与 VS Code 调试协议两条路径核验递归阶乘。"""
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BIN = Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "build/debug/bin/pl0").resolve()
IR = ROOT / "examples/backend/factorial.ir"
ADAPTER = Path(sys.argv[2]) if len(sys.argv)>2 else ROOT / "dap/adapter.js"
SOURCE = ROOT / "examples/fact.pl0"

class Debugger:
    def __init__(self):
        self.proc = subprocess.Popen(["node", str(ADAPTER)],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.seq = 0
        self.events = []
    def message(self):
        line = self.proc.stdout.readline()
        assert line.startswith(b"Content-Length: "), line
        n = int(line.split(b":")[1])
        assert self.proc.stdout.readline() == b"\r\n"
        return json.loads(self.proc.stdout.read(n))
    def request(self, command, **args):
        self.seq += 1
        raw = json.dumps({"type": "request", "seq": self.seq, "command": command,
                          "arguments": args}).encode()
        self.proc.stdin.write(f"Content-Length: {len(raw)}\r\n\r\n".encode() + raw)
        self.proc.stdin.flush()
        while True:
            m = self.message()
            if m["type"] == "event":
                self.events.append(m)
                continue
            assert m["request_seq"] == self.seq and m["success"], m
            return m["body"]
    def wait(self, event):
        while True:
            for i, m in enumerate(self.events):
                if m["event"] == event:
                    return self.events.pop(i)["body"]
            msg = self.message()
            assert msg["type"] == "event", msg
            self.events.append(msg)
    def advance(self, how, **args):
        self.request(how, threadId=1, **args)
        return self.wait("stopped")
    def frames(self):
        return self.request("stackTrace", threadId=1)["stackFrames"]
    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=5)

def run(program):
    raw = subprocess.run([str(BIN), "session", str(program), "--input=3"], input="state\n",
                         text=True, capture_output=True, check=True).stdout
    code = json.loads(raw.splitlines()[0])["code"]
    good_lines = {i["line"] for i in code}
    src = SOURCE.read_text(encoding="utf-8").lower().splitlines()
    line = next(n for n, s in enumerate(src, 1) if n in good_lines and "if" in s and "k" in s)
    d = Debugger()
    try:
        assert d.request("initialize", adapterID="pl0-lens")["supportsStepBack"]
        d.request("launch", program=str(program), source=str(SOURCE), pl0=str(BIN), input=[3])
        d.wait("initialized")
        # Windows 上模拟编辑器把盘符和文件名转为另一种大小写。
        path = str(SOURCE)
        source = {"path":path.swapcase() if sys.platform == "win32" else path}
        other = d.request("setBreakpoints", source={"path":path + ".other"},
                          breakpoints=[{"line":line}])
        assert not other["breakpoints"][0]["verified"]
        bps = d.request("setBreakpoints", source=source, breakpoints=[
            {"line":line,"condition":"k == 2"}, {"line":99999}, {"line":line,"condition":"foobar()"}])
        assert [b["verified"] for b in bps["breakpoints"]] == [True, False, False]
        d.request("configurationDone")
        assert d.wait("stopped")["reason"] == "entry"
        assert d.advance("continue")["reason"] == "breakpoint"
        frames = d.frames()
        assert len(frames) == 3 and frames[0]["line"] == line, frames
        assert d.request("evaluate", expression="k",frameId=1)["result"] == "2"
        refs = d.request("scopes", frameId=1)["scopes"][0]["variablesReference"]
        assert d.request("variables",variablesReference=refs)["variables"]
        info = d.request("dataBreakpointInfo",variablesReference=refs,name="k")
        assert int(info["dataId"]) == 12, info
        # 设置和取消地址观察点，并确认改值立即体现在当前帧。
        assert d.request("setDataBreakpoints",breakpoints=[{"dataId":info["dataId"]}])["breakpoints"][0]["verified"]
        d.request("setDataBreakpoints",breakpoints=[])
        d.request("setVariable",variablesReference=refs,name="k",value="4")
        assert d.request("evaluate",expression="k",frameId=1)["result"] == "4"
        d.request("setVariable",variablesReference=refs,name="k",value="2")
        d.request("setBreakpoints",source=source,breakpoints=[])
        d.advance("stepIn",granularity="instruction")
        d.advance("stepBack",granularity="instruction")
        assert d.request("evaluate",expression="k",frameId=1)["result"] == "2"
        d.advance("stepOut")
        assert len(d.frames()) == 2
        # main.r 的写观察点命中后继续到结束；然后反向运行回到 k==2 的源码断点。
        root = d.frames()[-1]["id"]
        r_ref = d.request("scopes",frameId=root)["scopes"][0]["variablesReference"]
        addr = d.request("dataBreakpointInfo",variablesReference=r_ref,name="r")["dataId"]
        d.request("setDataBreakpoints",breakpoints=[{"dataId":addr}])
        watch = d.advance("continue")
        assert watch["reason"] == "data breakpoint", watch
        d.request("setDataBreakpoints",breakpoints=[])
        d.advance("next")
        d.advance("continue")
        output = [e["body"]["output"] for e in d.events if e["event"]=="output"]
        assert "6\n" in output, output
        d.request("setBreakpoints",source=source,breakpoints=[{"line":line,"condition":"k == 2"}])
        assert d.advance("reverseContinue")["reason"]=="breakpoint"
        assert d.request("evaluate",expression="k",frameId=1)["result"]=="2"
        d.request("disconnect")
        d.wait("terminated")
    finally:
        d.close()
    print("PASS: DAP 真实阶乘会话、源码/条件断点、栈与变量、改值、前进后退和反向断点")
if __name__ == "__main__":
    run(IR)
    run(SOURCE)
