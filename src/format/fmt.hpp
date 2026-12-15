#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/diag.hpp"

namespace pl0::format {

/// 把 PL/0 源程序按统一规范排版。只做词法与语法分析，不进入语义/翻译阶段。
/// 成功时返回格式化后的 UTF-8 LF 文本；遇到任何词法或语法错误时返回 std::nullopt，
/// 并在 diags 中按词法/语法分析的原顺序给出诊断。
std::optional<std::string> format_pl0(std::string_view source, std::vector<Diag>& diags);

/// 处理 `pl0 fmt <file> [--check] [--write]`。
int run_fmt_command(const std::vector<std::string>& args);

}  // namespace pl0::format
