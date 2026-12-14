#pragma once

#include <string>
#include <vector>

namespace pl0::grammar {

/// `pl0 fuzz` 的入口：随机程序生成（Q4）与单词级变异（Q5）。
/// 参数里第一个是模式：gen / check / mutate。
int run_fuzz_command(const std::vector<std::string>& args);

}  // namespace pl0::grammar
