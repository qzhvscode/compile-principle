# PL/0 语言服务器（`src/lsp`）

- **负责人**：A
- **里程碑**：M5

## 启动

```sh
pl0 lsp
```

通过标准输入/输出提供 JSON-RPC 2.0 over stdio 的 Language Server Protocol 服务；Windows 下
入口会先把 stdin/stdout 设为二进制模式（`_setmode(..., _O_BINARY)`），避免文本模式的
`\r\n` 转换破坏 `Content-Length` 字节计数。`pl0 lsp --help` 只打印用法到 stdout。

## 模块

- `json.hpp` / `json.cpp`：零第三方依赖的 JSON 值、解析/序列化与
  `Content-Length: N\r\n\r\n<UTF-8 JSON>` 帧读写；支持字符串转义、`\uXXXX` 与 UTF-16 代理对，
  非法 JSON、畸形帧、缺 `Content-Length`、短帧体均返回错误而不崩溃。`Content-Length` 有
  64 MiB 上限，超限/非整数时先把当前帧头读到空行再报错，避免残留帧头污染下一帧。
- `convert.hpp` / `convert.cpp`：编译器 `SourcePos`（行 1 起、列按 UTF-8 字节）与 LSP
  `Position`（行 0 起、列按 UTF-16 码元）的双向换算，正确处理中文（3 字节/1 码元）与
  emoji 代理对（4 字节/2 码元）；另提供 `SourceRange`、字节偏移与文档末尾位置换算。
- `server.hpp` / `server.cpp`：`LspServer`（可注入 `std::istream`/`std::ostream` 做进程内单测）
  与 `run_lsp_command`。

## 协议支持

- **生命周期**：`initialize`（声明能力）、`initialized`、`shutdown`、`exit`（收到 shutdown 后
  退出码 0，否则 1）、`$/cancelRequest` 静默忽略；`initialize` 之前的请求返回 `-32002`
  ServerNotInitialized，`shutdown` 之后的非 `exit` 请求返回 `-32600` InvalidRequest；未知请求
  返回标准 JSON-RPC `-32601` MethodNotFound，畸形帧/非法 JSON 返回 `-32700` Parse error，
  处理器异常带 `id` 时兜底返回 `-32603` InternalError、通知静默忽略；非法 `method` 且能读出
  `id` 时原样回传该 `id`。
- **文档同步（Full，`textDocumentSync = 1`）**：
  - `textDocument/didOpen` / `didChange`：用 `RecursiveDescentParser`、`Profile::Advanced`、
    `record_events = true` 重新 `compile_source`，按 URI 缓存 `CompileResult` 与
    `ExplainIndex`，并推送 `textDocument/publishDiagnostics`（`severity`：error/fatal→1、
    warning→2、note→3；`code` 为 `"E3001"` 形式；`message` 带上 `diag_catalog` 标题）；
  - `textDocument/didClose`：清理缓存并推送空诊断数组。
- **请求能力**：
  - `textDocument/hover`：基于 `ExplainIndex` 输出 Markdown——符号种类/层次/偏移或值/声明位置、
    本次引用层差、直接相关四元式前 5 条，以及该位置诊断与 `diag_catalog` 百科说明；
  - `textDocument/definition`：返回符号声明 `Location`；
  - `textDocument/references`：返回 `xref` 中全部成功引用，按 `context.includeDeclaration`
    决定是否包含声明；
  - `textDocument/prepareRename` / `textDocument/rename`：校验新名称是合法 PL/0 标识符
    （字母开头、仅字母数字、非关键字）且不与同作用域已有名字冲突（非法返回 `-32602`）；
    随后把候选 `WorkspaceEdit` 套用到源码副本并用 `rd` + `Profile::Advanced` 重新编译，核对
    错误数不增加且每个标识符（符号声明与全部引用）的绑定声明严格一一对应，任何跨作用域名字
    捕获都会以“重命名会改变名字绑定”拒绝；合法时返回覆盖声明与全部引用的 `WorkspaceEdit`；
  - `textDocument/documentSymbol`：由 `explain::build_ast` 生成层级大纲，`Program` 下挂
    `Const`/`Var`/`Procedure`（过程递归支持嵌套）；
  - `textDocument/foldingRange`：输出所有跨行的 `Body` 与 `ProcItem` 折叠区间；
  - `textDocument/formatting`：调用 `pl0::format::format_pl0`，成功返回替换整份文档的单条
    `TextEdit`，有词法/语法错误时返回 `[]`；
  - `textDocument/codeAction`：对请求范围内的诊断，返回 `Diag::fixes` 与
    `parse::suggest_repairs` 产生的 `quickfix` 动作。

## 测试

- `tests/unit/test_lsp.cpp`：进程内驱动 `LspServer`，覆盖 JSON/帧、UTF-16 中文双向换算、
  全部请求能力、`didOpen/didChange/didClose`、嵌套过程大纲、错误诊断与 `codeAction`、
  畸形帧/非法 JSON/未知方法/未 shutdown 的 exit。
- `tools/lsp_smoke.py`：启动真实 `pl0 lsp` 子进程（二进制管道），依次验证
  `initialize → initialized → didOpen → publishDiagnostics → hover → definition → references →
  documentSymbol → foldingRange → formatting → shutdown → exit`，并校验 `vscode/**/*.json`；
  注册为 CTest `lsp.smoke`（`LABELS lsp`，`TIMEOUT 60`，`PYTHONUTF8=1`）。
- `vscode/`：VS Code 扩展包（语言注册、`pl0.executablePath` 配置、语法高亮、语言配置与
  `vscode-languageclient` stdio 客户端）。
