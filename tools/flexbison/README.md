# Flex/Bison 对照前端（Q2）

本目录在 Linux CI 的独立 `flexbison` job 中构建，用 Flex/Bison 重写一份 PL/0 严格子集的对照前端，
与主线手写 C++ 前端（`src/lex/lexer.cpp` + `src/parse/recursive_descent.cpp`）做词法流、
接受/拒绝判定与首错行号对拍。**默认 `PL0_FLEX_BISON=OFF`**，不进入 Windows 构建，也不属于
`src/`，避免被 `GLOB_RECURSE src/*.cpp` 误编译。

- `pl0.l`：15 个关键字与全部运算符/界符（`:=` `<=` `>=` `<>` 等），标识符 `[A-Za-z][A-Za-z0-9]*`，
  整数越界按 E1003 记词法错误并取值 0；孤立 `:` 记 E1002；其余非法字节按 C++ 规则跳过并记 E1001。
  逐字节维护行、UTF-8 字节列与偏移，CRLF 按一个换行计。
- `pl0.y`：按 `grammar/pl0.grammar` 69 条产生式逐条转写（注释 `/* rule n */`），忽略动作符号；
  悬空 else 由 Bison 默认移进消解，`%expect 1` 锁定唯一冲突。
- `main.c`：`--tokens` 输出与 C++ token 同构的 JSON（kind/name/lexeme/value/line/col/offset）；
  `--parse` 输出 `{"accept":true|false,"line":N}`。
- `CMakeLists.txt`：`find_package(FLEX/BISON REQUIRED)`，独立目标 `pl0_flexbison`（不继承
  `-Werror`），注册 CTest `flexbison.compare`（`LABELS flexbison`）。
- `compare.py`：对 `tests/cases/**/*.pl0` 与 `pl0 fuzz gen --count=2000 --seed=1` 生成的程序，
  断言词法流 100% 一致、接受/拒绝与 RD 100% 一致（词法/语法错误判定），输出首错行号一致率、
  吞吐量（MB/s）与代码行数对比。

本地（Linux）：

```sh
cmake -S . -B build-flexbison -DPL0_FLEX_BISON=ON
cmake --build build-flexbison --parallel --target pl0 pl0_flexbison
ctest --test-dir build-flexbison -L flexbison --output-on-failure
```
