// src/fuzz/fuzz_command.cpp —— `pl0 fuzz`：随机程序生成与单词级变异。
//
// 两个模式对应 issue #20 的 Q4、Q5：
//   gen     按文法生成语义合法的程序（种子固定则逐字节可复现）；
//   check   生成 + 四个引擎对拍（默认 1 万个程序）；
//   mutate  对一个真实程序做单词级变异，记录四引擎的异常与诊断。

#include "fuzz_command.hpp"

#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <tuple>
#include <utility>
#include <vector>

#include "../parse/ll1_parser.hpp"
#include "../parse/opg_parser.hpp"
#include "../parse/recursive_descent.hpp"
#include "../parse/slr_parser.hpp"
#include "../ir/ir_json.hpp"
#include "../pipeline/pipeline.hpp"
#include "../sema/sema_json.hpp"
#include "mutate.hpp"
#include "random_program.hpp"

namespace pl0::fuzz {
namespace {

struct Options {
  std::string mode;
  std::string input;                        ///< mutate 的被变异程序
  std::string out;                          ///< 落盘目录（空则不落盘）
  std::string grammar_path;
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

bool write_file(const std::filesystem::path& path, std::string_view text) {
  std::ofstream output(path, std::ios::binary);
  output.write(text.data(), static_cast<std::streamsize>(text.size()));
  output.close();
  if (output) return true;
  std::cerr << "写入失败：" << path << "\n";
  return false;
}

template <typename Int>
bool parse_number(std::string_view text, Int& out) {
  const auto end = text.data() + text.size();
  const auto result = std::from_chars(text.data(), end, out);
  if constexpr (std::is_signed_v<Int>) {
    if (out < 0) return false;
  }
  return result.ec == std::errc{} && result.ptr == end;
}

bool is_error(const Diag& diag) {
  return diag.severity == Severity::Error || diag.severity == Severity::Fatal;
}

bool has_errors(const pipeline::CompileResult& result) {
  for (const Diag& diag : result.diags) {
    if (is_error(diag)) return true;
  }
  return false;
}

// 导出器使用紧凑 JSON。逐个跳过完整字符串，仅删除名为 prov、值为整数的成员。
std::string without_prov(std::string_view json) {
  std::string result;
  result.reserve(json.size());
  std::size_t copied = 0;
  for (auto start = json.find('"'); start != json.npos; start = json.find('"', start)) {
    auto end = json.find_first_of("\\\"", start + 1);
    while (end != json.npos && json[end] == '\\') {
      end = json.find_first_of("\\\"", end + 2);
    }
    if (end == json.npos) break;
    constexpr std::string_view member = R"("prov":)";
    if (json.substr(start).starts_with(member)) {
      auto stop = start + member.size();
      while (stop < json.size() && json[stop] >= '0' && json[stop] <= '9') ++stop;
      if (stop > start + member.size() && stop < json.size() &&
          (json[stop] == ',' || json[stop] == '}')) {
        result.append(json.substr(copied, start - copied));
        if (!result.empty() && result.back() == ',') {
          result.pop_back();
        } else if (json[stop] == ',') {
          ++stop;
        }
        copied = stop;
        start = stop;
        continue;
      }
    }
    start = end + 1;
  }
  result.append(json.substr(copied));
  return result;
}

constexpr std::array<std::string_view, 3> kJsonViews{"quad", "symtab", "backpatch"};
constexpr std::array<std::string_view, 4> kEngineNames{"rd", "ll1", "slr", "opg"};

std::array<std::string, kJsonViews.size()> comparison_json(const pipeline::CompileResult& result) {
  return {result.module ? without_prov(ir::quad_json(*result.module)) : "[]",
          without_prov(sema::symtab_json(result.symbols, result.hidden)),
          result.module ? without_prov(ir::backpatch_json(result.ledger)) : "[]"};
}

void print_usage() {
  std::cout
      << "用法：\n"
      << "  pl0 fuzz gen    [--count=5] [--seed=1] [--out=DIR] [--max-depth=2] "
         "[--max-statements=4] [--shadow]\n"
      << "                  按文法生成语义合法的程序\n"
      << "  pl0 fuzz check  [--count=10000] [--seed=1] [--max-depth=2] [--max-statements=4] [--shadow] [--out=DIR]\n"
      << "                  生成并对拍四引擎的事件流、四元式、符号表与回填\n"
      << "  pl0 fuzz mutate <文件.pl0> [--rounds=10000] [--seed=1] [--chain=1] [--out=DIR]\n"
      << "                  单词级变异后用四引擎逐个编译，统计异常与诊断\n"
      << "  --grammar=PATH 指定文法文件，默认使用内嵌 PL/0 文法\n";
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

  std::array<ParserEngine*, 4> all() { return {&rd, &ll1, &slr, &opg}; }

  parse::RecursiveDescentParser rd;
  parse::LL1Parser ll1;
  parse::SLRParser slr;
  parse::OPGParser opg;
};

bool prepare_output(const std::filesystem::path& dir) {
  if (dir.empty()) return true;
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (!ec) return true;
  std::cerr << "建不了目录 " << dir << "：" << ec.message() << "\n";
  return false;
}

int run_gen(const Options& options) {
  if (options.count <= 0) {
    std::cerr << "pl0 fuzz gen：--count 要大于 0\n";
    return 1;
  }
  const std::filesystem::path dir(options.out);
  if (!prepare_output(dir)) return 1;
  for (int i = 0; i < options.count; ++i) {
    RandomProgramOptions shape = options.shape;
    shape.seed = options.shape.seed + static_cast<std::uint32_t>(i);
    const std::string program = generate_program(shape);
    if (!options.out.empty()) {
      if (!write_file(dir / ("rand-" + std::to_string(shape.seed) + ".pl0"), program)) return 1;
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

  const auto parsers = engines.all();
  const std::filesystem::path dir(options.out);
  if (!prepare_output(dir)) return 1;

  const auto started = std::chrono::steady_clock::now();
  for (int i = 0; i < total; ++i) {
    RandomProgramOptions shape = options.shape;
    shape.seed = options.shape.seed + static_cast<std::uint32_t>(i);
    const std::string program = generate_program(shape);
    bytes += program.size();
    if (program.size() > longest) longest = program.size();

    const auto base = pipeline::compile_source(program, engines.rd, {.record_events = true});
    bool invalid = has_errors(base);
    const auto base_json = comparison_json(base);
    bool mismatch = false;
    for (std::size_t j = 1; j < parsers.size(); ++j) {
      const auto rival = pipeline::compile_source(program, *parsers[j], {.record_events = true});
      invalid = has_errors(rival) || invalid;
      const bool different_events = rival.events_text != base.events_text;
      const auto rival_json = comparison_json(rival);
      if (different_events || rival_json != base_json) {
        mismatch = true;
        if (first_report.empty()) {
          first_report = "种子 " + std::to_string(shape.seed) + " 的 rd / " +
                         std::string{kEngineNames[j]} + " 对拍不一致：";
          if (different_events) first_report += " events";
          for (std::size_t k = 0; k < kJsonViews.size(); ++k) {
            if (rival_json[k] != base_json[k]) {
              first_report += ' ';
              first_report += kJsonViews[k];
            }
          }
          first_report += "\n" + program;
        }
      }
    }
    if (mismatch) ++mismatches;
    if (invalid) {
      ++bad_programs;
      if (first_report.empty()) {
        first_report = "种子 " + std::to_string(shape.seed) + " 生成的程序报错：\n" + program;
      }
    }
    if ((mismatch || invalid) && !dir.empty() &&
        !write_file(dir / ("rand-" + std::to_string(shape.seed) + ".pl0"), program)) return 1;
    if ((i + 1) % 1000 == 0) std::cout << "  … 已对拍 " << (i + 1) << " 个\n" << std::flush;
  }
  const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

  std::cout << "随机程序：" << total << " 个（种子 " << options.shape.seed << " 起，max-depth="
            << options.shape.max_depth << "，max-statements=" << options.shape.max_statements << "）\n"
            << "四引擎对拍（events / quad / symtab / backpatch）："
            << (mismatches == 0 ? "全部相同（rd / ll1 / slr / opg）"
                                : std::to_string(mismatches) + " 处不一致")
            << "\n"
            << "语义合法："
            << (bad_programs == 0 ? "0 个程序报错"
                                  : std::to_string(bad_programs) + " 个程序报错")
            << "\n"
            << "规模：平均 " << (bytes / static_cast<std::size_t>(total)) << " 字节，最长 " << longest
            << " 字节\n"
            << "耗时：" << elapsed << " 秒\n";
  if (!first_report.empty()) std::cout << "\n" << first_report << "\n";
  return (mismatches == 0 && bad_programs == 0) ? 0 : 1;
}

using DiagSite = std::tuple<DiagCode, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;

DiagSite diagnostic_site(const Diag& diag) {
  const auto& range = diag.range;
  return {diag.code, range.file, range.begin.offset, range.begin.line, range.begin.col};
}

std::optional<DiagSite> first_frontend_error(const std::vector<Diag>& diags) {
  for (const auto& diag : diags) {
    if (is_error(diag) && diag.code >= 1000 && diag.code < 3000) return diagnostic_site(diag);
  }
  return std::nullopt;
}

bool same_diagnostics(const std::vector<Diag>& a, const std::vector<Diag>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const auto& end_a = a[i].range.end;
    const auto& end_b = b[i].range.end;
    if (diagnostic_site(a[i]) != diagnostic_site(b[i]) ||
        std::tie(end_a.offset, end_a.line, end_a.col) != std::tie(end_b.offset, end_b.line, end_b.col) ||
        a[i].severity != b[i].severity || a[i].message != b[i].message) return false;
  }
  return true;
}

struct MutationStats {
  int exceptions = 0;
  int error_rounds = 0;
  std::uint64_t errors = 0;
  std::map<DiagCode, int> first_errors;

  void record(const pipeline::CompileResult& result) {
    bool first = true;
    for (const Diag& diag : result.diags) {
      if (!is_error(diag)) continue;
      ++errors;
      if (first) {
        ++error_rounds;
        ++first_errors[diag.code];
        first = false;
      }
    }
  }
};

int run_mutate(const Options& options, Engines& engines) {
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

  const std::filesystem::path dir(options.out);
  if (!prepare_output(dir)) return 1;
  const auto parsers = engines.all();
  std::array<MutationStats, kEngineNames.size()> stats;
  int first_disagreements = 0;
  int full_disagreements = 0;
  std::size_t longest = 0;

  const auto started = std::chrono::steady_clock::now();
  for (int i = 0; i < total; ++i) {
    const std::uint32_t seed = options.shape.seed + static_cast<std::uint32_t>(i);
    std::string current = source;
    for (int step = 0; step < chain; ++step) {
      const Mutant mutant = mutate_once(current, seed * 7919U + static_cast<std::uint32_t>(step));
      current = mutant.text;
    }
    if (current.size() > longest) longest = current.size();
    bool exception = false;
    std::array<std::vector<Diag>, kEngineNames.size()> all_diags;
    for (std::size_t j = 0; j < parsers.size(); ++j) {
      try {
        auto result = pipeline::compile_source(current, *parsers[j]);
        stats[j].record(result);
        all_diags[j] = std::move(result.diags);
      } catch (...) {
        ++stats[j].exceptions;
        exception = true;
        std::cerr << kEngineNames[j] << " 编译变体时抛出异常（种子 " << seed << "）\n";
      }
    }
    const auto base = first_frontend_error(all_diags.front());
    bool different_first = exception;
    bool different_full = exception;
    for (std::size_t j = 1; j < all_diags.size(); ++j) {
      different_first = different_first || first_frontend_error(all_diags[j]) != base;
      different_full = different_full || !same_diagnostics(all_diags.front(), all_diags[j]);
    }
    if (different_first && ++first_disagreements <= 8) {
      std::cout << "首错不一致（种子 " << seed << "）：";
      for (std::size_t j = 0; j < all_diags.size(); ++j) {
        std::cout << ' ' << kEngineNames[j] << '=';
        if (const auto site = first_frontend_error(all_diags[j])) {
          std::cout << 'E' << std::get<0>(*site) << '@' << std::get<2>(*site);
        } else {
          std::cout << "无";
        }
      }
      std::cout << "\n" << current << "\n";
    }
    if (different_full) ++full_disagreements;
    if (!dir.empty() && (i < 200 || exception || (different_first && first_disagreements <= 8)) &&
        !write_file(dir / ("mutant-" + std::to_string(i) + ".pl0"), current)) return 1;
    if ((i + 1) % 2000 == 0) std::cout << "  … 已编译 " << (i + 1) << " 个变体\n" << std::flush;
  }
  const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

  std::cout << "变异：" << total << " 个变体（种子 " << options.shape.seed << "，每变体 " << chain
            << " 处编辑）\n"
            << "规模：最长 " << longest << " 字节（原程序 " << source.size() << " 字节）\n"
            << "耗时：" << elapsed << " 秒\n";
  const auto report_rate = [&](std::string_view label, int mismatches) {
    std::cout << label << "：" << 100.0 * (total - mismatches) / total << "%"
              << "（" << total - mismatches << "/" << total << "）\n";
  };
  report_rate("首错一致率", first_disagreements);
  report_rate("完整诊断列表一致率", full_disagreements);
  int exit_code = first_disagreements == 0 ? 0 : 1;
  for (std::size_t j = 0; j < stats.size(); ++j) {
    const auto& entry = stats[j];
    std::cout << kEngineNames[j] << "：完成 " << total - entry.exceptions << "/" << total
              << "，异常 " << entry.exceptions << "，含错误诊断 " << entry.error_rounds
              << " 轮 / " << entry.errors << " 条，首个错误码：";
    for (const auto& [code, count] : entry.first_errors) std::cout << " E" << code << '=' << count;
    if (entry.first_errors.empty()) std::cout << "无";
    std::cout << "\n";
    if (entry.exceptions != 0) exit_code = 1;
  }
  return exit_code;
}

}  // namespace

int run_fuzz_command(const std::vector<std::string>& args) {
  if (args.empty() || args[0] == "--help") {
    print_usage();
    return args.empty() ? 1 : 0;
  }

  Options options;
  options.mode = args[0];
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string& arg = args[i];
    auto value = [&](std::string_view prefix) -> std::string_view {
      return std::string_view{arg}.substr(prefix.size());
    };
    if (arg.rfind("--count=", 0) == 0) {
      if (!parse_number(value("--count="), options.count)) return 1;
    } else if (arg.rfind("--rounds=", 0) == 0) {
      if (!parse_number(value("--rounds="), options.rounds)) return 1;
    } else if (arg.rfind("--chain=", 0) == 0) {
      if (!parse_number(value("--chain="), options.chain)) return 1;
    } else if (arg.rfind("--seed=", 0) == 0) {
      if (!parse_number(value("--seed="), options.shape.seed)) return 1;
    } else if (arg.rfind("--max-depth=", 0) == 0) {
      if (!parse_number(value("--max-depth="), options.shape.max_depth)) return 1;
    } else if (arg.rfind("--max-statements=", 0) == 0) {
      if (!parse_number(value("--max-statements="), options.shape.max_statements)) return 1;
    } else if (arg == "--shadow") {
      options.shape.shadow = true;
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
  if (options.mode == "check" || options.mode == "mutate") {
    Engines engines(options.grammar_path);
    if (!engines.ready()) {
      std::cerr << "文法装载失败：" << engines.error() << "\n";
      return 1;
    }
    if (options.mode == "check") return run_check(options, engines);
    return run_mutate(options, engines);
  }
  std::cerr << "pl0 fuzz：未知模式 " << options.mode << "\n";
  print_usage();
  return 1;
}

}  // namespace pl0::fuzz
