#pragma once

#include <cstdint>
#include <string>

namespace pl0::fuzz {

/// 随机程序生成的规模与开关。
///
/// 生成器**按文法产生**，并在产生过程中维护作用域，所以输出天然满足语义合法的三条硬要求
/// （issue #20 Q4）：
///   1. 先声明后使用——只引用当前可见的名字；
///   2. 实参个数正确——过程名与形参表一起登记，调用时按登记的数量补齐；
///   3. 不出现编译期已知的除以 0——乘除链里 `/` 的右操作数强制取非零字面量。
/// 名字默认用全局计数器编号。遮蔽模式允许嵌套块重用外层同类别的名字。
struct RandomProgramOptions {
  std::uint32_t seed = 1;  ///< 种子固定则输出逐字节可复现
  bool shadow = false;    ///< 在嵌套块中允许同类声明遮蔽
  int max_consts = 2;      ///< 每个块最多几条常量
  int max_vars = 3;        ///< 每个块最多几个变量
  int max_procs = 2;       ///< 每个块最多几个过程
  int max_params = 2;      ///< 每个过程最多几个形参
  int max_statements = 4;  ///< 每个 Body 最多几条语句
  int max_depth = 2;       ///< 语句嵌套深度（if/while/复合语句）
  int max_terms = 3;       ///< 表达式里最多几个项
  std::uint32_t max_integer = 99;  ///< 整数字面量上限（远小于 2^31，不出 E1003）
};

/// 生成一个符合 `grammar/pl0.grammar` 且语义合法的 PL/0 源程序。
std::string generate_program(const RandomProgramOptions& options);

}  // namespace pl0::fuzz
