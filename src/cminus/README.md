# C− 第二源语言前端、语义与四元式翻译

- **负责人**：**前端归 A（刘有康）**（`lexer`、`parser`、`grammar`、`bnf_map`、`event_check`），**语义与翻译归 B（钱梓恒）**（`sema`、`translator`）
- **首次交付**：M4
- **方案出处**：实现方案 §2.4、契约 [docs/contracts.md](../../docs/contracts.md) §4 & §6

## 职责与依赖边界

- **A 侧前端**：独立完成 C− 词法扫描与 LL(1) 预测递归下降分析，输出复用 `Event`/`EventKind` 的规范事件流（`CmNontermId` / `CmActionId` 自 1001 起）。
- **B 侧语义与翻译**：消费 A 侧规范事件流，完成分层符号表、静态语义检查（`E3001`–`E3012`）与单遍四元式翻译，产出与 C-2 扩展契约兼容的共享 `pl0::Module`，直接对接 D 后端 `compile_module` 与栈式 VM。
- **依赖方向**：`src/cminus/{sema,translator}` 仅依赖 `include/pl0`、`src/lex/name_table`、`src/ir`（`QuadBuilder`/`PatchList`）与 `src/explain`（`ProvRegistry`），严禁依赖 `src/sema` 与 `src/pipeline`。

## 存储模型与内置函数槽位方案

1. **合成主程序与函数分层**：
   - `SymId = 0`（`$program`，`level = -1`）对应合成主程序函数（`proc 0, level 0`），持有全部全局变量与全局数组（`scope = 0, level = 0`），指令序列固定为 `Enter`、`Call main 0`、`Ret`；
   - 每个 C− 函数声明在全局第 0 层（`int` 为 `SymKind::Func`，`void` 为 `SymKind::Proc`），函数体为第 1 层；
   - 函数形参自偏移 3 起依次分配（标量为 `Param`，数组形参复用 `RefParam` 占 1 指针槽），函数内全部局部变量与局部数组（含嵌套复合语句块内声明）均在同一函数帧中紧接形参递增分配（块作用域仅影响名字查找与 `E3009` 遮蔽提示，不复用帧槽）。
2. **内置函数 `input` / `output`**：
   - 预置在全局词法查找表中，**不写入 `Module.symbols`**（避免违反 `QuadBuilder::finish_module` 对每个 `Proc`/`Func` 必须拥有已建 `Function` 的不变量）；
   - `output(e)` 直接翻译为 `(Write, e, -, -)`；
   - `input()` 经核实 D 后端（`src/backend/module.cpp` 与 `src/backend/backend.cpp`）原生支持 `(Read, -, -, %t)` 为临时量分配槽位并发射 `RED 0, slot`，无需额外隐藏局部槽；结果被丢弃（`input();`）或参与任意表达式均由后端正常落槽。

## 延迟取值（零回溯翻译）

为在单遍事件流中无回溯处理 `Expression -> SimpleExpression AssignTail`：
- `Factor` / `FactorTail` 不立即加载值，而是产出位置描述 `PlaceKind`：`ScalarSym`（标量符号）、`ArrayElem`（局部/全局数组 `(Array, idx)`）、`RefParamElem`（数组形参 `(RefParam, idx)`）、`ArrayBase`（数组名本身）、`RValue`（已求值 `Operand`）、`VoidVal`、`FuncRef`、`ErrorVal`。
- **作为右值使用**（如二元运算左操作数在收到运算符时、实参求值、赋值右侧、条件判断、返回值）：调用 `materialize_int` 按需加载——`ArrayElem` 发射 `LoadIdx`，`RefParamElem` 按 C-2 N2 契约先发射 `Add(ptr, idx, addr)` 再 `LoadInd(addr, -, res)`。
- **作为赋值目标**（`@assign`）：直接根据左侧位置描述发射 `Assign`、`StoreIdx` 或 `Add(ptr, idx, addr)` + `StoreInd`，并返回右值以支持右结合链式赋值（`a = b = 3`）。
- **比较运算**：位于 `if`/`while` 最外层条件时保留 `PendingCompare`，由 `@if_then`/`@while_do` 直接发 `Jrop` + `Jmp`；处于值上下文（如 `x = (a < b)`）时当场用两次回填物化为 `0`/`1` 临时量。

## 回填与溯源说明

- 全部控制流跳转（`if`/`if-else`/`while` 与值上下文比较）与函数内所有 `return` 出口统一经由 `QuadBuilder` 的 `makelist`/`merge`/`backpatch` 管理：`return e;` 发射 `RetVal e` + 待填 `Jmp` 并入当前函数出口链，`@fun_end` 统一回填至末尾唯一 `Ret`，确保函数结束零未回填跳转。
- 若 `int` 函数存在未显式 `return` 的控制流路径（静态仅报 `E3011` 警告）并顺序落到末尾 `Ret`，返回槽（`B - 1`）保留未写入的旧值，调用方不得依赖该路径的返回值。
- 每条四元式登记 `ProvRegistry`（`Stage::Quad`）并把精确 `.cm` 源码区间写入 `sources()`，传入 `backend::ModuleLayout` 后可使运行时错误（如 `BND` 越界 `E5000`）精确定位至 `.cm` 行号。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 `CMakeLists.txt`。
- 单元测试：A 侧前端见 `tests/unit/test_cminus.cpp`，B 侧语义与翻译实跑见 `tests/unit/test_cminus_sema.cpp`；手算四元式标准见 `tests/cminus/gcd/expected-quads.md`，语义负例集见 `tests/cminus/sema/*.cm`。
