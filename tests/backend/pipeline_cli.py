"""从终端验证公共 dump、同一次编译的溯源和错误退出。"""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

cli = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[2]
views = "symtab,xref,quad,backpatch"


def invoke(*args, status=0, stdin=None):
    result = subprocess.run([str(cli), *map(str, args)], input=stdin, cwd=root,
                            capture_output=True, timeout=30)
    assert result.returncode == status, (args, result.returncode, result.stderr.decode("utf-8"))
    return result


def dump(source, what, *args):
    return json.loads(invoke("dump", source, "--what=" + what, "--json", *args).stdout)


for fixture in ("arithmetic", "branch_loop", "nested_call", "fact_recursive"):
    directory = root / "tests/cases/m0" / fixture
    result = invoke("dump", directory / "prog.pl0", "--what=" + views, "--json", "--profile=basic")
    assert result.stdout.rstrip(b"\r\n") == (directory / "expected-dump.json").read_bytes(), fixture

# 属性视图和对应的课件样例由中端一起交付。合并后，同一条 CI 自动验证新增视图。
attribute_case = root / "tests/cases/m6/textbook_attr/prog.pl0"
if attribute_case.is_file():
    basic = dump(attribute_case, "parse_tree,ast")
    advanced = dump(attribute_case, "parse_tree,ast,annotated_tree,attribute_graph", "--profile=advanced")
    assert basic["parse_tree"] == advanced["parse_tree"] == advanced["annotated_tree"]["nodes"]
    assert basic["ast"] == advanced["ast"] and any(node["kind"] == "Assign" for node in basic["ast"])
    assert advanced["attribute_graph"]["edges"]
    assert advanced["attribute_graph"]["attributes"] == advanced["annotated_tree"]["attributes"]
    for view in ("annotated_tree", "attribute_graph"):
        denied = invoke("dump", attribute_case, "--what=" + view, "--json", status=1)
        assert "advanced" in json.loads(denied.stderr)["error"]

with TemporaryDirectory() as temp:
    directory = Path(temp)
    # 工作台直接执行 .cm。数组越界前已执行的输入、输出不能随错误一起丢失。
    sample = directory / "partial.cm"
    sample.write_text("void main(void) {\n  int a[2]; int i;\n  i = input();\n"
                      "  output(7);\n  a[i] = 10;\n  output(a[i]);\n}\n", encoding="utf-8")
    bad = invoke("run", sample, "--input=2", "--json", status=1)
    error = json.loads(bad.stderr)
    assert not bad.stdout and "E5000" in error["error"] and "line=5 " in error["error"]
    assert error.get("output") == [7] and error.get("inputsRead") == 1, error
    good = invoke("trace", sample, "--input=1", "--json")
    result = json.loads(good.stdout)
    assert result["output"] == [7, 10] and result["inputsRead"] == 1
    assert b" I=-1" in good.stderr.splitlines()[0]

    src = directory / "自定义.pl0"
    source = b"program custom;\r\nvar total\r\nbegin total := 4; write(total*3) end"
    src.write_bytes(source)
    common = "tokens,events,pcode,prov,postfix,triples,indirect_triples"
    basic = dump(src, common)
    advanced = dump(src, common + ",reductions,backpatch_bottom_up,bottom_up_equal", "--profile=advanced")
    assert basic.pop("profile") == "basic" and advanced.pop("profile") == "advanced"
    assert advanced.pop("reductions")[-1]["rule"] == "Prog"
    assert advanced.pop("backpatch_bottom_up") == []
    assert advanced.pop("bottom_up_equal") is True
    assert basic == advanced

    records = {record["id"]: record for record in basic["prov"]}
    tokens = basic["tokens"]
    assert tokens[-1]["name"] == "EOF" and tokens[-1]["range"]["end"]["offset"] == len(source)
    for i, event in enumerate(e for e in basic["events"] if e["kind"] == "Token"):
        token = tokens[i]
        span = token["range"]
        assert event["token"] == i and event["prov"] == token["prov"] and event["range"] == span
        assert records[token["prov"]]["stage"] == "token"
        assert source[span["begin"]["offset"]:span["end"]["offset"]] == token["lexeme"].encode()
    assert tokens[3]["range"]["begin"] == {"line": 2, "col": 1, "offset": 17}
    writes = [p for p in basic["pcode"] if p["op"] == "WRT"]
    assert len(writes) == 1 and writes[0]["line"] == 3
    generated = records[writes[0]["prov"]]
    assert generated["stage"] == "pcode"
    parent, = generated["parents"]
    assert records[parent]["stage"] == "quad" and generated["range"] == records[parent]["range"]
    assert json.loads(invoke("run", src, "--json", "--profile=advanced").stdout)["output"] == [12]

    target = directory / "结果.json"
    assert not invoke("dump", src, "--what=tokens,tokens", "--json", "-o", target).stdout
    assert json.loads(target.read_bytes()) == {"version": 1, "profile": "basic", "tokens": tokens}
    for option in ("--profile=wrong", "--what=reductions", "--what=bad", "--what=tokens,"):
        invoke("dump", src, option, "--json", "-o", target, status=1)
        assert json.loads(target.read_bytes())["tokens"] == tokens
    invoke("dump", src, "--what=events", "--json", "-o", src, status=1)
    assert src.read_bytes() == source

    # 第一行少分号，即时报错。第二行仍能完整展示词法结果，不能生成指令。
    src.write_bytes(b"program broken\r\nbegin write(9) end")
    result = invoke("dump", src, "--what=tokens,events,quad,pcode", "--json", status=1)
    data = json.loads(result.stdout)
    assert data["tokens"][-1]["name"] == "EOF" and data["quad"] == data["pcode"] == []
    assert [(e["kind"], e["id"]) for e in data["events"] if e["kind"] == "Error"] == [("Error", 2003)]
    diagnostic = json.loads(result.stderr)["diagnostics"][0]
    assert diagnostic["code"] == 2003 and diagnostic["range"]["begin"]["line"] == 2
    assert not invoke("run", src, "--profile=advanced", status=1).stdout
    incomplete = invoke("dump", src, "--profile=advanced", "--what=bottom_up_equal", "--json", status=1)
    assert json.loads(incomplete.stdout)["bottom_up_equal"] is False

    src.write_text("program bad; begin write(missing) end", encoding="utf-8")
    assert b"E3001" in invoke("run", src, status=1).stderr
    src.write_text("program warn; var unused begin write(1) end", encoding="utf-8")
    warning = invoke("run", src, "--json")
    assert json.loads(warning.stdout)["output"] == [1]
    assert json.loads(warning.stderr)["diagnostics"][0]["severity"] == "warning"
    src.write_text("program many; begin " + ";".join(["write(1)"] * 800) + " end", encoding="utf-8")
    assert json.loads(invoke("run", src, "--json").stdout)["output"] == [1] * 800

fact = root / "examples/fact.pl0"
cases = root / "tests/cases"
for parser in ("rd-a", "ll1-a", "slr-a", "opg-a"):
    assert invoke("run", fact, "--parser=" + parser, "--input=3").stdout.strip() == b"6", parser

# 先查编译期的 k，再核对同一条 LOD 在三次递归中访问的实际地址。
def explain(*extra, status=0):
    return json.loads(invoke("explain", fact, "--at", "6:8", "--json", *extra, status=status).stdout)["explain"]


static = explain()
assert static["symbol"]["name"] == "k" and static["symbol"]["offset"] == 3
assert {row["stage"] for row in static["downstream"]} == {"pcode"}
runtime = explain("--input=3")
direct = {row["prov"] for row in runtime["quads"] if row["relation"] == "direct"}
loads = [row["text"].split()[-2:] for row in runtime["downstream"]
         if row["stage"] == "run" and row["quad_prov"] in direct and " LOD 0,3 " in row["text"]]
assert loads == [["B=5", "addr=8"], ["B=9", "addr=12"], ["B=13", "addr=16"]]
assert any("E5000" in note for note in explain("--input=", status=1)["notes"])
assert json.loads(invoke("explain", "E2003", "--json").stdout)["diagnostic"]["code"] == 2003
for wrong in (["--at=0:1"], ["--at=1:x"], ["--at=6:8", "--profile=basic"]):
    assert "error" in json.loads(invoke("explain", fact, "--json", *wrong, status=1).stderr)

golden = cases / "m4/quiz_fact/expected-quiz-seed1.json"
assert invoke("quiz", "--seed", 1, fact, "--json").stdout.rstrip(b"\r\n") == golden.read_bytes()
question = json.loads(invoke("quiz", fact, "--count=1", "--answers", "--json").stdout)["quiz"]["keys"][0]
grade_args = ("quiz", fact, "--count=1", "--grade", "-", "--json")
def submit(value, status=0):
    body = json.dumps({question["question"]: value}).encode()
    return json.loads(invoke(*grade_args, stdin=body, status=status).stdout)["grade"][0]


assert submit(question["answer"])["correct"] and submit(question["answer"][0])["correct"]
assert not submit("错误", status=1)["correct"]
for malformed in (b'{"id":"A","id":"B"}', b'{"id":[}', b'{"other":"A"}'):
    assert "error" in json.loads(invoke(*grade_args, stdin=malformed, status=1).stderr)
fixture = cases / "m0/fact_recursive"
for mode, filename, flags in (("quad", "expected-quads.md", []), ("forms", "expected-forms.md", []),
                              ("backpatch", "expected-backpatch-bottom-up.txt", ["--bottom-up"])):
    checked = invoke("check", fact, "--what=" + mode, "--answer", fixture / filename, "--json", *flags)
    report = json.loads(checked.stdout)["handcheck"]
    assert report["passed"] and report["ok_count"] == report["total"] > 0, mode
wrong = invoke("check", fact, "--what=quad", "--answer=-", "--json", stdin=b"", status=1)
assert json.loads(wrong.stdout)["handcheck"]["first_error"]

loop = cases / "opt/licm_header/prog.pl0"
steps = []
for level in range(3):
    run = invoke("run", loop, "-O" + str(level), "--input=3", "--remarks", "--json")
    output, stats = json.loads(run.stdout), json.loads(run.stderr)
    assert output["output"] == [6] and stats["level"] == level
    steps.append(output["steps"])
    applied = [r for r in stats["remarks"] if r["kind"] == "applied" and r["pass"] == "licm"]
    assert bool(applied) == (level == 2)
assert steps[2] < steps[0]
base = dump(loop, "quad,opt_quad,backpatch")
optimized = dump(loop, "quad,opt_quad,backpatch", "-O2")
assert base["quad"] == base["opt_quad"] == optimized["quad"] and optimized["opt_quad"] != base["quad"]
assert optimized["backpatch"] == base["backpatch"]
arithmetic = dump(cases / "m0/arithmetic/prog.pl0", "quad,opt_quad", "-O1")
assert len(arithmetic["opt_quad"][0]["code"]) < len(arithmetic["quad"][0]["code"])
rejected = invoke("run", cases / "opt/licm_division/prog.pl0", "--input=0,0", "-O2", "--remarks", "--json")
assert json.loads(rejected.stdout)["output"] == [0]
messages = [json.loads(line) for line in rejected.stderr.splitlines()]
assert any(r["kind"] == "missed" and r["pass"] == "licm" for m in messages for r in m.get("remarks", []))

print("PASS CLI pipeline: fixture dumps, four parsers, provenance, quiz, handcheck and optimization")
