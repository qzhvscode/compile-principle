#pragma once

// src/lex/command.hpp —— `pl0 dfa` 子命令（负责人 A）。
//
// 与 src/grammar/command.cpp 同一套路：driver 只做调度，实现放在本模块，
// 输出既给报告抄表格，也给答辩现场演示（等价性判定 + 最短反例）。

#include <string>
#include <vector>

namespace pl0::lex {

/// 返回值：0 成功、1 参数或输入错误、2 尚未实现。
int run_dfa_command(const std::vector<std::string>& args);

}  // namespace pl0::lex
