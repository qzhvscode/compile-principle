"""从真实 VM 会话抽取后端题目，输出可由 B 组题库直接合并的 JSON。"""
import argparse
import json
from pathlib import Path
import subprocess
import sys

def generate(pl0, program, inputs="", mode="chain", limit=25000):
    opts = ["--input=" + inputs, "--nonlocal=" + mode]
    args = [str(Path(pl0).resolve()), "session", str(program), *opts]
    with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                          encoding="utf-8") as vm:
        def request(command):
            vm.stdin.write(command + "\n")
            vm.stdin.flush()
            line = vm.stdout.readline()
            if not line:
                raise ValueError("VM 会话提前结束")
            state = json.loads(line)
            if state["error"]:
                raise ValueError(state["error"])
            return state
        try:
            state = request("state")
            code = state["code"]
            best = None
            score = ()
            while not state["halted"]:
                if state["step"] >= limit:
                    raise ValueError(f"运行超过 {limit} 步，换用较短的答辩输入")
                frame = state["frames"][0]
                ins = code[state["pc"]]
                # 优先选最深调用中的变量访问，便于把层差和绝对地址讲在一起。
                rank = (len(state["frames"]), bool(frame["vars"]),
                        ins["op"] in ("LOD","STO","RED","LDA"), ins["l"] > 0)
                if rank > score:
                    score, best = rank, state
                state = request("step")
        finally:
            vm.stdin.close()
    if best is None:
        raise ValueError("程序没有执行目标指令")

    prof = subprocess.run([args[0],"profile",str(program),"--json",*opts],
                          capture_output=True,text=True,encoding="utf-8",check=True)
    stats = json.loads(prof.stdout)
    if state["step"] != stats["steps"] or state["output"] != stats["output"]:
        raise ValueError("session 与 profile 的运行结果不一致")

    step = best["step"]
    pc = best["pc"]
    f = best["frames"][0]
    ins = code[pc]
    qs = []
    def ask(key, prompt, answer, explanation, summary=False):
        where = {"step":state["step"],"halted":True} if summary else {"step":step,"pc":pc,"line":ins["line"]}
        qs.append({"id":"D."+key, "topic":"backend", "question":prompt, "answer":answer,
                   "explanation":explanation, "evidence":where})
    at = f"执行完第 {step} 步、尚未执行 PC={pc} 时，"
    ask("base",at+"当前帧基址 B 是多少？",f["base"],"当前活动记录的第一个单元是 B。")
    ask("static-link",at+"当前帧的 SL 指向哪个基址？",f["sl"],"STACK[B] 保存静态外层帧的基址。")
    ask("dynamic-link",at+"当前帧的 DL 是多少？",f["dl"],"STACK[B+1] 保存运行时调用者的基址。")
    ask("return",at+"保存的返回地址 RA 是多少？",f["ra"],"STACK[B+2] 保存返回地址，主帧使用 -1。")
    ask("stack-top",at+"栈顶下标 T 是多少？",best["t"],"T 是最后一个已占用单元的下标。")
    ask("depth",at+"包括主程序在内，有几个活动记录？",len(best["frames"]),"每次未返回的调用各占一个帧。")
    ask("opcode",at+"下一条指令的操作码是什么？",ins["op"],"P 指向下一条待取指令。")
    if ins["op"] in ("LOD","STO","RED","LDA"):
        ask("level-distance",at+"下一条访存指令的层差是多少？",ins["l"],"L 是使用点到声明层的词法层差。")
        owner = f
        by_base = {frame["base"]:frame for frame in best["frames"]}
        for _ in range(ins["l"]):
            owner = by_base[owner["sl"]]
        address = owner["base"] + ins["a"]
        ask("effective-address",at+"下一条指令访问或取得的绝对栈地址是多少？",address,
            f"目标帧基址 {owner['base']} 加偏移 {ins['a']}，得到 STACK[{address}]。")
    for key, prompt, value, explanation in [
        ("instructions","共执行了多少条 P-code 指令？",stats["steps"],"计入循环、递归和最终返回指令。"),
        ("calls","CAL 指令一共执行了几次？",stats["calls"],"主程序的初始帧不由 CAL 创建。"),
        ("peak","峰值栈占用了多少个单元？",stats["peakStack"],"对所有运行时点取 T+1 的最大值。"),
        ("link-hops","静态链真正被沿着走了多少次单链跳转？",stats["linkHops"],
         "静态链模式对 base(L) 累加 L，Display 模式通过下标直接查找。"),
        ("output","WRT 按什么顺序输出了哪些整数？",stats["output"],"按运行记录中 WRT 的先后顺序列出。")
    ]:
        ask(key,"这次程序从启动到停机，"+prompt,value,explanation,summary=True)
    return {"schema":"pl0.backend.quiz.v1", "program":Path(program).name, "input":inputs,
            "nonlocal":mode,"questions":qs}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pl0",required=True)
    parser.add_argument("--program",required=True)
    parser.add_argument("--input",default="")
    parser.add_argument("--nonlocal",dest="mode",choices=("chain","display"),default="chain")
    args = parser.parse_args()
    try:
        data = generate(args.pl0,args.program,args.input,args.mode)
        print(json.dumps(data, ensure_ascii=False, indent=2))
    except (OSError,ValueError,subprocess.SubprocessError) as e:
        print(str(e), file=sys.stderr)
        sys.exit(1)

if __name__ == "__main__":
    main()
