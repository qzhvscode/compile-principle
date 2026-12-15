"""D 后端合规和联调回归。用独立手算值、实际编译本体和两个虚拟机访问模式交叉核对。"""
import json
import pathlib
import random
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
EX = ROOT / "examples/backend"
BIN = pathlib.Path(sys.argv[1]).resolve()
passed = 0


def invoke(*args, data="", ok=True):
    r = subprocess.run([str(BIN), *map(str, args)], input=data, text=True,
                       encoding="utf-8", capture_output=True, timeout=12)
    if (r.returncode == 0) != ok:
        raise AssertionError(f"{args}\nexit={r.returncode}\n{r.stdout}\n{r.stderr}")
    return r


def check(truth, message):
    global passed
    if not truth:
        raise AssertionError(message)
    passed += 1


def output(file, expected, values="", *flags):
    for mode in ("chain", "display"):
        r = invoke("run", file, *flags, "--json", "--nonlocal="+mode, data=values)
        check(json.loads(r.stdout)["output"] == expected, (file, expected, mode, r.stdout))


def ir(path, rows):
    path.write_text("proc main -\n" + rows.strip() + "\nend\n", encoding="utf-8")


with tempfile.TemporaryDirectory() as d:
    tmp = pathlib.Path(d)
    src, q, code = (tmp / n for n in ["键盘输入.pl0", "中间代码.ir", "阶乘.pcode"])
    fact = EX / "factorial.ir"
    invoke("build", fact, "-o", code)
    listing = json.loads(invoke("dump", fact, "--what=pcode", "--json").stdout)
    check(listing["version"] == 1 and len(listing["pcode"]) == 36, listing)
    jsfile = tmp / "listing.json"
    invoke("dump", fact, "--json", "-o", jsfile)
    check(json.loads(jsfile.read_text(encoding="utf-8")) == listing, "P-code JSON 文件")
    check(invoke("dump", fact, "--what=quad", "--json", ok=False).returncode == 2, "中端 JSON 入口")
    raw = [s.split()[:3] for s in code.read_text().splitlines() if not s.startswith(".")]
    # 与方案 §9.5 的 36 条手算 P-code 逐个地址核对。
    expected_code = """JMP 0 20;INT 0 4;LOD 0 3;LIT 0 1;OPR 0 13;JPC 0 9;LIT 0 1;STO 1 4;JMP 0 19;INT 0 3;LOD 0 3;LIT 0 1;OPR 0 3;INT 0 -4;CAL 1 1;LOD 1 4;LOD 0 3;OPR 0 4;STO 1 4;OPR 0 0;INT 0 5;RED 0 3;LOD 0 3;LIT 0 10;OPR 0 12;JPC 0 29;LIT 0 0;WRT 0 0;JMP 0 35;INT 0 3;LOD 0 3;INT 0 -4;CAL 0 1;LOD 0 4;WRT 0 0;OPR 0 0"""
    check(raw == [s.split() for s in expected_code.split(";")], raw)
    # C17 用例要和 VM 单步测试执行同一份 CODE，不能只比较最终输出。
    case = ROOT / "tests/cases/runtime/fact_recursive/prog.pl0"
    source_code = invoke("build", case, "-O0").stdout
    check([s.split()[:3] for s in source_code.splitlines() if not s.startswith(".")] == raw,
          "递归阶乘源码与 36 条 P-code 不一致")
    for file in (ROOT / "examples/fact.pl0", fact, code):
        for n, ans in [(0,1),(1,1),(3,6),(5,120),(10,3628800),(11,0)]:
            output(file,[ans],str(n))
    st = invoke("session",case,"--input=3",data="state\n"+"step\n"*55+"back\nseek 55\n").stdout
    states = [json.loads(s) for s in st.splitlines()]
    check(len(states) == 58 and states[0]["i"] == -1
          and all(a["pc"] == b["i"] for a, b in zip(states, states[1:56])),
          "C17 每步执行后 I 等于执行前 P")
    frames = [(s["b"],s["frames"][0]["sl"],s["frames"][0]["dl"],s["frames"][0]["ra"],
               s["frames"][0]["vars"][0]["address"]) for s in states if s["pc"] == 2]
    check(frames == [(5,0,0,33,8),(9,0,5,15,12),(13,0,9,15,16)],frames)
    check(states[-1]["halted"] and not states[-2]["halted"] and states[-1]["output"]==[6],states[-1])
    output(EX / "captures.ir",[3,6])
    output(EX / "references.ir",[20])
    # 函数作为语句调用时，返回值不能覆盖主调帧的最后一个变量，返回后也不能漏退栈。
    ignored = ROOT / "tests/backend/ignored_result.ir"
    for level in ("-O0", "-O2"):
        output(ignored, [7], "", level, "--max-stack=9")
    q.write_text("proc p main\n1 1 ret - - -\nend\nproc main -\n"
                 "2 2 call p 0 %x\n3 3 ret - - -\nend\n", encoding="utf-8")
    check("no return value" in invoke("build", q, ok=False).stderr, "无返回值的过程不能取结果")
    ir(q, "1 1 retval 8 - -\n2 2 ret - - -")
    check("main cannot return" in invoke("build", q, ok=False).stderr, "主程序没有返回槽")
    check(json.loads(invoke("run", case, "--json", data="3 99").stdout)["inputsRead"] == 1,
          "未使用的输入不能计入读取数")
    fail_input = ROOT / "tests/cases/runtime/err_read_exhausted/prog.pl0"
    failed_run = invoke("run", fail_input, "--json", data="1", ok=False)
    detail = json.loads(failed_run.stderr.splitlines()[-1])
    check(not failed_run.stdout and detail["output"] == [7] and detail["inputsRead"] == 1
          and "E5000" in detail["error"], "读取失败前的输出及已读个数")
    output(EX / "loop.pl0",[5050],"100")
    source_cases = [
        ("var n begin n := 2147483647; write(n+1,(-7)/3,7/(-3),(-7)/(-3)) end",[-2147483648,-2,-2,2]),
        ("var n begin n := 0; if odd (-3) then n := 2; if n<>0 then if 1=0 then write(1) else write(2) end",[2]),
        ("var n procedure p(n); begin n:=n+1; write(n) end begin n:=8; call p(n); write(n) end",[9,8]),
        ("var x procedure p(); var x begin write(x); x:=x+3; write(x) end begin x:=7; call p; call p; write(x) end",[0,3,0,3,7]),
        ("var n procedure f(k); procedure inner(); begin n:=n+k end begin call inner end begin n:=1; call f(3); write(n) end",[4]),
        ("procedure one(); begin write(1) end; procedure two(); begin call one; write(2) end begin call two end",[1,2]),
    ]
    for text, expected in source_cases:
        src.write_text("program t; "+text,encoding="utf-8");output(src,expected)
    for bad in ["begin end","begin x:=1 end","var x; begin read(x) end","begin write(1) end.",
                "begin write(3); end","begin write(1); write( end",
                "procedure f(a); begin write(a) end begin call f end"]:
        src.write_text("program x; "+bad,encoding="utf-8")
        r=invoke("run",src,ok=False)
        check("source " in r.stderr and not r.stdout,r.stderr)
    for file,data,opts,why in [(fact,"oops",[],"line=10"),(fact,"",[],"line=10"),(fact,"3",["--max-stack=12"],"PC="),
                               (EX/"loop.pl0","200",["--max-steps=20"],"PC=")]:
        r=invoke("run",file,*opts,data=data,ok=False);check(why in r.stderr,r.stderr)
    for rows,why in [
        ("local a 2\n1 7 loadidx a 2 %t\n2 8 ret - - -","line=7"),
        ("local x\n1 9 / 1 0 x\n2 10 ret - - -","line=9"),
        ("1 2 j - - 55\n2 3 ret - - -","jump"),
        ("local a 2\n1 2 storeidx a 0 %lost\n2 3 ret - - -","undefined temporary"),
    ]:
        ir(q,rows);r=invoke("run",q,ok=False);check(why in r.stderr,r.stderr)
    ir(q,"""local a 2
1 2 + 5 3 %v
2 2 storeidx a 0 %v
3 2 + 1 2 %w
4 2 storeidx a 1 %w
5 3 loadidx a 0 %x
6 3 write %x - -
7 3 write %v - -
8 3 ret - - -""");output(q,[8,8])
    ir(q,"""local x
1 2 := 8 - x
2 2 + x 0 x
3 3 j - - 5
4 4 write 999 - -
5 5 * x 1 x
6 6 write x - -
7 7 ret - - -""")
    for opt in ["-O0","-O1","-O2"]:output(q,[8],"",opt,"--rules="+str(EX/"neutral.rules"))
    cmds=[invoke("dump",q,opt,"--rules="+str(EX/"neutral.rules")).stdout.count("\n") for opt in ("-O0","-O2")]
    check(cmds[0]>cmds[1],cmds)
    ir(q,"""local p
local x
1 2 := 17 - %t1
2 2 addr %t1 - p
3 3 := 10 - %t2
4 3 write %t2 - -
5 4 loadind p - x
6 4 write x - -
7 5 ret - - -""")
    for opt in ["-O0","-O2"]:output(q,[10,17],"",opt)
    old=q.read_bytes();r=invoke("build",q,"-o",q,ok=False);check(q.read_bytes()==old and "overwrite" in r.stderr,r.stderr)
    # 可复现的独立整数算术模型，每条表达式一条 write，单次启动可比对整个批次。
    rng=random.Random(12012); equations=[]; answers=[]
    for _ in range(80):
        a,b,c=[rng.randrange(1,40001) for _ in range(3)]
        equations.append(f"write(({a}-{b})*{c}+{b})")
        answers.append((((a-b)*c+b+2**31)%2**32)-2**31)
    src.write_text("program check; begin "+";".join(equations)+" end",encoding="utf-8")
    output(src,answers,"","-O0");output(src,answers,"","-O2")
    print(f"PASS {passed} CLI checks (includes 36 exact P-code instructions, recursive frames and 80 arithmetic expressions per batch)")
