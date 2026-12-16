# 编译工作台（纯浏览器离线版 + 本地备用版）

- **负责人**：C 刘通良（`fox-114514`）；**方案出处**：实现方案 §11.3
- 提供两套互补形态：
  1. **纯浏览器离线单文件工作台**（`web/dist/pl0-workbench.html`）：基于 TypeScript 7.0.2 + Monaco Editor 0.58.0 + Emscripten 7.0.5 编译的完整 C++20 `pl0` WebAssembly 内核，所有 JS、CSS、WASM（base64）、字体与内置示例全部内联，双击即可在 `file://` 下零网络请求离线运行，内置 **11 大教学阶段面板**与 `basic` / `advanced` 一键切换；
  2. **本地 HTTP 备用版**（`python web/server.py` + `web/index.html`）：无需安装 Node 或 Emscripten，直接调用本机 `pl0` 可执行文件运行。

## 一、纯浏览器离线单文件版（推荐）

### 构建方式

需要：Node.js ≥ 20、Emscripten 7.0.5（通过 `--emsdk <路径>` 或环境变量 `EMSDK` 指定，或在 `PATH` 中提供 `em++`）。

```bash
cd web && npm ci && npx tsc --noEmit
cd .. && node web/build.mjs --emsdk <emsdk目录>
```

构建产物位于 `web/dist/pl0-workbench.html`（不提交入 Git，也可直接从 GitHub Actions 的 `Web Workbench (WASM + Monaco)` workflow artifact 下载）。将单个 HTML 文件复制到任意目录（含中文与空格路径），双击即可离线打开（已在 Edge（Chromium）实测验证，基于标准 WebAssembly / Web Worker / ES2020）。

### 核心能力

1. **Monaco 0.58.0 专业编辑器**：
   - PL/0（关键字精确取自 `grammar/pl0.grammar`，不含注释语法）与 C−（关键字与 `/* ... */` 块注释取自 `src/cminus/lexer.cpp`）双语 Monarch 语法高亮；
   - 停止输入 300ms 自动编译，支持 `Ctrl+Enter` 立即编译；
   - UTF-8 字节位置精准换算（复用 `js/text.js`，统一 LF），错误红色波浪线、警告黄色波浪线，诊断列表带错误编号且点击精准跳转；
   - 悬停提示：标识符显示种类、层次、偏移、声明位置与引用次数（C− 无 `xref` 仅显示符号表已有字段）；诊断悬停显示编号、规则与修改建议；
   - 文件操作：新建、打开（`Ctrl+O`）、保存（`Ctrl+S`）、另存为（`Ctrl+Shift+S`）与未保存改动提醒；
   - 支持 URL `#` 分享（超长自动提示改用保存文件）、浅色/深色主题切换、1366×768 投影分辨率主要内容无横向滚动。
2. **11 大教学阶段面板（双槽对比、三栏同色联动）**：
   1. **Token 流**（`tokens`）：种别码、属性、位置、逐个播放与源码联动；
   2. **规范事件与规则栈**（`events`）：由 `Enter`/`Exit` 还原规则栈，支持前进/后退/播放与源码联动；
   3. **分析树 / AST**（`parse_tree`、`ast`）：可折叠、缩放，点击结点定位源码；
   4. **带注释分析树 / 属性依赖图**（`annotated_tree`、`attribute_graph`）：仅 `advanced` 档可用，虚线标示回填依赖边；
   5. **符号表**（`symtab`、`xref`）：说明与交叉引用双向跳转；
   6. **回填账本**（`backpatch`；`advanced` 另展示 `backpatch_bottom_up`、`reductions` 与 `bottom_up_equal` 一致性徽章）；
   7. **四元式对比与备注**（`quad`、`opt_quad`、`--remarks`）：优化前后对照与溯源联动；
   8. **CFG 控制流图**（`src/cfg.ts` 计算）：优化前后切换，分层展示基本块、条件分支与回边；
   9. **P-code**（`pcode`）：指令说明悬停、三栏联动与当前 `PC` 高亮；
   10. **运行栈与活动记录**（直接复用 `js/vm.js` + 修复后的 `js/stack.js`）：静态链实线、动态链虚线、单步/后退/下一行/播放/进度条，并与 WASM 版 D 虚拟机逐步核对 P、B、T 和输出；深栈退栈时始终保底画出 `B`、`T` 行与主程序活动记录；
   11. **答辩自测**（`quiz --json`）：按题型、题数与种子出题，在线作答、`--grade` 判题与正确率统计。
3. **档位与 C− 适配**：
   - `basic` / `advanced` 一键切换，以 `--profile` 重新编译；`basic` 下高级面板置灰并提示原因；
   - C− 自动锁定 `basic` 档，启用 `quad`/`opt_quad`/`symtab`/`pcode`/CFG/运行栈视图，其余面板置灰并标「C− 暂不提供此视图」。
4. **WebAssembly 隔离与健壮性**：
   - `WebAssembly.Module` 仅编译一次，每条命令新建独立实例隔离静态状态；
   - 捕获深递归等 `RangeError` 友好提示「程序嵌套太深」；
   - 常规死循环触发虚拟机步数上限停下（显示「执行步数超限」），极端耗时命令超过 10 秒自动终止并重建 Worker，提示「已停止超时执行」；
   - 请求号严格防竞态，过期编译/核对结果自动丢弃。

## 二、本地 HTTP 备用版

不依赖 Node 和 Emscripten，先按仓库根目录说明编译出本机 `pl0`，然后运行：

```bash
python web/server.py
```

默认监听 `127.0.0.1:8000` 并自动打开浏览器（支持 `--port`、`--pl0`、`--no-browser`）。

## 三、目录与自动化验证

```text
web/
  build.mjs              离线单文件唯一构建入口（Emscripten 7.0.5 + esbuild 0.28.2）
  package.json           精确锁定 monaco-editor@0.58.0 / esbuild@0.28.2 / typescript@7.0.2
  tsconfig.json          strict: true, noEmit: true
  THIRD_PARTY_NOTICES.txt Monaco Editor 0.58.0 开源许可与第三方声明
  src/                   TypeScript 源码（main / compiler / worker / language / cfg / panels/*）
  js/                    复用核心（vm.js / text.js / stack.js / file.js / app.js）
  index.html server.py   本地 HTTP 备用版
  tests/
    test_server.py       本地服务接口测试（CTest: web.server）
    check_vm.js          JS 解释器与 D 虚拟机逐状态对拍（CTest: web.vm）
    check_stack.js       200 层深递归退栈 B/T 保底与浅栈无省略回归（CTest: web.stack）
    check_wasm.mjs       本机 pl0 与 WASM 全量用例逐字节对拍
    check_panels.mjs     CFG vs fact_cfg.dot、规则栈与 compiler.ts vs server.py 一致性测试
```

## 四、当前未实现范围（如实说明）

以下高级可视化或前沿后端扩展尚未在当前版本中实现，工作台不作虚标：

- **四引擎真实分析栈动画**：当前「规范事件与规则栈」面板由规范事件流 `Enter`/`Exit` 还原规则栈，尚未展示递归下降 / LL(1) / SLR(1) / 算符优先各自内部表驱动分析栈的逐步动画；
- **词法 DFA 状态动画**：尚未提供词法分析 DFA 状态机逐步跳转动画；
- **SSA 视图**（`src/ssa` 处于 Planned）；
- **e-graph 等价饱和视图**（`src/egraph` 处于 Planned）。
