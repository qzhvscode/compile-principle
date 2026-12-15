#include "course_commands.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>

#include "../backend/module.hpp"
#include "../pipeline/explain.hpp"
#include "../quiz/handcheck.hpp"
#include "../vm/vm.hpp"
#include "quiz_answers.hpp"
#include "source_input.hpp"

namespace pl0::driver {
namespace {
using std::string;
using std::string_view;
namespace json = explain::json_text;

template <typename T>
T number(string_view s) {
  T n{};
  auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
  if (s.empty() || ec != std::errc{} || end != s.data() + s.size())
    throw std::invalid_argument("无效数字 " + string(s));
  return n;
}

std::vector<quiz::QuestionKind> topics(string_view list) {
  using K = quiz::QuestionKind;
  constexpr std::array kinds{K::LevelDiff,           K::FrameLayout,  K::BackpatchTarget,
                             K::BackpatchOrder,      K::Postfix,      K::Triples,
                             K::IndirectOrder,       K::SemanticRule, K::AttributeValue,
                             K::AttributeDependency, K::ExplainChain};
  if (list == "all") return {};
  std::vector<K> chosen;
  while (true) {
    const auto cut = list.find(',');
    const auto item = list.substr(0, cut);
    const auto it = std::ranges::find(kinds, item, quiz::kind_name);
    if (it != kinds.end())
      chosen.push_back(*it);
    else if (item == "frame")
      chosen.insert(chosen.end(), {K::LevelDiff, K::FrameLayout});
    else if (item == "backpatch")
      chosen.insert(chosen.end(), {K::BackpatchTarget, K::BackpatchOrder});
    else
      throw std::invalid_argument("未知题型 " + string(item));
    if (cut == list.npos) return chosen;
    list.remove_prefix(cut + 1);
  }
}

struct Options {
  string file, engine{kDefaultParser}, method = "quad", answer, grade, lang;
  std::optional<Profile> profile;
  std::optional<std::pair<std::uint32_t, std::uint32_t>> at;
  std::optional<string> input;
  bool as_json = false, keys = false, explicit_parser = false;
  quiz::QuizOptions quiz;
  quiz::HandcheckOptions check;
};

Options parse_options(string_view cmd, const std::vector<string>& args) {
  Options o;
  for (size_t i = 0; i < args.size(); ++i) {
    string_view arg = args[i];
    if (!arg.starts_with('-')) {
      if (!o.file.empty()) throw std::invalid_argument("只需一个源码文件或诊断编号");
      o.file = arg;
      continue;
    }
    auto split = arg.find('=');
    auto name = arg.substr(0, split);
    auto value = [&]() -> string_view {
      if (split == arg.npos && ++i == args.size())
        throw std::invalid_argument("缺少参数 " + string(name));
      const string_view val = split == arg.npos ? string_view(args[i]) : arg.substr(split + 1);
      if (val.empty() && name != "--input") throw std::invalid_argument("缺少参数 " + string(name));
      return val;
    };
    if (arg == "--json")
      o.as_json = true;
    else if (name == "--profile") {
      o.profile = parse_profile(value());
      if (!o.profile) throw std::invalid_argument("--profile 取 basic 或 advanced");
    } else if (name == "--parser") {
      o.engine = value();
      o.explicit_parser = true;
    } else if (name == "--lang")
      o.lang = value();
    else if (cmd == "explain" && name == "--at") {
      const auto pos = value();
      const auto colon = pos.find(':');
      if (colon == pos.npos) throw std::invalid_argument("--at 的格式是 行:列，均从 1 开始");
      o.at = {number<std::uint32_t>(pos.substr(0, colon)),
              number<std::uint32_t>(pos.substr(colon + 1))};
      if (!o.at->first || !o.at->second) throw std::invalid_argument("行和列从 1 开始");
    } else if (cmd == "explain" && name == "--input")
      o.input = value();
    else if (cmd == "quiz" && name == "--seed")
      o.quiz.seed = number<std::uint64_t>(value());
    else if (cmd == "quiz" && name == "--count")
      o.quiz.count = number<std::size_t>(value());
    else if (cmd == "quiz" && (name == "--kinds" || name == "--topic"))
      o.quiz.kinds = topics(value());
    else if (cmd == "quiz" && arg == "--answers")
      o.keys = true;
    else if (cmd == "quiz" && name == "--grade")
      o.grade = value();
    else if (cmd == "check" && name == "--what")
      o.method = value();
    else if (cmd == "check" && name == "--answer")
      o.answer = value();
    else if (cmd == "check" && name == "--base")
      o.check.base = number<std::uint32_t>(value());
    else if (cmd == "check" && arg == "--bottom-up")
      o.check.bottom_up = true;
    else
      throw std::invalid_argument("未知选项 " + string(arg));
  }
  if (o.file.empty()) throw std::invalid_argument("请给出源码文件或诊断编号，用 pl0 help 查看用法");
  if (o.keys && !o.grade.empty()) throw std::invalid_argument("--answers 和 --grade 请选一个");
  if (o.check.bottom_up && o.method != "backpatch")
    throw std::invalid_argument("--bottom-up 用于 --what=backpatch");
  return o;
}

string read_answer(const string& path) {
  if (path == "-") return {std::istreambuf_iterator<char>(std::cin), {}};
  std::ifstream file(input_path(path), std::ios::binary);
  if (!file) throw std::runtime_error("打不开答案文件 " + path);
  return {std::istreambuf_iterator<char>(file), {}};
}

int explain_code(const Options& o) {
  const auto code = number<DiagCode>(string_view(o.file).substr(1));
  const auto entry = explain::explain_code(code);
  if (!entry) throw std::invalid_argument("未登记的诊断编号 " + o.file);
  if (!o.as_json) {
    std::cout << explain::explain_code_text(code);
    return 0;
  }
  std::cout << "{\"version\":1,\"profile\":\"" << profile_name(o.profile.value_or(Profile::Basic))
            << "\",\"diagnostic\":{\"code\":" << code;
  auto field = [](string_view key, string_view val) {
    std::cout << ",\"" << key << "\":";
    json::write_string(std::cout, val);
  };
  constexpr std::array levels{"note", "warning", "error", "fatal"};
  field("severity", levels.at(static_cast<size_t>(entry->severity)));
  field("rule", entry->rule);
  field("title", entry->title);
  field("example", entry->example);
  field("hint", entry->hint);
  std::cout << "}}\n";
  return 0;
}

int explain_at(const Options& o, pipeline::CompileResult& result, bool is_cminus = false) {
  const auto [line, col] = *o.at;
  std::vector<explain::DownstreamRecord> records;
  backend::Program program;
  auto& registry = result.registry;
  if (result.executable && result.module) {
    program = backend::compile_module(*result.module, {result.sources}, false, nullptr, &registry);
    for (size_t pc = 0; pc < program.code.size(); ++pc) {
      const auto& ins = program.code[pc];
      if (!ins.prov) continue;
      const auto& source = registry.at(ins.prov);
      records.push_back(
          {Stage::PCode, ins.prov, "PC=" + std::to_string(pc) + " " + pl0::to_string(ins),
           source.parents.front(),
           source.range ? std::optional{source.range->begin.line} : std::nullopt, true});
    }
  }
  auto report = is_cminus ? pipeline::explain_cminus_at(result, line, col, records)
                          : pipeline::ExplainIndex(result, records).explain_at(line, col);
  bool ok = result.executable;
  if (ok && o.input) {
    // 先定位与本次查询相关的指令。长循环只保留前 2048 条匹配记录，VM 仍继续运行。
    std::set<ProvId> selected;
    for (const auto& entry : report.downstream)
      if (entry.stage == Stage::PCode && entry.from_registry) selected.insert(entry.index);
    constexpr int limit = 2048;
    int matches = 0;
    string integers = *o.input;
    std::replace(integers.begin(), integers.end(), ',', ' ');
    std::istringstream input(integers);
    backend::VM vm(program, input);
    try {
      while (!vm.halted()) {
        const int pc = vm.p, base = vm.b;
        const auto& ins = program.code.at(static_cast<size_t>(pc));
        int address;
        vm.step(&address);
        if (!selected.contains(ins.prov) || ++matches > limit) continue;
        const auto range = registry.at(ins.prov).range;
        const auto parent = registry.at(ins.prov).parents.front();
        auto id = registry.add(Stage::Run, range, std::span(&ins.prov, 1));
        auto text = "step=" + std::to_string(vm.steps) + " PC=" + std::to_string(pc) + " " +
                    pl0::to_string(ins) + " B=" + std::to_string(base);
        if (address >= 0) text += " addr=" + std::to_string(address);
        report.downstream.push_back({Stage::Run, id, std::move(text), parent,
                                     range ? std::optional{range->begin.line} : std::nullopt,
                                     true});
      }
    } catch (const std::runtime_error& e) {
      report.notes.push_back(e.what());
      ok = false;
    }
    if (matches > limit)
      report.notes.push_back("本次查询匹配 " + std::to_string(matches) + " 步，显示前 " +
                             std::to_string(limit) + " 步。");
  }
  if (o.as_json)
    std::cout << explain::explain_json(report, result.profile) << '\n';
  else
    std::cout << explain::explain_text(report);
  return ok ? 0 : 1;
}

int course(string_view cmd, const Options& o) {
  if (cmd == "explain" && !o.at) {
    if (o.file.size() < 2 || o.file[0] != 'E' || o.input)
      throw std::invalid_argument("源码讲解需要 --at 行:列，查询错误码可用 pl0 explain E2003");
    return explain_code(o);
  }
  const auto lang = detect_lang(o.file, o.lang);
  if (lang == SourceLang::CMinus) {
    if (cmd == "quiz" || cmd == "check") {
      std::cerr << "C− 暂不支持出题与手算核对。\n";
      return 2;
    }
    if (o.profile == Profile::Advanced) {
      std::cerr << "C− 暂不支持 --profile=advanced 档位。\n";
      return 2;
    }
    if (o.explicit_parser && o.engine != kDefaultParser) {
      std::cerr << "C− 仅支持内置递归下降前端，不支持 --parser=" << o.engine << "。\n";
      return 2;
    }
    std::ifstream in(input_path(o.file), std::ios::binary);
    if (!in) throw std::runtime_error("打不开源文件 " + o.file);
    auto result = compile_cminus_input(in, {.profile = Profile::Basic});
    report_diags(result.diags, o.as_json);
    return explain_at(o, result, /*is_cminus=*/true);
  }
  if (cmd == "check" && o.answer.empty()) throw std::invalid_argument("核对手算需要 --answer 文件");
  const auto profile = o.profile.value_or(cmd == "explain" || o.check.bottom_up ? Profile::Advanced
                                                                                : Profile::Basic);
  if (cmd == "explain" && profile != Profile::Advanced)
    throw std::invalid_argument("按位置讲解需要 advanced 档位");
  std::ifstream in(input_path(o.file), std::ios::binary);
  if (!in) throw std::runtime_error("打不开源文件 " + o.file);
  auto result = compile_input(in, o.engine, profile, profile == Profile::Advanced);
  report_diags(result.diags, o.as_json);
  if (cmd == "explain") return explain_at(o, result);
  if (cmd == "check") {
    if (!result.executable) return 1;
    const auto report = quiz::handcheck(o.method, read_answer(o.answer), result, o.check);
    if (o.as_json)
      std::cout << quiz::handcheck_json(report) << '\n';
    else
      std::cout << quiz::handcheck_text(report);
    return report.passed ? 0 : 1;
  }
  const auto questions = quiz::generate_quiz(result, o.quiz);
  if (o.grade.empty()) {
    if (o.as_json)
      std::cout << quiz::quiz_json(questions, o.keys) << '\n';
    else
      std::cout << quiz::quiz_text(questions, o.keys);
    return result.executable ? 0 : 1;
  }
  const auto answers = read_quiz_answers(read_answer(o.grade));
  for (const auto& [id, value] : answers) {
    if (std::ranges::find(questions.questions, id, &quiz::Question::id) ==
        questions.questions.end())
      throw std::invalid_argument("题号与本次试题不符 " + id);
  }
  const auto grades = quiz::grade(questions, answers);
  if (o.as_json)
    std::cout << quiz::grade_json(grades, profile) << '\n';
  else
    for (const auto& item : grades)
      std::cout << item.question << (item.correct ? " 正确  " : " 错误  ") << item.explanation
                << '\n';
  return result.executable && std::ranges::all_of(grades, &quiz::Verdict::correct) ? 0 : 1;
}
}  // namespace
}  // namespace pl0::driver

int run_course_command(std::string_view cmd, const std::vector<std::string>& args) {
  try {
    return pl0::driver::course(cmd, pl0::driver::parse_options(cmd, args));
  } catch (const std::exception& error) {
    if (std::ranges::find(args, "--json") != args.end()) {
      std::cerr << "{\"error\":";
      pl0::explain::json_text::write_string(std::cerr, error.what());
      std::cerr << "}\n";
    } else {
      std::cerr << "PL/0: " << error.what() << '\n';
    }
    return 1;
  }
}
