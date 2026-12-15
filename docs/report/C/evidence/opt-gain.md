# 优化收益表（-O0 / -O1 / -O2）

> 由 `python tools/opt/gain_table.py --pl0 <pl0 可执行文件>` 生成，不要手改。改了优化器或用例后重新运行即可。

数据来自 `tests/cases` 中 status 为 active、期望正常运行的 144 个程序，共 275 组输入，全部是实测值（实现方案 §8 末段、合规 C20）。
三个级别的输出都与用例期望一致；trace 逐条数出的步数与 `run --json` 报告的 steps 一致。

- **四元式条数**：`pl0 dump --what=opt_quad`，各过程之和。**P-code 条数**：`pl0 build` 生成的指令条数。
- **执行步数**：VM 实际执行的指令条数，与机器快慢无关，所以不用秒表计时。
- **乘除次数**：trace 中实际执行的乘、除、取模指令条数。VM 里乘法和加法各算一步，而且后端把只用一次的临时量留在栈顶、不写回内存，所以 `10 * I + T1` 与强度削弱后的“取 t3、t3 加 10 写回”步数相同。强度削弱和删除归纳变量在这台 VM 上不减少执行步数，收益只体现在乘除次数上，所以单独列这一栏。
- **-O1** 依次运行：local（基本块内 DAG 优化（合并已知量、公共子表达式、常量与复写传播））、dce（删除不可达代码和无用赋值（活跃变量））。
- **-O2** 依次运行：local（基本块内 DAG 优化（合并已知量、公共子表达式、常量与复写传播））、branch（常量条件跳转化简、删除跳到下一条的无条件跳转）、licm（循环不变运算外提（代码外提三个条件））、iv（强度削弱与删除归纳变量）、dce（删除不可达代码和无用赋值（活跃变量））。
- -O1、-O2 生成 P-code 后，D 的后端还会做窥孔优化（`src/backend/backend.cpp`）：跳转到 JMP 的直接跳到终点、删除不可达指令、去掉加 0 和乘 1 这类恒等运算。它不写备注，表中 P-code 条数和执行步数包含它的效果；C 的 pass 一处没改、步数仍有变化的程序见第 6 节。

## 1. 合计

| 指标 | -O0 | -O1 | -O2 | -O2 比 -O0 |
|---|---:|---:|---:|---:|
| 四元式条数（144 个程序） | 2570 | 2419 | 2382 | -7.3% |
| P-code 条数 | 4876 | 4519 | 4485 | -8.0% |
| 执行步数（275 组输入） | 1268527 | 1264309 | 1264008 | -0.4% |
| 乘除次数 | 36765 | 34849 | 34067 | -7.3% |

执行步数的合计被少数长程序左右：`classic/sum_series` 一个程序就占 -O0 总步数的 67%（-O2 生效的 pass：—）。所以再按程序算一次：每个程序取各组输入步数之和，求 -O1、-O2 相对 -O0 的比值。

| 每个程序的步数比值（相对 -O0） | -O1 | -O2 |
|---|---:|---:|
| 几何平均 | 0.902 | 0.883 |
| 中位数 | 1.000 | 1.000 |
| 最小（收益最大） | 0.250 | 0.250 |
| 最大 | 1.000 | 1.120 |

| 执行步数与 -O0 相比 | -O1 | -O2 |
|---|---:|---:|
| 减少的输入组 | 72 | 82 |
| 不变的输入组 | 203 | 181 |
| 增加的输入组 | 0 | 12 |

峰值栈深：-O2 下有 28 组输入（10 个程序）比 -O0 深，最多深 3 个单元。优化后有的临时量要隔几条四元式再用（复用的公共子表达式、外提和递推出来的临时量、删掉赋值后保留下来的除法结果），后端不能再把它留在栈顶，要在活动记录里给它分配单元。

## 2. 按用例目录

| 目录 | 程序 | 输入组 | 步数 -O0 | -O1 | -O2 | -O2 比 -O0 | 乘除 -O0 | 乘除 -O2 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `classic/` | 28 | 113 | 1222564 | 1218833 | 1218833 | -0.3% | 35782 | 33953 |
| `errors/` | 2 | 2 | 25 | 21 | 21 | -16.0% | 0 | 0 |
| `grammar/` | 1 | 1 | 45 | 43 | 43 | -4.4% | 0 | 0 |
| `m0/` | 4 | 7 | 213 | 204 | 204 | -4.2% | 3 | 2 |
| `m1/` | 1 | 1 | 11 | 5 | 5 | -54.5% | 1 | 0 |
| `m3/` | 3 | 3 | 204 | 191 | 191 | -6.4% | 3 | 2 |
| `m4/` | 2 | 2 | 110 | 110 | 110 | 0 | 4 | 4 |
| `m6/` | 1 | 1 | 11 | 5 | 5 | -54.5% | 1 | 0 |
| `opt/` | 33 | 58 | 15508 | 15263 | 14981 | -3.4% | 874 | 40 |
| `runtime/` | 69 | 87 | 29836 | 29634 | 29615 | -0.7% | 97 | 66 |

## 3. 各 pass 的生效情况

“改动”是该 pass 报告“已优化”的备注条数（一条备注对应一处改写），“拒绝”是它报告“未优化”并说明原因的条数。

| pass | 内容 | -O1 生效程序 | -O1 改动 | -O1 拒绝 | -O2 生效程序 | -O2 改动 | -O2 拒绝 |
|---|---|---:|---:|---:|---:|---:|---:|
| `local` | 基本块内 DAG 优化（合并已知量、公共子表达式、常量与复写传播） | 43 | 301 | 35 | 50 | 334 | 42 |
| `branch` | 常量条件跳转化简、删除跳到下一条的无条件跳转 | — | — | — | 13 | 20 | 0 |
| `licm` | 循环不变运算外提（代码外提三个条件） | — | — | — | 7 | 11 | 26 |
| `iv` | 强度削弱与删除归纳变量 | — | — | — | 9 | 21 | 3 |
| `dce` | 删除不可达代码和无用赋值（活跃变量） | 38 | 149 | 1 | 45 | 165 | 1 |

## 4. -O2 执行步数减少最多的 10 组输入（按减少的步数排）

| 用例 | 输入 | 步数 -O0 | -O2 | 变化 | 乘除 -O0 | -O2 | -O2 生效的 pass |
|---|---|---:|---:|---:|---:|---:|---|
| `classic/armstrong` | （无） | 58517 | 54917 | -6.2% | 10800 | 9000 | local 4、dce 2 |
| `opt/sr_nested` | （无） | 373 | 285 | -23.6% | 24 | 0 | local 6、licm 2、iv 5、dce 2 |
| `runtime/division` | （无） | 90 | 25 | -72.2% | 13 | 0 | local 58、dce 28 |
| `opt/iv_negative_step` | （无） | 179 | 119 | -33.5% | 10 | 0 | local 4、licm 1、iv 2、dce 2 |
| `opt/licm_nested` | 2 5 | 264 | 220 | -16.7% | 12 | 1 | licm 2 |
| `opt/licm_nested` | -3 7 | 264 | 220 | -16.7% | 12 | 1 | licm 2 |
| `classic/collatz` | 27 | 2244 | 2203 | -1.8% | 111 | 111 | branch 1 |
| `runtime/backend/sum_triangle` | （无） | 273 | 233 | -14.7% | 0 | 0 | local 3、branch 1、dce 1 |
| `opt/sr_multiply` | （无） | 263 | 225 | -14.4% | 20 | 0 | local 5、iv 3、dce 1 |
| `runtime/precedence` | （无） | 55 | 19 | -65.5% | 7 | 0 | local 32、dce 16 |

## 5. 执行步数增加的输入组

目前有两种原因，都来自循环优化：

- 代码外提把不变运算、强度削弱把同族归纳变量的初值放到循环前的前置结点，每进入一次循环多算 2–4 步。循环一轮都不执行时（如 `licm_zero_iterations` 输入 5 0、`iv_odd_neq` 输入 100）这几步白算；循环执行了，乘法换成加法在这台 VM 上也省不回来（见开头“乘除次数”的说明）。
- 变量离开循环后还要用时（如 `iv_live_after`），强度削弱要新开临时量递推，原处多一条复写，每轮多 2 步。

| 用例 | 输入 | 步数 -O0 / -O1 / -O2 | -O2 生效的 pass |
|---|---|---:|---|
| `opt/iv_courseware_wrap` | 3 | 228 / 226 / 230 | local 9、iv 4、dce 4 |
| `opt/iv_courseware_wrap` | 1073741799 | 228 / 226 / 230 | local 9、iv 4、dce 4 |
| `opt/iv_courseware_wrap` | -1073741800 | 228 / 226 / 230 | local 9、iv 4、dce 4 |
| `opt/iv_live_after` | （无） | 100 / 100 / 112 | local 3、iv 1 |
| `opt/iv_odd_neq` | 100 | 8 / 8 / 12 | iv 2 |
| `opt/iv_odd_neq` | 99 | 21 / 21 / 23 | iv 2 |
| `opt/iv_overflow` | （无） | 10893 / 10893 / 10895 | local 2、iv 1 |
| `opt/iv_unknown_bound` | 5 | 99 / 99 / 101 | local 2、iv 1 |
| `opt/iv_unknown_bound` | 0 | 14 / 14 / 16 | local 2、iv 1 |
| `opt/iv_unknown_bound` | -3 | 14 / 14 / 16 | local 2、iv 1 |
| `opt/iv_unknown_bound` | 1 | 31 / 31 / 33 | local 2、iv 1 |
| `opt/licm_zero_iterations` | 5 0 | 16 / 15 / 19 | local 2、licm 1、dce 1 |

## 6. 无收益

181 组输入（涉及 91 个程序）在 -O2 下执行步数与 -O0 相同。其中 80 个程序 C 的 pass 一处都没改（四元式相同、没有“已优化”备注）；其余程序改了代码，但改动不在这组输入实际走到的路径上，或是步数相同的替换（如乘法换加法）。

一处都没改的程序中，9 个是专门检验“必须拒绝”的用例，本来就不该改：`opt/copy_then_modify`、`opt/cross_block`、`opt/cse_killed_by_call`、`opt/iv_call`、`opt/licm_call`、`opt/licm_condition1`、`opt/licm_condition2`、`opt/licm_condition3`、`opt/licm_read`。

另外 71 个程序四元式上没有可做的优化，多是递归、读入后直接输出，或循环里只有加减（如累加、辗转相除），没有可外提的不变运算和与归纳变量成线性关系的乘法：`classic/ackermann`、`classic/binomial`、`classic/euler_phi`、`classic/factorial_iterative`、`classic/fib_iterative`、`classic/fib_recursive`、`classic/gcd`、`classic/gcd_recursive`、`classic/hanoi`、`classic/isqrt`、`classic/kadane`、`classic/lcm`、`classic/leap_years`、`classic/log2`、`classic/max_min`、`classic/perfect`、`classic/prime_factors`、`classic/primes`、`classic/sum_series`、`classic/triangle`、`m0/fact_recursive`、`m0/nested_call`、`m4/explain_fact`、`m4/quiz_fact`、`runtime/backend/arg_expression`、`runtime/backend/copy_down`、`runtime/backend/cross_args`、`runtime/backend/divide_order`、`runtime/backend/eval_stack`、`runtime/backend/forward_sibling`、`runtime/backend/frame_resize`、`runtime/backend/guard_division`、`runtime/backend/lexical_cousin`、`runtime/backend/min_divisor`、`runtime/backend/multiply_low`、`runtime/backend/neg_min`、`runtime/backend/nested_recursion`、`runtime/backend/outer_read`、`runtime/backend/overflow_branch`、`runtime/backend/recursive_shadow`、`runtime/backend/relay_capture`、`runtime/backend/repeat_leaf`、`runtime/backend/repeat_read`、`runtime/backend/return_to_loop`、`runtime/backend/reverse_digits`、`runtime/backend/rotate_args`、`runtime/backend/sentinel`、`runtime/backend/shadow_read`、`runtime/backend/signed_bounds`、`runtime/backend/skip_trap`、`runtime/backend/stack_last_local`、`runtime/backend/subtract_order`、`runtime/backend/sum_on_return`、`runtime/backend/tree_return`、`runtime/backend/two_chains`、`runtime/backend/two_owners`、`runtime/dangling_else`、`runtime/deep_recursion`、`runtime/fact_recursive`、`runtime/five_levels`、`runtime/locals_zeroed`、`runtime/loop_edges`、`runtime/many_params`、`runtime/mutual_recursion`、`runtime/nested_accumulate`、`runtime/read_formats`、`runtime/recursion_order`、`runtime/relations`、`runtime/static_link_frames`、`runtime/static_scope`、`runtime/three_levels`。

C 的 pass 一处没改、执行步数却有变化的 5 个程序，变化全部来自后端窥孔：`classic/isqrt`（801 → 779）、`classic/triangle`（288 → 287）、`opt/licm_condition1`（238 → 230）、`opt/licm_condition2`（246 → 240）、`opt/licm_condition3`（176 → 174）。

## 7. 明细

每个程序一行，执行步数和乘除次数取各组输入之和；三个数依次是 -O0 / -O1 / -O2。每组输入的数字见同目录 `opt-gain.csv`。

| 用例 | 输入组 | 四元式 | P-code | 执行步数 | -O2 比 -O0 | 乘除次数 | -O2 生效的 pass |
|---|---:|---:|---:|---:|---:|---:|---|
| `classic/ackermann` | 4 | 30 / 30 / 30 | 51 / 51 / 51 | 45922 / 45922 / 45922 | 0 | 0 / 0 / 0 | — |
| `classic/armstrong` | 1 | 30 / 28 / 28 | 72 / 68 / 68 | 58517 / 54917 / 54917 | -6.2% | 10800 / 9000 / 9000 | local 4、dce 2 |
| `classic/binary` | 5 | 18 / 18 / 17 | 34 / 33 / 33 | 633 / 611 / 611 | -3.5% | 50 / 50 / 50 | branch 1 |
| `classic/binomial` | 4 | 30 / 30 / 30 | 56 / 56 / 56 | 13356 / 13356 / 13356 | 0 | 0 / 0 / 0 | — |
| `classic/collatz` | 4 | 19 / 19 / 18 | 35 / 34 / 34 | 2757 / 2709 / 2709 | -1.7% | 135 / 135 / 135 | branch 1 |
| `classic/digits` | 4 | 21 / 20 / 20 | 41 / 41 / 41 | 412 / 412 / 412 | 0 | 48 / 36 / 36 | local 2、dce 1 |
| `classic/euler_phi` | 4 | 26 / 26 / 26 | 50 / 50 / 50 | 4286 / 4286 / 4286 | 0 | 296 / 296 / 296 | — |
| `classic/factorial_iterative` | 5 | 13 / 13 / 13 | 23 / 23 / 23 | 590 / 590 / 590 | 0 | 40 / 40 / 40 | — |
| `classic/fib_iterative` | 3 | 16 / 16 / 16 | 29 / 29 / 29 | 213 / 213 / 213 | 0 | 0 / 0 / 0 | — |
| `classic/fib_recursive` | 4 | 21 / 21 / 21 | 39 / 39 / 39 | 39822 / 39822 / 39822 | 0 | 0 / 0 / 0 | — |
| `classic/gcd` | 6 | 14 / 14 / 14 | 26 / 26 / 26 | 294 / 294 / 294 | 0 | 24 / 24 / 24 | — |
| `classic/gcd_recursive` | 3 | 20 / 20 / 20 | 36 / 36 / 36 | 210 / 210 / 210 | 0 | 14 / 14 / 14 | — |
| `classic/hanoi` | 4 | 31 / 31 / 31 | 49 / 49 / 49 | 524 / 524 / 524 | 0 | 11 / 11 / 11 | — |
| `classic/isqrt` | 6 | 23 / 23 / 23 | 42 / 42 / 42 | 801 / 779 / 779 | -2.7% | 62 / 62 / 62 | — |
| `classic/kadane` | 3 | 23 / 23 / 23 | 40 / 40 / 40 | 279 / 279 / 279 | 0 | 0 / 0 / 0 | — |
| `classic/lcm` | 3 | 18 / 18 / 18 | 34 / 34 / 34 | 228 / 228 / 228 | 0 | 24 / 24 / 24 | — |
| `classic/leap_years` | 4 | 32 / 32 / 32 | 65 / 65 / 65 | 5330 / 5330 / 5330 | 0 | 528 / 528 / 528 | — |
| `classic/log2` | 4 | 12 / 12 / 12 | 21 / 21 / 21 | 568 / 568 / 568 | 0 | 40 / 40 / 40 | — |
| `classic/max_min` | 3 | 21 / 21 / 21 | 37 / 37 / 37 | 169 / 169 / 169 | 0 | 0 / 0 / 0 | — |
| `classic/palindrome` | 5 | 21 / 20 / 20 | 44 / 44 / 44 | 445 / 445 / 445 | 0 | 52 / 39 / 39 | local 2、dce 1 |
| `classic/pascal_row` | 3 | 16 / 15 / 15 | 35 / 33 / 33 | 387 / 361 / 361 | -6.7% | 26 / 26 / 26 | local 2、dce 1 |
| `classic/perfect` | 3 | 33 / 33 / 33 | 66 / 66 / 66 | 188875 / 188875 / 188875 | 0 | 23173 / 23173 / 23173 | — |
| `classic/power` | 6 | 18 / 18 / 17 | 33 / 32 / 32 | 506 / 494 / 494 | -2.4% | 52 / 52 / 52 | branch 1 |
| `classic/prime_factors` | 4 | 22 / 22 / 22 | 42 / 42 / 42 | 663 / 663 / 663 | 0 | 85 / 85 / 85 | — |
| `classic/primes` | 4 | 26 / 26 / 26 | 50 / 50 / 50 | 2850 / 2850 / 2850 | 0 | 276 / 276 / 276 | — |
| `classic/sum_series` | 3 | 17 / 17 / 17 | 33 / 33 / 33 | 853327 / 853327 / 853327 | 0 | 6 / 6 / 6 | — |
| `classic/triangle` | 7 | 36 / 36 / 36 | 65 / 65 / 65 | 288 / 287 / 287 | -0.3% | 0 / 0 / 0 | — |
| `classic/zeller` | 4 | 33 / 32 / 32 | 82 / 82 / 82 | 312 / 312 / 312 | 0 | 40 / 36 / 36 | local 2、dce 1 |
| `errors/e3008_unused` | 1 | 4 / 3 / 3 | 7 / 5 / 5 | 7 / 5 / 5 | -28.6% | 0 / 0 / 0 | dce 1 |
| `errors/e3009_shadowing` | 1 | 9 / 8 / 8 | 18 / 16 / 16 | 18 / 16 / 16 | -11.1% | 0 / 0 / 0 | local 1、dce 1 |
| `grammar/coverage_full` | 1 | 27 / 26 / 26 | 49 / 47 / 47 | 45 / 43 / 43 | -4.4% | 0 / 0 / 0 | local 1 |
| `m0/arithmetic` | 1 | 6 / 3 / 3 | 13 / 5 / 5 | 13 / 5 / 5 | -61.5% | 1 / 0 / 0 | local 5、dce 3 |
| `m0/branch_loop` | 1 | 14 / 14 / 13 | 26 / 25 / 25 | 61 / 60 / 60 | -1.6% | 0 / 0 / 0 | branch 1 |
| `m0/fact_recursive` | 4 | 21 / 21 / 21 | 36 / 36 / 36 | 112 / 112 / 112 | 0 | 2 / 2 / 2 | — |
| `m0/nested_call` | 1 | 15 / 15 / 15 | 27 / 27 / 27 | 27 / 27 / 27 | 0 | 0 / 0 / 0 | — |
| `m1/write_expr` | 1 | 5 / 3 / 3 | 11 / 5 / 5 | 11 / 5 / 5 | -54.5% | 1 / 0 / 0 | local 4、dce 2 |
| `m3/call_args` | 1 | 20 / 18 / 18 | 40 / 33 / 33 | 44 / 37 / 37 | -15.9% | 1 / 0 / 0 | local 4、licm 2、dce 2 |
| `m3/nested_control` | 1 | 43 / 43 / 42 | 77 / 76 / 76 | 126 / 124 / 124 | -1.6% | 0 / 0 / 0 | branch 1 |
| `m3/textbook_s23` | 1 | 15 / 14 / 14 | 34 / 30 / 30 | 34 / 30 / 30 | -11.8% | 2 / 2 / 2 | local 2、dce 1 |
| `m4/explain_fact` | 1 | 21 / 21 / 21 | 36 / 36 / 36 | 55 / 55 / 55 | 0 | 2 / 2 / 2 | — |
| `m4/quiz_fact` | 1 | 21 / 21 / 21 | 36 / 36 / 36 | 55 / 55 / 55 | 0 | 2 / 2 / 2 | — |
| `m6/textbook_attr` | 1 | 6 / 3 / 3 | 11 / 5 / 5 | 11 / 5 / 5 | -54.5% | 1 / 0 / 0 | local 5、dce 3 |
| `opt/call_kills_caller_local` | 1 | 17 / 16 / 16 | 35 / 33 / 33 | 35 / 33 / 33 | -5.7% | 1 / 1 / 1 | local 3、dce 1 |
| `opt/constant_branch` | 1 | 14 / 14 / 4 | 25 / 25 / 7 | 19 / 19 / 7 | -63.2% | 0 / 0 / 0 | local 4、branch 4、dce 4 |
| `opt/constant_folding` | 1 | 15 / 7 / 7 | 33 / 13 / 13 | 33 / 13 / 13 | -60.6% | 4 / 0 / 0 | local 19、dce 8 |
| `opt/copy_then_modify` | 1 | 11 / 11 / 11 | 20 / 20 / 20 | 20 / 20 / 20 | 0 | 0 / 0 / 0 | — |
| `opt/cross_block` | 2 | 14 / 14 / 14 | 25 / 25 / 25 | 46 / 46 / 46 | 0 | 0 / 0 / 0 | — |
| `opt/cse` | 2 | 21 / 14 / 14 | 55 / 27 / 27 | 110 / 54 / 54 | -50.9% | 6 / 4 / 4 | local 14、dce 7 |
| `opt/cse_killed_by_assign` | 1 | 11 / 10 / 10 | 19 / 17 / 17 | 19 / 17 / 17 | -10.5% | 0 / 0 / 0 | local 1、dce 1 |
| `opt/cse_killed_by_call` | 1 | 15 / 15 / 15 | 26 / 26 / 26 | 26 / 26 / 26 | 0 | 0 / 0 / 0 | — |
| `opt/dead_assignments` | 1 | 7 / 3 / 3 | 13 / 5 / 5 | 13 / 5 / 5 | -61.5% | 0 / 0 / 0 | local 2、dce 4 |
| `opt/fold_division` | 1 | 18 / 6 / 6 | 44 / 11 / 11 | 44 / 11 / 11 | -75.0% | 5 / 0 / 0 | local 24、dce 12 |
| `opt/fold_wraparound` | 1 | 14 / 6 / 6 | 31 / 11 / 11 | 31 / 11 / 11 | -64.5% | 2 / 0 / 0 | local 16、dce 8 |
| `opt/iv_call` | 1 | 15 / 15 / 15 | 27 / 27 / 27 | 97 / 97 / 97 | 0 | 4 / 4 / 4 | — |
| `opt/iv_courseware_wrap` | 3 | 19 / 17 / 16 | 35 / 33 / 37 | 684 / 678 / 690 | +0.9% | 66 / 33 / 3 | local 9、iv 4、dce 4 |
| `opt/iv_live_after` | 1 | 15 / 15 / 16 | 28 / 28 / 32 | 100 / 100 / 112 | +12.0% | 5 / 5 / 0 | local 3、iv 1 |
| `opt/iv_negative_step` | 1 | 11 / 10 / 8 | 22 / 18 / 16 | 179 / 139 / 119 | -33.5% | 10 / 10 / 0 | local 4、licm 1、iv 2、dce 2 |
| `opt/iv_odd_neq` | 3 | 10 / 10 / 9 | 17 / 17 / 19 | 76 / 76 / 80 | +5.3% | 4 / 4 / 3 | iv 2 |
| `opt/iv_overflow` | 1 | 13 / 13 / 14 | 26 / 26 / 28 | 10893 / 10893 / 10895 | +0.0% | 640 / 640 / 0 | local 2、iv 1 |
| `opt/iv_unknown_bound` | 4 | 14 / 14 / 15 | 27 / 27 / 29 | 158 / 158 / 166 | +5.1% | 6 / 6 / 0 | local 2、iv 1 |
| `opt/licm_body` | 3 | 18 / 18 / 18 | 32 / 32 / 34 | 336 / 336 / 294 | -12.5% | 15 / 15 / 3 | licm 2 |
| `opt/licm_call` | 2 | 22 / 22 / 22 | 44 / 44 / 44 | 224 / 224 / 224 | 0 | 6 / 6 / 6 | — |
| `opt/licm_condition1` | 2 | 21 / 21 / 21 | 38 / 38 / 38 | 238 / 230 / 230 | -3.4% | 0 / 0 / 0 | — |
| `opt/licm_condition2` | 3 | 22 / 22 / 22 | 40 / 40 / 40 | 246 / 240 / 240 | -2.4% | 0 / 0 / 0 | — |
| `opt/licm_condition3` | 3 | 23 / 23 / 23 | 42 / 42 / 42 | 176 / 174 / 174 | -1.1% | 0 / 0 / 0 | — |
| `opt/licm_division` | 2 | 13 / 12 / 12 | 22 / 22 / 22 | 52 / 52 / 52 | 0 | 2 / 2 / 2 | dce 1 |
| `opt/licm_header` | 3 | 11 / 11 / 11 | 21 / 21 / 21 | 126 / 126 / 102 | -19.0% | 9 / 9 / 3 | licm 1 |
| `opt/licm_nested` | 2 | 21 / 21 / 21 | 39 / 39 / 39 | 528 / 528 / 440 | -16.7% | 24 / 24 / 2 | licm 2 |
| `opt/licm_read` | 2 | 15 / 15 / 15 | 28 / 28 / 28 | 82 / 82 / 82 | 0 | 3 / 3 / 3 | — |
| `opt/licm_zero_iterations` | 2 | 15 / 14 / 14 | 25 / 24 / 26 | 71 / 69 / 71 | 0 | 3 / 3 / 2 | local 2、licm 1、dce 1 |
| `opt/read_kills_constant` | 2 | 6 / 5 / 5 | 10 / 8 / 8 | 20 / 16 / 16 | -20.0% | 0 / 0 / 0 | dce 1 |
| `opt/sr_live_after` | 1 | 15 / 15 / 13 | 28 / 28 / 26 | 100 / 100 / 90 | -10.0% | 5 / 5 / 0 | local 3、iv 2、dce 1 |
| `opt/sr_multiply` | 1 | 16 / 16 / 15 | 34 / 34 / 32 | 263 / 263 / 225 | -14.4% | 20 / 20 / 0 | local 5、iv 3、dce 1 |
| `opt/sr_nested` | 1 | 21 / 21 / 18 | 45 / 45 / 39 | 373 / 373 / 285 | -23.6% | 24 / 24 / 0 | local 6、licm 2、iv 5、dce 2 |
| `opt/textbook_p284` | 2 | 24 / 15 / 15 | 45 / 27 / 27 | 90 / 54 / 54 | -40.0% | 10 / 4 / 4 | local 12、dce 9 |
| `runtime/backend/alternating_io` | 1 | 17 / 17 / 16 | 30 / 29 / 29 | 71 / 69 / 69 | -2.8% | 0 / 0 / 0 | branch 1 |
| `runtime/backend/arg_expression` | 1 | 20 / 20 / 20 | 47 / 47 / 47 | 47 / 47 / 47 | 0 | 3 / 3 / 3 | — |
| `runtime/backend/conditional_call` | 1 | 23 / 23 / 19 | 43 / 43 / 35 | 36 / 36 / 31 | -13.9% | 0 / 0 / 0 | local 1、branch 3、dce 2 |
| `runtime/backend/copy_down` | 1 | 13 / 13 / 13 | 23 / 23 / 23 | 77 / 77 / 77 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/cross_args` | 1 | 18 / 18 / 18 | 28 / 28 / 28 | 36 / 36 / 36 | 0 | 2 / 2 / 2 | — |
| `runtime/backend/divide_order` | 1 | 14 / 14 / 14 | 28 / 28 / 28 | 28 / 28 / 28 | 0 | 5 / 5 / 5 | — |
| `runtime/backend/duplicate_args` | 1 | 17 / 17 / 17 | 29 / 29 / 29 | 29 / 29 / 29 | 0 | 0 / 0 / 0 | local 3 |
| `runtime/backend/empty_path` | 1 | 11 / 11 / 8 | 20 / 20 / 14 | 13 / 13 / 9 | -30.8% | 0 / 0 / 0 | local 1、branch 2、dce 1 |
| `runtime/backend/eval_stack` | 1 | 19 / 19 / 19 | 51 / 51 / 51 | 51 / 51 / 51 | 0 | 4 / 4 / 4 | — |
| `runtime/backend/forward_sibling` | 1 | 19 / 19 / 19 | 32 / 32 / 32 | 32 / 32 / 32 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/frame_resize` | 1 | 21 / 21 / 21 | 46 / 46 / 46 | 74 / 74 / 74 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/guard_division` | 1 | 11 / 11 / 11 | 19 / 19 / 19 | 49 / 49 / 49 | 0 | 3 / 3 / 3 | — |
| `runtime/backend/lexical_cousin` | 1 | 20 / 20 / 20 | 32 / 32 / 32 | 32 / 32 / 32 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/min_divisor` | 1 | 11 / 11 / 11 | 20 / 20 / 20 | 20 / 20 / 20 | 0 | 4 / 4 / 4 | — |
| `runtime/backend/multiply_low` | 1 | 13 / 13 / 13 | 25 / 25 / 25 | 25 / 25 / 25 | 0 | 6 / 6 / 6 | — |
| `runtime/backend/neg_min` | 1 | 10 / 10 / 10 | 16 / 16 / 16 | 14 / 14 / 14 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/nested_recursion` | 1 | 20 / 20 / 20 | 37 / 37 / 37 | 131 / 131 / 131 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/odd_negative` | 1 | 15 / 14 / 13 | 27 / 25 / 25 | 80 / 77 / 77 | -3.8% | 0 / 0 / 0 | local 2、branch 1、dce 1 |
| `runtime/backend/outer_read` | 1 | 12 / 12 / 12 | 21 / 21 / 21 | 21 / 21 / 21 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/overflow_branch` | 1 | 10 / 10 / 10 | 17 / 17 / 17 | 15 / 15 / 15 | 0 | 1 / 1 / 1 | — |
| `runtime/backend/param_and_global` | 1 | 18 / 17 / 17 | 31 / 29 / 29 | 31 / 29 / 29 | -6.5% | 1 / 1 / 1 | local 3、dce 1 |
| `runtime/backend/parameter_input` | 1 | 10 / 10 / 10 | 16 / 16 / 16 | 16 / 16 / 16 | 0 | 0 / 0 / 0 | local 1 |
| `runtime/backend/parent_param` | 1 | 14 / 14 / 14 | 24 / 24 / 24 | 24 / 24 / 24 | 0 | 0 / 0 / 0 | local 1 |
| `runtime/backend/recursive_shadow` | 1 | 16 / 16 / 16 | 29 / 29 / 29 | 79 / 79 / 79 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/relay_capture` | 1 | 16 / 16 / 16 | 29 / 29 / 29 | 45 / 45 / 45 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/repeat_leaf` | 1 | 15 / 15 / 15 | 27 / 27 / 27 | 9013 / 9013 / 9013 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/repeat_read` | 1 | 6 / 6 / 6 | 8 / 8 / 8 | 8 / 8 / 8 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/return_to_loop` | 1 | 13 / 13 / 13 | 23 / 23 / 23 | 91 / 91 / 91 | 0 | 5 / 5 / 5 | — |
| `runtime/backend/reverse_digits` | 1 | 16 / 16 / 16 | 33 / 33 / 33 | 105 / 105 / 105 | 0 | 11 / 11 / 11 | — |
| `runtime/backend/rotate_args` | 1 | 21 / 21 / 21 | 32 / 32 / 32 | 98 / 98 / 98 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/round_toward_zero` | 1 | 14 / 13 / 13 | 27 / 25 / 25 | 27 / 25 / 25 | -7.4% | 3 / 2 / 2 | local 2、dce 1 |
| `runtime/backend/sentinel` | 1 | 10 / 10 / 10 | 16 / 16 / 16 | 40 / 40 / 40 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/shadow_const` | 1 | 9 / 8 / 8 | 16 / 14 / 14 | 16 / 14 / 14 | -12.5% | 0 / 0 / 0 | local 2、dce 1 |
| `runtime/backend/shadow_read` | 1 | 12 / 12 / 12 | 22 / 22 / 22 | 22 / 22 / 22 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/sibling_local` | 1 | 12 / 11 / 11 | 25 / 23 / 23 | 25 / 23 / 23 | -8.0% | 0 / 0 / 0 | local 1、dce 1 |
| `runtime/backend/signed_bounds` | 1 | 17 / 17 / 17 | 29 / 29 / 29 | 24 / 24 / 24 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/skip_trap` | 1 | 11 / 11 / 11 | 17 / 17 / 17 | 11 / 11 / 11 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/stack_last_local` | 1 | 16 / 16 / 16 | 26 / 26 / 26 | 26 / 26 / 26 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/subtract_order` | 1 | 14 / 14 / 14 | 26 / 26 / 26 | 26 / 26 / 26 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/sum_on_return` | 1 | 16 / 16 / 16 | 30 / 30 / 30 | 80 / 80 / 80 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/sum_triangle` | 1 | 23 / 21 / 20 | 43 / 37 / 36 | 273 / 237 / 233 | -14.7% | 0 / 0 / 0 | local 3、branch 1、dce 1 |
| `runtime/backend/tree_return` | 1 | 20 / 20 / 20 | 38 / 38 / 38 | 575 / 575 / 575 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/two_chains` | 1 | 16 / 16 / 16 | 31 / 31 / 31 | 99 / 99 / 99 | 0 | 0 / 0 / 0 | — |
| `runtime/backend/two_owners` | 1 | 15 / 15 / 15 | 29 / 29 / 29 | 29 / 29 / 29 | 0 | 1 / 1 / 1 | — |
| `runtime/backend/untaken_read` | 1 | 9 / 9 / 5 | 15 / 15 / 8 | 14 / 14 / 8 | -42.9% | 0 / 0 / 0 | local 2、branch 2、dce 2 |
| `runtime/backend/value_snapshot` | 1 | 12 / 11 / 11 | 21 / 19 / 19 | 21 / 19 / 19 | -9.5% | 1 / 0 / 0 | local 5、dce 1 |
| `runtime/constants` | 1 | 13 / 6 / 6 | 28 / 11 / 11 | 28 / 11 / 11 | -60.7% | 3 / 0 / 0 | local 13、dce 7 |
| `runtime/dangling_else` | 4 | 12 / 12 / 12 | 20 / 20 / 20 | 57 / 57 / 57 | 0 | 0 / 0 / 0 | — |
| `runtime/deep_recursion` | 1 | 15 / 15 / 15 | 27 / 27 / 27 | 16017 / 16017 / 16017 | 0 | 0 / 0 / 0 | — |
| `runtime/division` | 1 | 41 / 13 / 13 | 90 / 25 / 25 | 90 / 25 / 25 | -72.2% | 13 / 0 / 0 | local 58、dce 28 |
| `runtime/fact_recursive` | 4 | 21 / 21 / 21 | 36 / 36 / 36 | 112 / 112 / 112 | 0 | 2 / 2 / 2 | — |
| `runtime/five_levels` | 1 | 35 / 35 / 35 | 72 / 72 / 72 | 98 / 98 / 98 | 0 | 0 / 0 / 0 | — |
| `runtime/locals_zeroed` | 1 | 20 / 20 / 20 | 40 / 40 / 40 | 110 / 110 / 110 | 0 | 3 / 3 / 3 | — |
| `runtime/loop_edges` | 3 | 25 / 25 / 25 | 45 / 45 / 45 | 195 / 195 / 195 | 0 | 0 / 0 / 0 | — |
| `runtime/many_params` | 1 | 35 / 35 / 35 | 74 / 74 / 74 | 106 / 106 / 106 | 0 | 9 / 9 / 9 | — |
| `runtime/mutual_recursion` | 1 | 29 / 29 / 29 | 51 / 51 / 51 | 252 / 252 / 252 | 0 | 0 / 0 / 0 | — |
| `runtime/nested_accumulate` | 1 | 24 / 24 / 24 | 45 / 45 / 45 | 279 / 279 / 279 | 0 | 0 / 0 / 0 | — |
| `runtime/odd` | 5 | 9 / 9 / 8 | 16 / 15 / 15 | 62 / 60 / 60 | -3.2% | 0 / 0 / 0 | branch 1 |
| `runtime/param_shadows_global` | 1 | 12 / 11 / 11 | 21 / 19 / 19 | 21 / 19 / 19 | -9.5% | 1 / 0 / 0 | local 3、dce 1 |
| `runtime/precedence` | 1 | 26 / 10 / 10 | 55 / 19 / 19 | 55 / 19 / 19 | -65.5% | 7 / 0 / 0 | local 32、dce 16 |
| `runtime/read_formats` | 4 | 11 / 11 / 11 | 18 / 18 / 18 | 72 / 72 / 72 | 0 | 0 / 0 / 0 | — |
| `runtime/recursion_order` | 1 | 14 / 14 / 14 | 24 / 24 / 24 | 64 / 64 / 64 | 0 | 0 / 0 / 0 | — |
| `runtime/relations` | 4 | 34 / 34 / 34 | 59 / 59 / 59 | 176 / 176 / 176 | 0 | 0 / 0 / 0 | — |
| `runtime/sibling_procedures` | 1 | 13 / 12 / 12 | 27 / 25 / 25 | 27 / 25 / 25 | -7.4% | 0 / 0 / 0 | local 1、dce 1 |
| `runtime/static_link_frames` | 1 | 18 / 18 / 18 | 34 / 34 / 34 | 82 / 82 / 82 | 0 | 0 / 0 / 0 | — |
| `runtime/static_scope` | 1 | 13 / 13 / 13 | 26 / 26 / 26 | 30 / 30 / 30 | 0 | 0 / 0 / 0 | — |
| `runtime/three_levels` | 1 | 33 / 33 / 33 | 67 / 67 / 67 | 95 / 95 / 95 | 0 | 4 / 4 / 4 | — |
| `runtime/value_params` | 1 | 23 / 23 / 23 | 47 / 47 / 47 | 61 / 61 / 61 | 0 | 0 / 0 / 0 | local 2 |
| `runtime/wraparound` | 1 | 25 / 11 / 11 | 48 / 21 / 21 | 48 / 21 / 21 | -56.2% | 5 / 0 / 0 | local 33、dce 14 |
