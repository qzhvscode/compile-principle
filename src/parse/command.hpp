#pragma once

// src/parse/command.hpp —— 语法分析相关的子命令（负责人 A）。
//
//   pl0 coverage <文件...>   产生式覆盖率（合规 C02 的证据）
//   pl0 fix <文件>           代价最小错误修复建议（独创点⑩）
//
// 与 src/grammar/command.cpp、src/lex/command.cpp 同一套路：driver 只做调度，
// 实现留在模块内（`.cpp` 会被 CMake 自动编进 libpl0）。

#include <string>
#include <vector>

namespace pl0::parse {

/// 返回值：0 成功、1 参数或输入错误。
int run_coverage_command(const std::vector<std::string>& args);
int run_fix_command(const std::vector<std::string>& args);

}  // namespace pl0::parse
