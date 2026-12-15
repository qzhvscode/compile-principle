# PL/0 Lens VS Code 扩展

本目录是 PL/0 严格语言（`include/pl0/token.hpp` 的 PL/0 严格子集，不含 C− 关键字）的
VS Code 扩展包：

- `package.json`：声明语言 `pl0`、后缀 `.pl0`、配置 `pl0.executablePath`，并依赖
  `vscode-languageclient` 以 stdio 启动 `pl0 lsp`；
- `extension.js`：读取 `pl0.executablePath`（默认 `pl0`），以 `["lsp"]` 参数启动语言客户端；
- `language-configuration.json`：标识符词法、括号与缩进规则；
- `syntaxes/pl0.tmLanguage.json`：关键字、运算符、数字与标识符的 TextMate 语法高亮；
- `README.md`：本说明。

## 功能

扩展通过 `pl0 lsp` 获得诊断、悬停、定义跳转、引用、重命名、文档大纲、折叠、格式化与快速修复。
在 VS Code 中安装依赖并加载扩展目录后，设置 `pl0.executablePath` 指向编译好的 `pl0` 可执行文件即可。

```sh
cd vscode
npm install
```

CI 不执行 npm；`tools/lsp_smoke.py` 会校验本目录下全部 `.json` 文件可被合法解析。
