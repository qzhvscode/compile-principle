"""从终端验证公共 dump、同一次编译的溯源和错误退出。"""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

cli = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[2]
views = "symtab,xref,quad,backpatch"


def invoke(*args, status=0):
    result = subprocess.run([str(cli), *map(str, args)], capture_output=True, timeout=30)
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
    assert len(writes) == 1 and writes[0]["line"] == 3 and records[writes[0]["prov"]]["stage"] == "quad"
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

print("PASS CLI pipeline: four JSON baselines, both profiles, provenance, diagnostics and 800 statements")
