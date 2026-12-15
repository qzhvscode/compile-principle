#!/usr/bin/env python3
"""C− 端到端命令行回归检查（CTest: cminus.cli）。

在独立临时目录中运行，验证 pl0 对 .cm 与 --lang=cminus 的完整 CLI 契约不依赖仓库路径。
用法：python3 tests/cminus_cli.py <pl0_exe>
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

GCD_SOURCE = """\
/* A program to perform Euclid's
   Algorithm to compute gcd. */
int gcd (int u, int v)
{  if (v == 0) return u ;
   else return gcd(v,u-u/v*v);
   /* u-u/v*v == u mod v */
}

void main(void)
{  int x; int y;
   x = input(); y = input();
   output(gcd(x,y));
}
"""

ERR_E3010_SOURCE = """\
void main(void) {
  int a[4];
  a[4] = 1;
}
"""

ERR_OOB_SOURCE = """\
void main(void) {
  int a[4];
  int i;
  i = 0;
  while (i <= 4) {
    a[i] = i;
    i = i + 1;
  }
}
"""


def run_cmd(exe: str, args: list[str], cwd: Path, stdin: str = "") -> subprocess.CompletedProcess:
    return subprocess.run(
        [exe, *args],
        cwd=str(cwd),
        input=stdin,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30.0,
    )


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    if len(sys.argv) != 2:
        print("用法：python3 tests/cminus_cli.py <pl0_exe>", file=sys.stderr)
        return 2
    exe = str(Path(sys.argv[1]).resolve())

    with tempfile.TemporaryDirectory(prefix="cminus-cli-") as tmp:
        work = Path(tmp)
        gcd_cm = work / "gcd.cm"
        gcd_txt = work / "gcd.src"
        err_cm = work / "bad_e3010.cm"
        oob_cm = work / "bad_oob.cm"
        pcode_out = work / "g.pcode"
        ans_txt = work / "ans.txt"

        gcd_cm.write_text(GCD_SOURCE, encoding="utf-8")
        gcd_txt.write_text(GCD_SOURCE, encoding="utf-8")
        err_cm.write_text(ERR_E3010_SOURCE, encoding="utf-8")
        oob_cm.write_text(ERR_OOB_SOURCE, encoding="utf-8")
        ans_txt.write_text("placeholder\n", encoding="utf-8")

        # 1. run（默认、-O2、--nonlocal=display、以及非 .cm 扩展名配 --lang=cminus）
        for extra in ([], ["-O2"], ["--nonlocal=display"]):
            p = run_cmd(exe, ["run", str(gcd_cm), "--input=12,18", *extra], work)
            assert p.returncode == 0, f"run {extra} 失败：{p.stderr}"
            assert p.stdout.strip() == "6", f"run {extra} 输出不符：{p.stdout!r}"

        p = run_cmd(exe, ["run", str(gcd_txt), "--lang=cminus", "--input=7,5"], work)
        assert p.returncode == 0 and p.stdout.strip() == "1", f"--lang=cminus 失败：{p.stdout!r} {p.stderr!r}"

        # 2. build --target=pcode + exec
        p = run_cmd(exe, ["build", str(gcd_cm), "--target=pcode", "-o", str(pcode_out)], work)
        assert p.returncode == 0 and pcode_out.is_file(), f"build pcode 失败：{p.stderr}"
        p = run_cmd(exe, ["exec", str(pcode_out), "--input=12,18"], work)
        assert p.returncode == 0 and p.stdout.strip() == "6", f"exec pcode 失败：{p.stdout!r} {p.stderr}"

        # 3. build --target=wat 与 --target=llvm
        for target in ("wat", "llvm"):
            p = run_cmd(exe, ["build", str(gcd_cm), f"--target={target}"], work)
            assert p.returncode == 0 and len(p.stdout.strip()) > 0, f"build {target} 失败：{p.stderr}"

        # 4. trace
        p = run_cmd(exe, ["trace", str(gcd_cm), "--input=12,18"], work)
        assert p.returncode == 0, f"trace 失败：{p.stderr}"
        assert p.stdout.strip() == "6", f"trace 输出不符：{p.stdout!r}"
        assert "step=0" in p.stderr and "line=" in p.stderr, f"trace 轨迹异常：{p.stderr[:200]}"

        # 5. dump --what=quad,symtab,pcode --json 与 --what=opt_quad --json 及文本 quad
        p = run_cmd(exe, ["dump", str(gcd_cm), "--what=quad,symtab,pcode", "--json"], work)
        assert p.returncode == 0, f"dump json 失败：{p.stderr}"
        doc = json.loads(p.stdout)
        assert "quad" in doc and "symtab" in doc and "pcode" in doc, f"dump 缺少字段：{list(doc.keys())}"
        assert len(doc["quad"]) == 3 and len(doc["pcode"]) > 0

        p = run_cmd(exe, ["dump", str(gcd_cm), "--what=opt_quad", "-O2", "--json"], work)
        assert p.returncode == 0, f"dump opt_quad 失败：{p.stderr}"
        opt_doc = json.loads(p.stdout)
        assert "opt_quad" in opt_doc and len(opt_doc["opt_quad"]) == 3

        p = run_cmd(exe, ["dump", str(gcd_cm), "--what=quad"], work)
        assert p.returncode == 0 and "retval" in p.stdout and "proc gcd" in p.stdout, f"文本 dump quad 失败：{p.stdout}"

        # 6. explain --at 5:22 --json（含 .cm 行号及带 --input 的运行轨迹）
        p = run_cmd(exe, ["explain", str(gcd_cm), "--at", "5:22", "--input=12,18", "--json"], work)
        assert p.returncode == 0, f"explain 失败：{p.stderr}"
        exp_root = json.loads(p.stdout)
        exp = exp_root["explain"]
        assert exp["query"]["line"] == 5 and exp["query"]["col"] == 22
        assert any(d.get("line") == 5 for d in exp.get("downstream", [])), f"explain 缺少第 5 行下游记录：{exp}"
        assert any(d.get("stage") == "run" for d in exp.get("downstream", [])), f"explain 缺少 run 轨迹：{exp}"

        # 7. 不支持参数必须返回退出码 2（绝不崩溃）
        unsupported = [
            ["run", str(gcd_cm), "--parser=slr"],
            ["run", str(gcd_cm), "--ext=array"],
            ["run", str(gcd_cm), "--compat"],
            ["run", str(gcd_cm), "--profile=advanced"],
            ["build", str(gcd_cm), "--target=wat", "--nonlocal=lift"],
            ["dump", str(gcd_cm), "--what=ast", "--json"],
            ["dump", str(gcd_cm), "--what=events", "--json"],
            ["quiz", str(gcd_cm)],
            ["check", str(gcd_cm), "--answer", str(ans_txt)],
        ]
        for cmd in unsupported:
            p = run_cmd(exe, cmd, work)
            assert p.returncode == 2, f"{cmd} 期望退出码 2，实际 {p.returncode}，stderr={p.stderr!r}"
            assert p.stderr.strip(), f"{cmd} 应输出中文提示"

        # 8. 编译错误（E3010）与运行时越界（E5000 + 行号）退出码 1
        p = run_cmd(exe, ["run", str(err_cm)], work)
        assert p.returncode == 1 and "E3010" in p.stderr, f"E3010 断言失败：rc={p.returncode}, err={p.stderr!r}"

        p = run_cmd(exe, ["run", str(oob_cm)], work)
        assert p.returncode == 1 and "E5000" in p.stderr and "line=6" in p.stderr, (
            f"E5000 行号断言失败：rc={p.returncode}, err={p.stderr!r}"
        )

    print("PASS cminus.cli: 全部 C− CLI 端到端检查通过")
    return 0


if __name__ == "__main__":
    sys.exit(main())
