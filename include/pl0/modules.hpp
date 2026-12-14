// 模块登记表：pl0 doctor / pl0 --modules 据此显示各模块负责人与进度。
// 模块完成一个里程碑后，负责人在 src/core/modules.cpp 中更新自己那一行的 status。
#pragma once

#include <span>
#include <string_view>

namespace pl0 {

enum class ModuleStatus { Planned, InProgress, Done };

struct ModuleInfo {
  std::string_view dir;        ///< 源码目录，如 "src/lex"
  std::string_view role;       ///< A / B / C / D / 全组
  std::string_view title;      ///< 中文名
  std::string_view milestone;  ///< 首次需要交付的里程碑
  ModuleStatus status;
};

std::span<const ModuleInfo> modules() noexcept;
std::string_view status_name(ModuleStatus s) noexcept;

}  // namespace pl0
