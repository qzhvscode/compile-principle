// pl0 命令行总入口（负责人 D）。
// 子命令表与方案 §11.1 一致；尚未实现的子命令会提示负责人和里程碑，退出码 2。
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "backend_commands.hpp"
#include "course_commands.hpp"
#include "pl0/modules.hpp"
#include "pl0/version.hpp"
#include "../grammar/command.hpp"
#include "../format/fmt.hpp"
#include "../fuzz/fuzz_command.hpp"
#include "../lex/command.hpp"
#include "../lsp/server.hpp"
#include "../parse/command.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

struct Command {
  std::string_view name;
  std::string_view usage;
  std::string_view summary;
  std::string_view owner;
  std::string_view milestone;
  int (*handler)(std::string_view command, const std::vector<std::string>& args);  // nullptr = 尚未实现
};

int cmd_help(std::string_view, const std::vector<std::string>& args);
int cmd_version(std::string_view, const std::vector<std::string>& args);
int cmd_doctor(std::string_view, const std::vector<std::string>& args);
// 文法工具的实现放在 src/grammar（负责人 A），driver 只做调度。
int cmd_grammar(std::string_view, const std::vector<std::string>& args) {
  return pl0::grammar::run_grammar_command(args);
}
// 词法 DFA 的生成与等价性判定放在 src/lex（负责人 A）。
int cmd_dfa(std::string_view, const std::vector<std::string>& args) {
  return pl0::lex::run_dfa_command(args);
}
// 产生式覆盖率（C02）与代价最小修复（⑩）放在 src/parse（负责人 A）。
int cmd_coverage(std::string_view, const std::vector<std::string>& args) {
  return pl0::parse::run_coverage_command(args);
}
int cmd_fix(std::string_view, const std::vector<std::string>& args) {
  return pl0::parse::run_fix_command(args);
}
// 随机程序生成（Q4）与单词级变异（Q5）放在 src/grammar（负责人 A）。
int cmd_fuzz(std::string_view, const std::vector<std::string>& args) {
  return pl0::fuzz::run_fuzz_command(args);
}
// 源码格式化放在 src/format（负责人 A）。
int cmd_fmt(std::string_view, const std::vector<std::string>& args) {
  return pl0::format::run_fmt_command(args);
}
// 语言服务器放在 src/lsp（负责人 A）。
int cmd_lsp(std::string_view, const std::vector<std::string>& args) {
  return pl0::lsp::run_lsp_command(args);
}

constexpr Command kCommands[] = {
    {"run",     "pl0 run <file> [--lang=pl0|cminus] [-O0|-O1|-O2] [--remarks] [--profile=basic|advanced] [--input=3]",
                "编译并在假想机上运行（编译无错时自动执行）", "D", "M1", run_backend_command},
    {"build",   "pl0 build <file> [--lang=pl0|cminus] --target=pcode|wasm|llvm -o <out>", "只编译，输出目标代码", "D", "M2", run_backend_command},
    {"exec",    "pl0 exec <file.pcode>", "直接执行 P-code 文件", "D", "M2", run_backend_command},
    {"dump",    "pl0 dump <file> [--lang=pl0|cminus] --what=<视图>[,<视图>...] [--profile=basic|advanced] [--json] [-o 文件]",
                "常用视图为 tokens、events、symtab、xref、quad、backpatch、prov、pcode。高级档可查 reductions、backpatch_bottom_up、bottom_up_equal。", "全组", "M1", run_backend_command},
    {"trace",   "pl0 trace <file> [--lang=pl0|cminus]", "逐条打印 VM 执行轨迹（I/T/B/P 与栈）", "D", "M2", run_backend_command},
    {"fmt",     "pl0 fmt <file> [--check] [--write]", "格式化源程序", "A", "M5", cmd_fmt},
    {"lsp",     "pl0 lsp", "语言服务器（JSON-RPC 2.0 over stdio）", "A", "M5", cmd_lsp},
    {"lint",    "pl0 lint <file>", "静态检查（未赋值、未使用等警告）", "B", "M3", nullptr},
    {"explain", "pl0 explain <file> [--lang=pl0|cminus] --at 行:列 [--input=3] [--json] | pl0 explain E2003", "按源码位置查四元式、指令与实际访问地址，或查询诊断编号", "B/D", "M4", run_course_command},
    {"quiz",    "pl0 quiz <file> [--topic frame|backpatch|all] [--kinds 题型] [--seed N] [--count K] [--answers | --grade 作答.json] [--json]", "答辩自测出题与判题", "B/D", "M4", run_course_command},
    {"check",   "pl0 check <file> --what=quad|backpatch|symtab|xref|frame|forms --answer 文件 [--base N] [--bottom-up] [--json]", "逐项核对手算结果并定位首个差异", "B/D", "M4", run_course_command},
    {"grammar", "pl0 grammar --first --follow --select --ll1 --slr --railroad", "文法工具", "A", "M3", cmd_grammar},
    {"dfa",     "pl0 dfa [--spec|--nfa|--dfa|--min-dfa|--equiv|--scan <文件>] [--break=<改错名>]",
                "词法 DFA：正规式→NFA→最小 DFA、等价性判定与表驱动扫描", "A", "M4", cmd_dfa},
    {"coverage","pl0 coverage <文件.pl0>... [--all]", "产生式覆盖率（合规 C02 的证据）", "A", "M2", cmd_coverage},
    {"fix",     "pl0 fix <文件.pl0> [--limit=3] [--window=3] [--max-cost=2]",
                "代价最小的语法错误修复建议（独创点⑩）", "A", "M4", cmd_fix},
    {"fuzz",    "pl0 fuzz gen|check|mutate [--count=|--rounds=] [--seed=] [--chain=] [--shadow] [--out=DIR] [--grammar=PATH]",
                "随机程序生成（四引擎对拍）与单词级变异", "A", "M3", cmd_fuzz},
    {"debug",   "pl0 debug <file>", "交互式（可逆）调试", "D", "M4", run_backend_command},
    {"session", "pl0 session <file> [--input=3]", "调试适配器 JSON 会话", "D", "M5", run_backend_command},
    {"profile", "pl0 profile <file>", "性能剖析（行计数、调用树、火焰图）", "D", "M4", run_backend_command},
    {"test",    "pl0 test", "运行内置用例", "C", "M2", nullptr},
    {"doctor",  "pl0 doctor", "检查运行环境并列出各模块进度", "D", "M0", cmd_doctor},
    {"version", "pl0 version", "显示版本", "D", "M0", cmd_version},
    {"help",    "pl0 help [子命令]", "显示帮助", "D", "M0", cmd_help},
};

const Command* find_command(std::string_view name) {
  for (const auto& c : kCommands) {
    if (c.name == name) return &c;
  }
  return nullptr;
}

int cmd_help(std::string_view, const std::vector<std::string>& args) {
  if (!args.empty()) {
    if (const Command* c = find_command(args[0])) {
      std::cout << c->usage << "\n  " << c->summary << "\n  负责人 " << c->owner
                << "，计划里程碑 " << c->milestone << (c->handler ? "" : "（尚未实现）") << "\n";
      return 0;
    }
    std::cerr << "未知子命令：" << args[0] << "\n";
    return 1;
  }
  std::cout << "PL/0 Lens " << pl0::kVersion << " —— 可解释、可验证、可交互的 PL/0 编译系统\n\n"
            << "用法：pl0 <子命令> [参数]\n\n子命令：\n";
  for (const auto& c : kCommands) {
    std::string name{c.name};
    name.resize(9, ' ');
    std::cout << "  " << name << c.summary << (c.handler ? "" : "  [待实现]") << "\n";
  }
  std::cout << "\n用 pl0 help <子命令> 查看详细用法。\n";
  return 0;
}

int cmd_version(std::string_view, const std::vector<std::string>&) {
  std::cout << "pl0 " << pl0::kVersion << "\n";
  return 0;
}

int cmd_doctor(std::string_view, const std::vector<std::string>&) {
  std::cout << "PL/0 Lens " << pl0::kVersion << "\n";
#if defined(__clang__)
  std::cout << "编译器：Clang " << __clang_major__ << "." << __clang_minor__ << "\n";
#elif defined(__GNUC__)
  std::cout << "编译器：GCC " << __GNUC__ << "." << __GNUC_MINOR__ << "\n";
#elif defined(_MSC_VER)
  std::cout << "编译器：MSVC " << _MSC_VER << "\n";
#endif
  std::cout << "C++ 标准：" << __cplusplus << "\n\n模块进度：\n";
  for (const auto& m : pl0::modules()) {
    std::cout << "  [" << pl0::status_name(m.status) << "] " << m.role << "\t" << m.milestone << "\t"
              << m.dir << "  " << m.title << "\n";
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  // Windows 把启动参数保存在 UTF-16 命令行中，目录名可能含中文。
  (void)argc;
  (void)argv;
  int count = 0;
  auto wide = CommandLineToArgvW(GetCommandLineW(), &count);
  if (!wide) return 1;
  std::vector<std::string> args;
  for (int i = 1; i < count; ++i) {
    int bytes = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
    if (bytes == 0) {
      LocalFree(wide);
      return 1;
    }
    std::string value(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, value.data(), bytes, nullptr, nullptr);
    value.pop_back();
    args.push_back(value);
  }
  LocalFree(wide);
#else
  std::vector<std::string> args(argv + 1, argv + argc);
#endif
  if (args.empty() || args[0] == "-h" || args[0] == "--help") return cmd_help("help", {});
  if (args[0] == "--version" || args[0] == "-V") return cmd_version("version", {});

  const Command* cmd = find_command(args[0]);
  if (cmd == nullptr) {
    std::cerr << "pl0: 未知子命令 '" << args[0] << "'，用 pl0 help 查看全部子命令。\n";
    return 1;
  }
  args.erase(args.begin());
  if (cmd->handler == nullptr) {
    std::cerr << "pl0 " << cmd->name << "：尚未实现（负责人 " << cmd->owner << "，计划里程碑 "
              << cmd->milestone << "）。\n";
    return 2;
  }
  return cmd->handler(cmd->name, args);
}
