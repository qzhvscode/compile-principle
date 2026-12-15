# PL/0 语言服务器与 VS Code 扩展

`src/lsp` 用零第三方依赖实现 JSON-RPC 2.0 over stdio 的 PL/0 Language Server，命令入口为
`pl0 lsp`。Windows 下 stdio 先切二进制模式，帧体按 `Content-Length` 字节计数；`json.*`
负责解析/序列化与帧读写，`convert.*` 负责编译器 1 起行号 + UTF-8 字节列与 LSP 0 起行号 +
UTF-16 码元列的双向换算，覆盖中文与代理对。`server.*` 的 `LspServer` 注入输入/输出流，
可在进程内单测驱动。

## 协议能力

- 生命周期：`initialize`、`initialized`、`shutdown`、`exit`、`$/cancelRequest`；未知方法返回
  `-32601`，非法 JSON/畸形帧返回 `-32700`，不崩溃。
- 文档同步为 Full（`textDocumentSync = 1`）：`didOpen`/`didChange` 用 `RecursiveDescentParser`、
  `Advanced`、`record_events = true` 重新编译并按 URI 缓存 `CompileResult` 与 `ExplainIndex`，
  立即 `publishDiagnostics`（severity error→1/warning→2/note→3，code 为 `E3001` 形式，
  message 带 `diag_catalog` 标题）；`didClose` 清理并推送空诊断。
- 请求：`hover`（Markdown：符号种类/层次/偏移或值、本次引用层差、直接相关前 5 条四元式、
  该位置诊断与百科说明）、`definition`（声明位置）、`references`（`xref` 全部成功引用，
  支持 `includeDeclaration`）、`prepareRename`/`rename`（校验合法标识符、非关键字、同作用域
  无冲突，返回覆盖声明与全部引用的 `WorkspaceEdit`）、`documentSymbol`（由 AST 生成
  `Program → Const/Var/Procedure`，过程支持嵌套）、`foldingRange`（跨行 `Body`/`ProcItem`）、
  `formatting`（调用 `format_pl0`，错误源码返回 `[]`）、`codeAction`（`Diag::fixes` 与
  `parse::suggest_repairs` 的 `quickfix`）。

## 实测

- `tests/unit/test_lsp.cpp` 通过进程内 `istringstream/ostringstream` 驱动 `LspServer`，覆盖
  全部能力、中文 UTF-16 精确双向换算、`didOpen/didChange/didClose`、嵌套过程大纲、错误诊断
  hover、`codeAction` 及畸形帧/非法 JSON/未知方法/退出码。
- `python3 tools/lsp_smoke.py --pl0 <pl0.exe>` 启动真实子进程走通
  `initialize → initialized → didOpen → publishDiagnostics → hover → definition → references →
  documentSymbol → foldingRange → formatting → shutdown → exit`（退出码 0），并校验
  `vscode/**/*.json` 全部合法；CTest 名称为 `lsp.smoke`（`LABELS lsp`、`TIMEOUT 60`）。
- `rename` 在合法标识符/非关键字/同作用域不重名检查后，把候选编辑套用到源码副本并用 `rd` +
  `Profile::Advanced` 重新编译，核对错误数不增且所有标识符的绑定声明严格一一对应，拒绝
  `x→z`、`z→x`、`k→x` 等跨作用域名字捕获；`Content-Length` 上限 64 MiB，超大帧返回
  `-32700` 且不分配内存，非法帧头先读到空行再报错；生命周期补齐初始化前 `-32002`、关闭后
  `-32600`、处理器异常 `-32603` 兜底与非法 `method` 原样回传 `id`。
- 回归：`pl0_unit` 237 用例 0 失败；`run_cases` 207/0/0；`oracle` 核对 200 个（跳过 7 个 C−），
  不一致 0；`cross_engine_check` 198 程序（167 五视图全一致、31 首错一致）不一致 0。
- `vscode/` 提供严格 PL/0 子集的关键字/运算符高亮、语言配置与 `vscode-languageclient` 客户端
  （配置 `pl0.executablePath`，以 `pl0 lsp` 启动）。
