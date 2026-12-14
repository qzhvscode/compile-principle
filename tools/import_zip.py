#!/usr/bin/env python3
"""把组员发来的压缩包导入仓库，并以**组员本人**为作者提交。

这是可选的压缩包导入和代推工具。A 刘有康可使用 GitHub 账号 lyk060312 直接提交 PR。
git 会同时记录“作者”（写代码的人）和“提交者”（代推的人），提交历史仍是真实的分工证据。

用法（在仓库根目录执行）：
  python tools/import_zip.py 刘有康-词法.zip --who A --dry-run     # 先看会改哪些文件
  python tools/import_zip.py 刘有康-词法.zip --who A -m "lex: 手写 DFA 词法器 [C03]"
  python tools/import_zip.py 刘有康-词法.zip --who A -m "..." --push --pr   # 顺便推送并开 PR

规则：
  * 只接收该角色负责的目录（见 ROLES）和共用的增量位置（用例、单元测试、自己的工作日志、报告）；
    其他路径一律跳过并列出，以免旧版本的压缩包覆盖别人的代码。确有需要用 --allow 路径 放行。
  * 默认只新增 / 覆盖文件，不删除。若组员删掉了自己目录里的文件，加 --mirror：
    压缩包里出现的“负责目录”会被镜像（仓库中多出的文件会删除）。
  * 压缩包可以带一层外壳目录（如 compile-principle-main/），会自动剥掉。
  * 每次导入在一个独立分支上提交（默认从最新的 origin/main 新建）；同一 PR 的后续修改用 --branch 指定已有分支。
"""
from __future__ import annotations

import argparse
import datetime as _dt
import hashlib
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parent.parent

# 角色 → (姓名, 作者邮箱, 负责目录, 分支前缀)
# 邮箱用 .invalid 保留域名，只作作者标识；组员有真实邮箱时用 --email 覆盖或改这里。
ROLES = {
    "A": ("刘有康", "liuyoukang@pl0-lens.invalid",
          ["src/lex", "src/grammar", "src/parse", "grammar", "vscode"], "a"),
    "B": ("钱梓恒", "", ["src/sema", "src/ir", "src/explain", "src/quiz"], "b"),
    "C": ("刘通良", "", ["src/opt", "src/ssa", "src/egraph", "oracle", "web"], "c"),
    "D": ("金正扬", "", ["src/backend", "src/vm", "src/wasm", "src/llvm", "src/driver", "dap"], "d"),
}

# 任何角色都可以增量写入的位置（不镜像、不删除）
SHARED_PREFIXES = ["tests/cases/", "docs/report/", "src/cminus/", "lsp/"]
SHARED_GLOBS = ["tests/unit/test_*.cpp"]

KNOWN_TOP = {"src", "include", "grammar", "tests", "docs", "oracle", "tools", "lsp", "dap",
             "vscode", "web", "examples", ".github"}
IGNORED_PARTS = {"__MACOSX", ".git", "build", "out", "node_modules", "__pycache__", ".vs", ".idea",
                 ".vscode"}
IGNORED_SUFFIXES = {".exe", ".o", ".obj", ".a", ".lib", ".pdb", ".ilk", ".pyc", ".dll"}


def git(*args: str, check: bool = True, capture: bool = True) -> str:
    p = subprocess.run(["git", *args], cwd=ROOT, text=True, encoding="utf-8", errors="replace",
                       capture_output=capture)
    if check and p.returncode != 0:
        sys.exit(f"git {' '.join(args)} 失败：\n{p.stderr.strip()}")
    return (p.stdout or "").strip()


def tree_blobs(ref: str) -> dict[str, str]:
    """ref 中每个文件的 blob 哈希（-z 避免中文路径被转义）。"""
    out: dict[str, str] = {}
    for rec in git("ls-tree", "-r", "-z", ref).split("\0"):
        if "\t" in rec:
            meta, path = rec.split("\t", 1)
            out[path] = meta.split()[2]
    return out


def blob_sha(data: bytes) -> str:
    return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


def entry_name(info: zipfile.ZipInfo) -> str:
    """Windows 自带压缩工具常用 GBK 存中文文件名且不设 UTF-8 标志，这里尽量还原。"""
    name = info.filename
    if not info.flag_bits & 0x800:
        try:
            name = name.encode("cp437").decode("gbk")
        except (UnicodeEncodeError, UnicodeDecodeError):
            pass
    return name.replace("\\", "/")


def read_zip(zip_path: Path) -> dict[str, bytes]:
    files: dict[str, bytes] = {}
    with zipfile.ZipFile(zip_path) as zf:
        for info in zf.infolist():
            if info.is_dir():
                continue
            name = entry_name(info)
            parts = PurePosixPath(name).parts
            if any(p in IGNORED_PARTS for p in parts) or PurePosixPath(name).suffix.lower() in IGNORED_SUFFIXES:
                continue
            if any(p in ("..", "") for p in parts) or name.startswith("/"):
                sys.exit(f"压缩包含有不安全的路径：{name}")
            files[name] = zf.read(info)
    # 剥掉外壳目录：所有条目共享同一个首段、且首段不是仓库已知的顶层目录
    while files:
        firsts = {PurePosixPath(n).parts[0] for n in files}
        if len(firsts) != 1 or all(len(PurePosixPath(n).parts) == 1 for n in files):
            break
        top = firsts.pop()
        if top in KNOWN_TOP:
            break
        files = {str(PurePosixPath(*PurePosixPath(n).parts[1:])): b for n, b in files.items()}
    return files


def classify(path: str, owned: list[str], allow: list[str]) -> str:
    """返回 owned / shared / allowed / skip。"""
    if any(path == d or path.startswith(d + "/") for d in owned):
        return "owned"
    if any(path.startswith(p) for p in SHARED_PREFIXES) or any(PurePosixPath(path).match(g) for g in SHARED_GLOBS):
        return "shared"
    if any(path == a or path.startswith(a.rstrip("/") + "/") for a in allow):
        return "allowed"
    return "skip"


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
        sys.stderr.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("zip", type=Path, help="组员发来的 .zip")
    ap.add_argument("--who", required=True, choices=sorted(ROLES), help="作者角色")
    ap.add_argument("-m", "--message", help="提交信息（建议按 CONTRIBUTING 格式：模块: 做了什么）")
    ap.add_argument("--branch", help="分支名；默认 <角色>/import-日期时间，已存在则在其上继续提交")
    ap.add_argument("--email", help="覆盖作者邮箱")
    ap.add_argument("--allow", action="append", default=[], help="额外放行的路径（可多次）")
    ap.add_argument("--mirror", action="store_true", help="镜像压缩包中出现的负责目录（删除仓库中多出的文件）")
    ap.add_argument("--dry-run", action="store_true", help="只列出将要发生的变化，不动仓库")
    ap.add_argument("--push", action="store_true", help="提交后推送分支")
    ap.add_argument("--pr", action="store_true", help="推送后用 gh 开 Pull Request（隐含 --push）")
    ns = ap.parse_args()

    name, email, owned, prefix = ROLES[ns.who]
    email = ns.email or email or f"{prefix}@pl0-lens.invalid"
    if not ns.zip.is_file():
        sys.exit(f"找不到压缩包：{ns.zip}")
    digest = hashlib.sha256(ns.zip.read_bytes()).hexdigest()[:12]
    files = read_zip(ns.zip)
    if not files:
        sys.exit("压缩包里没有可导入的文件。")

    plan: dict[str, list[str]] = {"owned": [], "shared": [], "allowed": [], "skip": []}
    for path in sorted(files):
        plan[classify(path, owned, ns.allow)].append(path)
    take = plan["owned"] + plan["shared"] + plan["allowed"]

    # 与“要提交到的那个分支”比较：已有分支就比它，否则比最新的 origin/main
    stamp = _dt.datetime.now().strftime("%Y%m%d-%H%M")
    branch = ns.branch or f"{prefix}/import-{stamp}"
    git("fetch", "origin", "--quiet")
    branch_exists = bool(git("branch", "--list", branch))
    base_ref = branch if branch_exists else "origin/main"
    base_tree = tree_blobs(base_ref)

    deletions: list[str] = []
    stale: list[str] = []
    touched_owned = sorted({d for d in owned for p in plan["owned"] if p == d or p.startswith(d + "/")})
    for t in sorted(base_tree):
        if any(t.startswith(d + "/") for d in touched_owned) and t not in files:
            (deletions if ns.mirror else stale).append(t)

    print(f"压缩包：{ns.zip.name}（sha256 {digest}），作者：{name} <{email}>")
    print(f"负责目录：{', '.join(owned)}")
    print(f"目标分支：{branch}（{'已有分支，继续提交' if branch_exists else '从 origin/main 新建'}）")
    unchanged = 0
    for label, key in (("导入（负责目录）", "owned"), ("导入（共用位置）", "shared"), ("导入（--allow 放行）", "allowed")):
        rows = []
        for p in plan[key]:
            if p not in base_tree:
                rows.append(f"  新增  {p}")
            elif base_tree[p] != blob_sha(files[p]):
                rows.append(f"  修改  {p}")
            else:
                unchanged += 1
        if rows:
            print(f"\n{label} {len(rows)} 个：")
            print("\n".join(rows))
    if unchanged:
        print(f"\n（另有 {unchanged} 个文件与 {base_ref} 完全相同）")
    if deletions:
        print(f"\n删除（--mirror）{len(deletions)} 个：")
        for p in deletions:
            print(f"  删除  {p}")
    if stale:
        print(f"\n提示：以下文件在仓库的负责目录里有、压缩包里没有。若是作者删掉的，加 --mirror 重新导入：")
        for p in stale:
            print(f"  {p}")
    if plan["skip"]:
        print(f"\n跳过（不属于 {ns.who} 的负责范围）{len(plan['skip'])} 个——如确需导入，用 --allow 路径 放行：")
        for p in plan["skip"]:
            print(f"  跳过  {p}")
    if not take and not deletions:
        sys.exit("\n没有可导入的文件。")
    if ns.dry_run:
        print("\n（--dry-run：未做任何修改）")
        return 0

    if git("status", "--porcelain"):
        sys.exit("\n工作区有未提交的修改，请先提交或暂存（git stash）后再导入。")
    if branch_exists:
        git("switch", branch)
    else:
        git("switch", "-c", branch, "origin/main")

    for p in take:
        dst = ROOT / p
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(files[p])
    for p in deletions:
        (ROOT / p).unlink(missing_ok=True)
    git("add", "-A", "--", *(take + deletions))
    if not git("diff", "--cached", "--name-only"):
        print("\n导入后与分支内容完全相同，没有需要提交的改动。")
        return 0

    me = git("config", "user.name", check=False) or "代推人"
    message = ns.message or f"导入{name}的提交（{ns.zip.name}）"
    message += f"\n\n经压缩包导入：{ns.zip.name}（sha256 {digest}），由 {me} 代为提交。"
    git("commit", "--author", f"{name} <{email}>", "-m", message, capture=False)
    print(f"\n已在分支 {branch} 上以 {name} 为作者提交。")

    if ns.push or ns.pr:
        git("push", "-u", "origin", branch, capture=False)
    if ns.pr:
        body = (f"{name}（{ns.who}）通过压缩包提交，{me} 代为推送。\n\n"
                f"- 压缩包：`{ns.zip.name}`（sha256 `{digest}`）\n"
                f"- 导入文件 {len(take)} 个，删除 {len(deletions)} 个，跳过 {len(plan['skip'])} 个\n\n"
                "代推人已和作者核对过改动内容。审查请见 CONTRIBUTING §3。")
        subprocess.run(["gh", "pr", "create", "--base", "main", "--head", branch,
                        "--title", message.splitlines()[0], "--body", body], cwd=ROOT, check=False)
    elif not ns.push:
        print(f"下一步：git push -u origin {branch}，然后在 GitHub 上开 PR。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
