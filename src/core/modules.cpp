#include "pl0/modules.hpp"

#include <array>

namespace pl0 {

namespace {
using S = ModuleStatus;
constexpr std::array kModules = {
    // dir               role  title                          milestone  status
    ModuleInfo{"include/pl0",   "全组", "公共契约（数据结构）",      "M0", S::InProgress},
    ModuleInfo{"src/lex",       "A",    "词法分析",                  "M1", S::Done},
    ModuleInfo{"src/grammar",   "A",    "文法工具（FIRST/FOLLOW/表）", "M3", S::InProgress},
    ModuleInfo{"src/parse",     "A",    "语法分析（四引擎）",        "M1", S::InProgress},
    ModuleInfo{"src/fuzz",      "A",    "随机程序与变异（四引擎对拍、噪声鲁棒）", "M3", S::InProgress},
    ModuleInfo{"src/pipeline",   "B",    "前端管线（ab/frontend-pipeline 时与 A 共管）", "M1", S::InProgress},
    ModuleInfo{"src/sema",      "B",    "语义分析与符号表",          "M1", S::InProgress},
    ModuleInfo{"src/ir",        "B",    "中间代码与回填",            "M1", S::InProgress},
    ModuleInfo{"src/explain",   "B",    "全链路溯源",                "M4", S::InProgress},
    ModuleInfo{"src/quiz",      "B",    "答辩自测",                  "M4", S::InProgress},
    ModuleInfo{"src/opt",       "C",    "优化（第 10 章）",          "M2", S::InProgress},
    ModuleInfo{"src/ssa",       "C",    "SSA / SCCP / GVN",          "M4", S::Planned},
    ModuleInfo{"src/egraph",    "C",    "e-graph 等价饱和",          "M4", S::Planned},
    ModuleInfo{"src/backend",   "D",    "存储分配与 P-code 生成",    "M1", S::InProgress},
    ModuleInfo{"src/vm",        "D",    "假想栈式机",                "M1", S::InProgress},
    ModuleInfo{"src/wasm",      "D",    "WebAssembly 后端",          "M4", S::InProgress},
    ModuleInfo{"src/llvm",      "D",    "LLVM IR 后端",              "M4", S::InProgress},
    ModuleInfo{"src/cminus",    "A",    "C− 前端",                   "M4", S::InProgress},
    ModuleInfo{"src/format",    "A",    "源码格式化",                "M5", S::InProgress},
    ModuleInfo{"src/lsp",       "A",    "语言服务器（LSP）",         "M5", S::InProgress},
    ModuleInfo{"src/incremental", "A",  "增量词法与语句级语法分析", "M5", S::InProgress},
    ModuleInfo{"src/driver",    "D",    "pl0 命令行",                "M1", S::InProgress},
    ModuleInfo{"oracle",        "C",    "Python 参考解释器与验证",   "M1", S::InProgress},
    ModuleInfo{"lsp",           "A+B",  "语言服务器",                "M5", S::Planned},
    ModuleInfo{"dap",           "D",    "调试适配器",                "M5", S::InProgress},
    ModuleInfo{"vscode",        "A",    "VS Code 插件",              "M5", S::Planned},
    ModuleInfo{"web",           "C",    "在线工作台",                "M5", S::Planned},
};
}  // namespace

std::span<const ModuleInfo> modules() noexcept { return kModules; }

std::string_view status_name(ModuleStatus s) noexcept {
  switch (s) {
    case ModuleStatus::Planned:    return "未开始";
    case ModuleStatus::InProgress: return "进行中";
    case ModuleStatus::Done:       return "已完成";
  }
  return "?";
}

}  // namespace pl0
