// 极简单元测试框架（无外部依赖，离线可构建）。
//
// 用法：
//   #include "check.hpp"
//   TEST_CASE("词法：识别 :=") {
//     CHECK(1 + 1 == 2);
//     CHECK_EQ(pl0::op_name(pl0::Op::LIT), "LIT");
//   }
//
// 运行：build/bin/pl0_unit [名字子串]   —— 只跑名字含该子串的用例
#pragma once

#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace check {

struct Case {
  std::string name;
  std::function<void()> fn;
};

inline std::vector<Case>& registry() {
  static std::vector<Case> r;
  return r;
}

inline int& failures() {
  static int n = 0;
  return n;
}

struct Registrar {
  Registrar(std::string name, std::function<void()> fn) {
    registry().push_back({std::move(name), std::move(fn)});
  }
};

inline void fail(const char* file, int line, const std::string& what) {
  ++failures();
  std::cerr << file << ":" << line << ": 失败: " << what << "\n";
}

}  // namespace check

#define CHECK_CAT2(a, b) a##b
#define CHECK_CAT(a, b) CHECK_CAT2(a, b)

#define TEST_CASE(name)                                                       \
  static void CHECK_CAT(check_fn_, __LINE__)();                               \
  static ::check::Registrar CHECK_CAT(check_reg_, __LINE__)(name, CHECK_CAT(check_fn_, __LINE__)); \
  static void CHECK_CAT(check_fn_, __LINE__)()

#define CHECK(expr)                                              \
  do {                                                           \
    if (!(expr)) ::check::fail(__FILE__, __LINE__, #expr);       \
  } while (0)

#define CHECK_EQ(a, b)                                                         \
  do {                                                                         \
    const auto& check_a_ = (a);                                                \
    const auto& check_b_ = (b);                                                \
    if (!(check_a_ == check_b_)) {                                             \
      std::ostringstream check_os_;                                            \
      check_os_ << #a " == " #b "（实际：" << check_a_ << " vs " << check_b_ << "）"; \
      ::check::fail(__FILE__, __LINE__, check_os_.str());                      \
    }                                                                          \
  } while (0)
