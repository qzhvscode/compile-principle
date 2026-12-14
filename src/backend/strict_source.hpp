#pragma once
#include <iosfwd>
#include <string>
namespace pl0::backend {
// D 模块单独演示时的严格 PL/0 入口；全组前端可直接提交同格式四元式。
std::string lower_source(std::istream& in);
}  // namespace pl0::backend
