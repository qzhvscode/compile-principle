# 报告图表、校验与排版工具链（`tools/report`）

本目录提供课程设计报告全套自动化工具，满足“图表一律由程序生成（独创点⑫）、函数表与源码强制一致、Word 排版逐字节可复现”的工程规范。

## 工具清单与用法

### 1. 自动插图生成器（`figures.py`）

纯 Python 标准库、零网络依赖，调用 `pl0 grammar --railroad` 与 `pl0 dump --profile=advanced` 一次性生成全部 47 张 SVG 与 5 个 DOT 文件（内置零边穿节点几何断言），双跑逐字节一致：

```sh
python3 tools/report/figures.py --pl0 <pl0 可执行文件路径> --out docs/report/figures
```

### 2. 附录主要函数与代码片段核验器（`check_functions.py`）

自动解析 `docs/report/B/16-appendix.md` 中含「函数名」「所属文件」列的函数说明表，校验每个函数在声明的源码文件中确有真实定义；同时逐行比对 16.3 节每段关键代码与标注源文件是否逐行一致，任一缺失或篡改即返回非零退出码：

```sh
python3 tools/report/check_functions.py
```

### 3. 确定性 Word 总报告生成器（`build_docx.py`）

严格按最新课程设计报告模板规格（`楷体_GB2312`、原词原序 9 大一级标题 + 1 个末尾附录、8 份专题附录含 `D/接口与联调.md`）确定性组装全书，依赖见 `tools/report/requirements.txt`（SVG 光栅化优先调用本机 `Inkscape` 以保证中文 300 dpi 清晰无退化，禁用 `cairosvg`）：

```sh
# 生成草稿版 .docx（输出到仓库外目录，切勿提交 .docx/.pdf/PNG 缓存进仓库）
python3 tools/report/build_docx.py --out D:\compiler-principle\final-deliverables

# 终稿闸门校验模式（存在待填心得、封面空白横线或待同步注记时拒绝生成）
python3 tools/report/build_docx.py --out D:\compiler-principle\final-deliverables --cover cover.json --final

# 可选：在 Windows 上通过 Word COM 更新目录页码并额外导出预览 PDF（不修改原确定性 .docx）
python3 tools/report/build_docx.py --out D:\compiler-principle\final-deliverables --preview-pdf
```
