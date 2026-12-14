#pragma once

// src/grammar/command.hpp —— 文法工具的命令行入口。
//
// 实现放在 src/grammar（负责人 A 的目录），
// src/driver 只做参数解析与调度，不写编译逻辑。

#include <string>
#include <vector>

namespace pl0::grammar {

/// 处理 `pl0 grammar` 的参数。成功返回 0，失败返回非 0。
///
/// 用法：
///   pl0 grammar --first --follow --select --ll1 [--grammar=<路径>]
/// 不带参数时打印摘要：非终结符数、产生式数、动作数与冲突数。
int run_grammar_command(const std::vector<std::string>& args);

}  // namespace pl0::grammar
