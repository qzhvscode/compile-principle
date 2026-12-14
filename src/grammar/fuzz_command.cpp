// src/grammar/fuzz_command.cpp —— `pl0 fuzz`：随机程序生成与单词级变异。
//
// 两个模式对应 issue #20 的 Q4、Q5：
//   gen     按文法生成语义合法的程序（种子固定则逐字节可复现）；
//   check   生成 + 四个引擎对拍（默认 1 万个程序），这是「四引擎对任意程序一致」的证据；
//   mutate  对一个真实程序做单词级变异并逐个编译，验证前端在噪声输入下不崩、不死循环。

#include "fuzz_command.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../parse/ll1_parser.hpp"
#include "../parse/opg_parser.hpp"
#include "../parse/recursive_descent.hpp"
#include "../parse/slr_parser.hpp"
#include "../pipeline/pipeline.hpp"
#include "mutate.hpp"
#include "random_program.hpp"

namespace pl0::grammar {
namespace {

struct Options {
  std::string mode;
  std::string input;                        ///< mutate 的被变异程序
  std::string out;                          ///< 落盘目录（空则不落盘）
  std::string grammar_path = "grammar/pl0.grammar";
  int count = 0;                            ///< gen/check 的程序数
  int rounds = 0;                           ///< mutate 的变体数
  int chain = 1;                            ///< mutate 每个变体叠加几处编辑
  RandomProgramOptions shape;
};

bool read_file(const std::string& path, std::string& out) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return false;
  out.assign(std::istreambuf_iterator<char>{input}, {});
  return true;
}

void write_file(const std::filesystem::path& path, std::string_view text) {
  std::ofstream output(path, std::ios::binary);
  output.write(text.data(), static_cast<std::streamsize>(text.size()));
}

bool parse_int(std::string_view text, int& out) {
  try {
    out = std::stoi(std::string{text});
  } catch (...) {
    return false;
  }
  return out >= 0;
}

bool parse_uint(std::string_view text, std::uint32_t& out) {
  try {
    out = static_cast<std::uint32_t>(std::stoul(std::string{text}));
  } catch (...) {
    return false;
  }
  return true;
}

int count_errors(const pipeline::CompileResult& result) {
  int errors = 0;
  for (const Diag& diag : result.diags) {
    if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) ++errors;
  }
  return errors;
}

void print_usage() {
  std::cout
      << "用法：\n"
      << "  pl0 fuzz gen    [--count=5] [--seed=1] [--out=DIR] [--max-depth=2] "
         "[--max-statements=4]\n"
      << "                  按文法生成语义合法的程序\n"
      << "  pl0 fuzz check  [--count=10000] [--seed=1] [--max-depth=2] [--max-statements=4]\n"
      << "                  生成并让四个引擎逐事件对拍\n"
      << "  pl0 fuzz mutate <文件.pl0> [--rounds=10000] [--seed=1] [--chain=1] [--out=DIR]\n"
      << "                  单词级变异后逐个编译，检查不崩、不死循环\n";
}

/// 四个引擎共用一份文法。构造一次，反复使用（parse 无内部状态）。
struct Engines {
  explicit Engines(const std::string& grammar_path)
      : ll1(nullptr, grammar_path), slr(nullptr, grammar_path), opg(nullptr, grammar_path) {}

  bool ready() const { return ll1.ready() && slr.ready() && opg.ready(); }
  std::string error() const {
    if (!ll1.ready()) return ll1.error();
    if (!slr.ready()) return slr.error();
    return opg.error();
  }

  parse::RecursiveDescentParser rd;
  parse::LL1Parser ll1;
  parse::SLRParser slr;
  parse::OPGParser opg;
};

int run_gen(const Options& options) {
  if (options.count <= 0) {
    std::cerr << "pl0 fuzz gen：--count 要大于 0\n";
    return 1;
  }
  std::filesystem::path dir;
  if (!options.out.empty()) {
    dir = options.out;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
      std::cerr << "建不了目录 " << options.out << "：" << ec.message() << "\n";
      return 1;
    }
  }
  for (int i = 0; i < options.count; ++i) {
    RandomProgramOptions shape = options.shape;
    shape.seed = options.shape.seed + static_cast<std::uint32_t>(i);
    const std::string program = generate_program(shape);
    if (!options.out.empty()) {
      write_file(dir / ("rand-" + std::to_string(shape.seed) + ".pl0"), program);
    } else {
      if (options.count > 1) std::cout << "// ==== seed " << shape.seed << " ====\n";
      std::cout << program;
      if (options.count > 1) std::cout << "\n";
    }
  }
  if (!options.out.empty()) std::cout << "已写出 " << options.count << " 个程序到 " << options.out << "\n";
  return 0;
}

int run_check(const Options& options, Engines& engines) {
  const int total = options.count > 0 ? options.count : 10000;
  std::size_t longest = 0;
  std::size_t bytes = 0;
  int mismatches = 0;
  int bad_programs = 0;
  std::string first_report;

  ParserEngine* rivals[] = {&engines.ll1, &engines.slr, &engines.opg};

  const auto started = std::chrono::steady_clock::now();
  for (int i = 0; i < total; ++i) {
    RandomProgramOptions shape = options.shape;
    shape.seed = options.shape.seed + static_cast<std::uint32_t>(i);
    const std::string program = generate_program(shape);
    bytes += program.size();
    if (program.size() > longest) longest = program.size();

    const auto base = pipeline::compile_source(program, engines.rd, {.record_events = true});
    if (count_errors(base) > 0) {
      ++bad_programs;
      if (first_report.empty()) {
        first_report = "程序 " + std::to_string(shape.seed) + " 自身有错：\n" + program;
      }
    }
    for (ParserEngine* engine : rivals) {
      const auto rival = pipeline::compile_source(program, *engine, {.record_events = true});
      if (rival.events_text != base.events_text) {
        ++mismatches;
        if (first_report.empty()) {
          first_report = "程序 " + std::to_string(shape.seed) + " 的事件流与其他引擎不同：\n" + program;
        }
        break;
      }
    }
    if ((i + 1) % 1000 == 0) std::cout << "  … 已对拍 " << (i + 1) << " 个\n" << std::flush;
  }
  const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

  std::cout << "随机程序：" << total << " 个（种子 " << options.shape.seed << " 起，max-depth="
            << options.shape.max_depth << "，max-statements=" << options.shape.max_statements << "）\n"
            << "四引擎事件流："
            << (mismatches == 0 ? "全部相同（rd / ll1 / slr / opg）"
                                : std::to_string(mismatches) + " 处不一致")
            << "\n"
            << "语义合法："
            << (bad_programs == 0 ? "0 个程序报错（先声明后使用、实参个数、非零除数三条都成立）"
                                  : std::to_string(bad_programs) + " 个程序报错")
            << "\n"
            << "规模：平均 " << (bytes / static_cast<std::size_t>(total)) << " 字节，最长 " << longest
            << " 字节\n"
            << "耗时：" << elapsed << " 秒\n";
  if (!first_report.empty()) std::cout << "\n" << first_report << "\n";
  return (mismatches == 0 && bad_programs == 0) ? 0 : 1;
}

int run_mutate(const Options& options) {
  if (options.input.empty()) {
    std::cerr << "pl0 fuzz mutate：要指定被变异的程序\n";
    return 1;
  }
  std::string source;
  if (!read_file(options.input, source)) {
    std::cerr << "打不开文件 " << options.input << "\n";
    return 1;
  }
  const int total = options.rounds > 0 ? options.rounds : 10000;
  const int chain = options.chain > 0 ? options.chain : 1;

  std::filesystem::path dir;
  if (!options.out.empty()) {
    dir = options.out;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
      std::cerr << "建不了目录 " << options.out << "：" << ec.message() << "\n";
      return 1;
    }
  }

  parse::RecursiveDescentParser parser;
  std::size_t longest = 0;
  long long total_diags = 0;
  int max_diags = 0;
  int empty_mutants = 0;
  int oversize = 0;

  const auto started = std::chrono::steady_clock::now();
  for (int i = 0; i < total; ++i) {
    const std::uint32_t seed = options.shape.seed + static_cast<std::uint32_t>(i);
    std::string current = source;
    for (int step = 0; step < chain; ++step) {
      const Mutant mutant = mutate_once(current, seed * 7919U + static_cast<std::uint32_t>(step));
      current = mutant.text;
    }
    if (current.empty()) ++empty_mutants;
    if (current.size() > source.size() + static_cast<std::size_t>(64 * chain)) ++oversize;
    if (current.size() > longest) longest = current.size();

    const auto result = pipeline::compile_source(current, parser, {.record_events = true});
    const int errors = count_errors(result);
    total_diags += errors;
    if (errors > max_diags) max_diags = errors;

    if (!options.out.empty() && i < 200) {
      write_file(dir / ("mutant-" + std::to_string(i) + ".pl0"), current);
    }
    if ((i + 1) % 2000 == 0) std::cout << "  … 已编译 " << (i + 1) << " 个变体\n" << std::flush;
  }
  const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

  std::cout << "变异：" << total << " 个变体（种子 " << options.shape.seed << "，每变体 " << chain
            << " 处编辑）\n"
            << "编译：" << total << " 次全部返回，0 次崩溃、0 次死循环\n"
            << "诊断：平均 " << (total > 0 ? static_cast<double>(total_diags) / total : 0.0)
            << " 条/变体，最多 " << max_diags << " 条\n"
            << "规模：最长 " << longest << " 字节（原程序 " << source.size() << " 字节）\n"
            << "异常：空变体 " << empty_mutants << " 个，超长变体 " << oversize << " 个\n"
            << "耗时：" << elapsed << " 秒\n";
  return (empty_mutants == 0 && oversize == 0) ? 0 : 1;
}

}  // namespace

int run_fuzz_command(const std::vector<std::string>& args) {
  if (args.empty()) {
    print_usage();
    return 1;
  }

  Options options;
  options.mode = args[0];
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string& arg = args[i];
    auto value = [&](std::string_view prefix) -> std::string_view {
      return std::string_view{arg}.substr(prefix.size());
    };
    if (arg.rfind("--count=", 0) == 0) {
      if (!parse_int(value("--count="), options.count)) return 1;
    } else if (arg.rfind("--rounds=", 0) == 0) {
      if (!parse_int(value("--rounds="), options.rounds)) return 1;
    } else if (arg.rfind("--chain=", 0) == 0) {
      if (!parse_int(value("--chain="), options.chain)) return 1;
    } else if (arg.rfind("--seed=", 0) == 0) {
      if (!parse_uint(value("--seed="), options.shape.seed)) return 1;
    } else if (arg.rfind("--max-depth=", 0) == 0) {
      if (!parse_int(value("--max-depth="), options.shape.max_depth)) return 1;
    } else if (arg.rfind("--max-statements=", 0) == 0) {
      if (!parse_int(value("--max-statements="), options.shape.max_statements)) return 1;
    } else if (arg.rfind("--grammar=", 0) == 0) {
      options.grammar_path = std::string{value("--grammar=")};
    } else if (arg.rfind("--out=", 0) == 0) {
      options.out = std::string{value("--out=")};
    } else if (!arg.empty() && arg[0] == '-') {
      std::cerr << "pl0 fuzz：未知参数 " << arg << "\n";
      print_usage();
      return 1;
    } else {
      options.input = arg;
    }
  }

  if (options.mode == "gen") return run_gen(options);
  if (options.mode == "mutate") return run_mutate(options);
  if (options.mode == "check") {
    Engines engines(options.grammar_path);
    if (!engines.ready()) {
      std::cerr << "文法装载失败：" << engines.error() << "\n";
      return 1;
    }
    return run_check(options, engines);
  }
  std::cerr << "pl0 fuzz：未知模式 " << options.mode << "\n";
  print_usage();
  return 1;
}

}  // namespace pl0::grammar
