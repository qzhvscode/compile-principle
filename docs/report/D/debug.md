# VS Code 调试和离线运行面板

两种演示共用 C++ 后端。VS Code 每次操作会向 `pl0 session` 发送请求；网页播放保存的真实运行记录，方便在答辩电脑上离线展示。

## VS Code

1. 在仓库根目录执行 `cmake --preset debug` 和 `cmake --build --preset debug`。用 VS Code 打开仓库。
2. 执行 `python3 dap/package_vsix.py`，在扩展面板选择“从 VSIX 安装”，选择 `dap/pl0-lens-backend-1.0.1.vsix`。
3. 在“运行和调试”中选择 **PL/0 Lens** 创建配置，程序为 `examples/fact.pl0`，输入为 `[3]`。其他构建预设可把 `pl0` 改为对应 bin 下的可执行文件。也可把 `program` 指向 `examples/backend/factorial.ir` 并保留 `source` 指向对应的原程序。
4. 在 `examples/fact.pl0` 的 `if k <= 1` 行设置条件断点 `k == 2`，按 F5。调用栈此时包含两层 fact 和主程序。展开当前帧看 k，外层帧里找到 r。
5. 使用“单步进入”“单步跳过”“单步跳出”“后退一步”“反向继续”。程序结束时仍可后退；按停止按钮释放会话。调试控制台输入变量名可查看当前可见值。
6. 在变量上使用“值更改时中断”观察对应绝对栈单元的写入；单击“设置值”可修改暂停位置的活动变量，再运行查看分叉后的结果。过程返回后栈地址可能被复用，复用时请清除对应观察点。

条件支持 `变量 == 整数` 及 `!= < <= > >=`。运行结果回退时历史 stdout 已经显示过，VS Code 控制台会保留先前文本；网页输出栏会随步数同步回退。调试输入支持 IR 或含行号与变量映射的 P-code；也可将 program 和 source 都指向该后端已支持的严格 PL/0 程序。

## 网页面板

双击 `dap/panel/index.html`，拖动步数滑块或播放。三栏按源码行和四元式编号联动；活动记录中的实线、虚线分别连接静态外层和调用者。页面底部用同一输入实跑 -O0/-O2，对照指令数和最大栈占用。剖析区的宽度表示相应调用路径累计执行的指令数，源码行号背景表示该行热度。栈使用曲线和输出随当前步更新。

替换演示记录（在项目根目录执行）：

```sh
node dap/export-trace.js --pl0 ./build/debug/bin/pl0 --program examples/backend/factorial.ir --source examples/fact.pl0 --input 4 --compare yes --out trace.json
```

点“载入运行记录”选择 trace.json。导出器最多保存 25000 个状态并会说明是否抵达停机；较长程序请用 CLI profile。其他成员可直接使用 JSON 中的 `source, quadText, code, states`，通过 `code[pc].line`、`code[pc].quad` 联动自己的面板。

## 讲代码的顺序

先看 `dap/session.js`，它启动 C++ 可执行文件，每发一条命令就读取一份 JSON。然后看 `adapter.js`，源码断点用目标指令的 line 字段判断；单步跳过比较调用深度，反向继续重复执行 back 直到命中断点。VS Code 中的每个调用栈帧对应虚拟机的一次调用，变量的绝对地址来自帧基址加偏移。最后看 `dap/panel/panel.js`，它把同一份数据映射到三栏，并按已执行指令累计调用路径与行热度。

复测适配器用 `python3 tests/backend/debug_protocol.py ./build/debug/bin/pl0`。重新打包插件用 `python3 dap/package_vsix.py`。这些命令只依赖 Node.js、Python 3 标准库及已构建的后端。

## 本包的运行证据

`docs/report/D/evidence/递归阶乘_第34步.png` 是 Chrome 离线打开面板后的实际截图。输入 3，执行到第 34 步，最内层 fact 的 B=13、SL=0、DL=9、RA=15；三层 k 的绝对地址依次为 8、12、16。完整运行 55 条指令，输出 6。页面底部的优化对照对本例两侧都记录 55 步。

## 给 B 组的后端答辩题数据

```sh
python3 tools/backend/backend_quiz.py --pl0 ./build/debug/bin/pl0 --program examples/fact.pl0 --input 3 > backend-quiz.json
python3 tests/backend/ir_random.py ./build/debug/bin/pl0
```

读 `backend-quiz.json` 的 `questions` 即可合并入总题库。每项有稳定题型 `id`、`topic=backend`、中文 `question`、带类型的 `answer`、简短 `explanation` 和证据 `evidence`。单步题记录步号、PC 与源码行；全程题记录最后一步。默认从本次输入的最深活动记录里选择一次实际访存，生成 SL、DL、RA、层差、绝对地址等题；对没有访存指令的程序会省略两道访存题。程序运行失败时返回非零状态。可加 `--nonlocal display` 对照静态链跳数。阶乘输入 3 可生成 14 种题，改为 4 后帧深、基址和输出都会随执行变化。

随机对拍使用种子 9817 构造 96 个直线四元式程序，覆盖 32 位回绕算术、比较、临时槽复用、数组读写，对每个程序逐项比对 Python 预期值和 -O0、-O2 的全部输出。可用 `--seed` 换一批程序，失败时会打印整份可重现输入。
