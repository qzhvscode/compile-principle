#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>

#include "../../src/pipeline/explain.hpp"
#include "../../src/quiz/quiz.hpp"
#include "../../src/quiz/random.hpp"
#include "check.hpp"

namespace p5_test {
pl0::pipeline::CompileResult compile_events(std::string_view source, std::string_view events,
                                            pl0::Profile profile);
pl0::pipeline::CompileResult compile_fixture(std::string_view name, pl0::Profile profile);
std::string read_fixture(std::string_view name, std::string_view file);
}

namespace {
using namespace pl0;
using namespace pl0::quiz;
using K = QuestionKind;
using Strings = std::vector<std::string>;

std::vector<std::size_t> nums(std::string_view value) {
  static const std::regex digits(R"(\d+)");
  const std::string text(value);
  std::vector<std::size_t> result;
  for (auto it = std::sregex_iterator(text.begin(), text.end(), digits);
       it != std::sregex_iterator{}; ++it) {
    result.push_back(static_cast<std::size_t>(std::stoull(it->str())));
  }
  return result;
}

const Function& function(const Module& module, std::size_t proc) {
  const auto it = std::ranges::find(module.functions, proc, &Function::proc);
  if (it == module.functions.end()) throw std::logic_error("找不到对应过程");
  return *it;
}

std::string label(const Symbol& proc, std::uint32_t index) {
  return proc.name + "（" + std::to_string(proc.decl.begin.line) + ":" +
         std::to_string(proc.decl.begin.col) + "） #" + std::to_string(index);
}

std::string selected(const Question& question, const std::string& answer) {
  if (question.choices.empty()) return answer;
  const auto it = std::ranges::find(question.choices, answer, &Choice::id);
  if (it == question.choices.end()) throw std::logic_error("标准答案没有对应选项");
  return it->text;
}

std::string arg(const Module& module, ir::FormArg value) {
  switch (value.kind) {
    case ir::FormArg::Kind::None: return "-";
    case ir::FormArg::Kind::Const: return std::to_string(value.value);
    case ir::FormArg::Kind::Sym: return module.symbols.at(static_cast<std::size_t>(value.value)).name;
    case ir::FormArg::Kind::Ref: return "(" + std::to_string(value.value) + ")";
    case ir::FormArg::Kind::Target: return "@" + std::to_string(value.value);
  }
  throw std::logic_error("未知参数");
}

std::string chain(std::span<const std::uint32_t> values) {
  std::string result = "[";
  for (const auto value : values) {
    if (result != "[") result += ',';
    result += std::to_string(value);
  }
  return result + "]";
}

std::string operation(const ir::PatchEntry& entry) {
  if (entry.op == ir::PatchOp::Backpatch) {
    return "backpatch " + chain(entry.sites) + " -> " + std::to_string(entry.target.value());
  }
  if (entry.op == ir::PatchOp::MakeList) return "makelist " + chain(entry.sites);
  return "merge " + chain(entry.inputs.at(0)) + " " + chain(entry.inputs.at(1)) +
         " = " + chain(entry.sites);
}

using Value = std::int64_t;
using Effects = std::vector<std::tuple<std::string, Value, Value>>;
using State = std::map<std::string, Value>;

Value calculate(std::string_view op, Value a, Value b) {
  if (op == "+") return a + b;
  if (op == "-") return a - b;
  if (op == "*") return a * b;
  if (op == "/") {
    if (b == 0) throw std::logic_error("测试初值产生除零");
    return a / b;
  }
  if (op == "neg") return -a;
  if (op == "odd") return a % 2 != 0;
  if (op == "j=") return a == b;
  if (op == "j<>") return a != b;
  if (op == "j<") return a < b;
  if (op == "j<=") return a <= b;
  if (op == "j>") return a > b;
  if (op == "j>=") return a >= b;
  if (op == "jf") return a == 0;
  throw std::logic_error("未知测试运算");
}

Effects evaluate_postfix(std::string_view expression, const State& state) {
  std::istringstream in{std::string(expression)};
  Strings operands;
  Effects effects;
  const auto pop = [&] {
    if (operands.empty()) throw std::logic_error("后缀式求值栈下溢");
    auto value = std::move(operands.back());
    operands.pop_back();
    return value;
  };
  const auto value = [&](const std::string& token) {
    return state.contains(token) ? state.at(token) : std::stoll(token);
  };
  for (std::string token; in >> token;) {
    if (token == "neg" || token == "odd") {
      operands.push_back(std::to_string(calculate(token, value(pop()), 0)));
    } else if (token == "+" || token == "-" || token == "*" || token == "/") {
      const auto right = value(pop());
      operands.push_back(std::to_string(calculate(token, value(pop()), right)));
    } else if (token == ":=" || token == "call") {
      const auto right = value(pop());
      const auto left = value(pop());
      effects.emplace_back(token, left, right);
    } else if (token == "param" || token == "write") {
      effects.emplace_back(token, value(pop()), 0);
    } else if (token.starts_with('j')) {
      const auto right = value(pop());
      const auto decision = token == "jf" ? calculate(token, right, 0)
                                          : calculate(token, value(pop()), right);
      std::string target;
      in >> target;
      effects.emplace_back(token, decision, std::stoll(target.substr(1)));
    } else {
      operands.push_back(token);
    }
  }
  CHECK(operands.empty());
  return effects;
}

Effects evaluate_quads(const Module& module, std::span<const Quad> code, const State& state) {
  using O = Operand::Kind;
  std::map<Value, Value> temps;
  Effects effects;
  const auto value = [&](Operand input) {
    if (input.kind == O::Sym) return state.at(module.symbols.at(static_cast<std::size_t>(input.value)).name);
    if (input.kind == O::Temp) return temps.at(input.value);
    return input.value;
  };
  for (const auto& q : code) {
    constexpr std::array operators{"+", "-", "*", "/", "mod", "neg", "odd"};
    if (q.op <= QOp::Odd) {
      temps.emplace(q.res.value, calculate(operators.at(static_cast<std::size_t>(q.op)),
                                         value(q.a1), value(q.a2)));
    } else if (q.op == QOp::Assign) effects.emplace_back(":=", value(q.res), value(q.a1));
    else if (q.op == QOp::Param) effects.emplace_back("param", value(q.a1), 0);
    else if (q.op == QOp::Call) effects.emplace_back("call", value(q.a1), value(q.a2));
    else if (q.op == QOp::Write) effects.emplace_back("write", value(q.a1), 0);
    else if (q.op >= QOp::JEq && q.op <= QOp::Jz) {
      constexpr std::array jumps{"j=", "j<>", "j<", "j<=", "j>", "j>=", "jf"};
      const auto op = jumps[static_cast<std::size_t>(q.op) - static_cast<std::size_t>(QOp::JEq)];
      effects.emplace_back(op, calculate(op, value(q.a1), value(q.a2)), q.res.value);
    } else throw std::logic_error("后缀式测试语句组有未知效果");
  }
  return effects;
}

void solve(const pipeline::CompileResult& result, const Question& question, const AnswerKey& key,
           const pipeline::ExplainIndex* index = nullptr) {
  const auto& proof = question.evidence.at(0);
  const auto& primary = proof.keys.at(0);
  const auto ids = nums(primary.substr(primary.find(':') + 1));
  const auto& module = *result.module;
  const auto& answer = key.answer;
  switch (question.kind) {
    case K::LevelDiff: {
      const auto& range = proof.ranges.at(0);
      const auto row = std::ranges::find(result.xref, static_cast<SymId>(ids.at(0)), &XrefEntry::symbol);
      CHECK(row != result.xref.end());
      if (row == result.xref.end()) return;
      const auto ref = std::ranges::find_if(row->references, [&](const auto& item) {
        return item.range.begin.offset == range.begin.offset && item.range.file == range.file;
      });
      CHECK(ref != row->references.end());
      if (ref != row->references.end()) CHECK_EQ(answer.at(0), std::to_string(ref->level_diff));
      break;
    }
    case K::FrameLayout: {
      const auto& symbol = result.symbols.at(ids.at(0));
      CHECK_EQ(answer.at(0), std::to_string(primary.ends_with("offset") ? symbol.offset : symbol.frame_size));
      break;
    }
    case K::BackpatchTarget: {
      const auto& q = function(module, ids.at(0)).code.at(ids.at(1));
      CHECK(q.res.kind == Operand::Kind::QuadIndex);
      CHECK_EQ(answer.at(0), std::to_string(q.res.value));
      break;
    }
    case K::BackpatchOrder:
      for (std::size_t i = 0; i < answer.size(); ++i) {
        const auto seq = nums(proof.keys.at(i + 1)).at(0);
        CHECK_EQ(selected(question, answer[i]), operation(result.ledger.at(seq)));
      }
      break;
    case K::Postfix: {
      const auto& fn = function(module, ids.at(0));
      const auto begin = ids.at(1);
      auto end = begin;
      while (fn.code.at(end).op <= QOp::Odd || fn.code.at(end).op == QOp::Param) ++end;
      for (const Value seed : {-2, 0, 3, 7}) {
        State values;
        for (const auto& symbol : module.symbols) {
          values[symbol.name] = seed + 31 * static_cast<Value>(symbol.id) + 17;
        }
        const auto part = std::span(fn.code).subspan(begin, end + 1 - begin);
        CHECK(evaluate_postfix(answer.at(0), values) == evaluate_quads(module, part, values));
      }
      break;
    }
    case K::Triples: {
      const auto tables = ir::to_triples(module);
      const auto fn = std::ranges::find(tables, static_cast<SymId>(ids.at(0)), &ir::Triples::value_type::proc);
      CHECK(fn != tables.end());
      if (fn == tables.end()) return;
      const auto& value = fn->code.at(ids.at(1));
      CHECK_EQ(selected(question, answer.at(0)),
               "(" + std::string(value.op) + ", " + arg(module, value.args[0]) + ", " +
               arg(module, value.args[1]) + ")");
      break;
    }
    case K::IndirectOrder: {
      const auto tables = ir::to_indirect(module);
      const auto fn = std::ranges::find(tables, static_cast<SymId>(ids.at(0)), &ir::IndirectTriples::value_type::proc);
      CHECK(fn != tables.end());
      if (fn == tables.end()) return;
      Strings wanted;
      for (const auto value : fn->code.order) wanted.push_back(std::to_string(value));
      CHECK(answer == wanted);
      break;
    }
    case K::SemanticRule: {
      const auto entry = explain::explain_code(static_cast<DiagCode>(ids.at(0)));
      CHECK(entry.has_value());
      if (entry) CHECK_EQ(selected(question, answer.at(0)), entry->rule);
      break;
    }
    case K::AttributeValue: {
      const auto& attribute = result.attribute_graph->attributes()[ids.at(0)];
      auto expected = attribute.value;
      if (expected.starts_with('s')) expected = module.symbols.at(nums(expected).at(0)).name;
      CHECK_EQ(answer.at(0), expected);
      break;
    }
    case K::AttributeDependency: {
      std::set<std::size_t> expected, actual;
      for (const auto& edge : result.attribute_graph->edges()) {
        if (edge.to == ids.at(0)) expected.insert(edge.from);
      }
      for (const auto& id : answer) actual.insert(nums(selected(question, id)).at(0));
      CHECK(actual == expected);
      break;
    }
    case K::ExplainChain: {
      if (!index) throw std::logic_error("讲解题缺少索引");
      const auto& range = proof.ranges.at(0);
      const auto report = index->explain_at(range.begin.line, range.begin.col);
      std::set<std::string> expected, actual;
      for (const auto& q : report.quads) {
        if (q.relation == "direct") expected.insert(label(module.symbols.at(q.proc), q.index));
      }
      for (const auto& id : answer) actual.insert(selected(question, id));
      CHECK(actual == expected);
      break;
    }
  }
}

TEST_CASE("答辩自测：七个用例的基础题与高级题逐项独立求解") {
  std::set<K> basic_kinds, advanced_kinds;
  const std::regex hidden_id(R"((^|[^A-Za-z0-9_])(s[0-9]+)([^A-Za-z0-9_]|$))");
  const auto has_internal_sym = [&](const std::string& text,
                                    const std::set<std::string>& source_names) {
    for (auto it = std::sregex_iterator(text.begin(), text.end(), hidden_id);
         it != std::sregex_iterator{}; ++it) {
      if (!source_names.contains((*it)[2].str())) return true;
    }
    return false;
  };
  QuizOptions options;
  options.count = 10000;
  for (const std::string_view fixture : {"arithmetic", "branch_loop", "nested_call",
                                         "fact_recursive", "m3/textbook_s23", "m3/nested_control",
                                         "m6/textbook_attr"}) {
    const auto result = fixture == "m6/textbook_attr"
                            ? p5_test::compile_events(p5_test::read_fixture(fixture, "prog.pl0"),
                                                      p5_test::read_fixture(fixture, "expected-events.txt"),
                                                      Profile::Advanced)
                            : p5_test::compile_fixture(fixture, Profile::Advanced);
    CHECK(result.module.has_value() && result.violations.empty());
    std::set<std::string> source_names;
    for (const auto& symbol : result.symbols) source_names.insert(symbol.name);
    const pipeline::ExplainIndex index(result);
    const auto quiz = generate_quiz(result, options);
    for (std::size_t i = 0; i < quiz.questions.size(); ++i) {
      const auto& question = quiz.questions[i];
      CHECK(!has_internal_sym(question.prompt, source_names));
      CHECK(!has_internal_sym(question.excerpt, source_names));
      std::set<std::string> choices;
      for (const auto& option : question.choices) {
        CHECK(!has_internal_sym(option.text, source_names));
        CHECK(choices.insert(option.text).second);
      }
      CHECK(!question.evidence.empty());
      solve(result, question, quiz.keys.at(i), &index);
      (question.kind < K::AttributeValue ? basic_kinds : advanced_kinds).insert(question.kind);
    }
  }
  CHECK_EQ(basic_kinds.size(), std::size_t{8});
  CHECK_EQ(advanced_kinds.size(), std::size_t{3});
}

TEST_CASE("答辩自测：固定随机序列、两百种子选项分布与真实诊断优先") {
  CHECK_EQ(fnv1a_64("hello"), "a430d84680aabd0b");
  SplitMix64 random(1);
  CHECK_EQ(random.next(), 0x910a2dec89025cc1ULL);
  const auto result = p5_test::compile_fixture("fact_recursive", Profile::Basic);
  QuizOptions options;
  options.count = 2;
  options.kinds = {K::Triples, K::SemanticRule};
  std::map<std::string, std::string> seen;
  std::array<int, 4> distribution{};
  for (std::uint64_t seed = 1; seed <= 200; ++seed) {
    options.seed = seed;
    const auto quiz = generate_quiz(result, options);
    CHECK_EQ(quiz.questions.size(), std::size_t{2});
    for (std::size_t i = 0; i < quiz.questions.size(); ++i) {
      const auto& question = quiz.questions[i];
      const auto& correct = quiz.keys.at(i).answer.at(0);
      CHECK_EQ(question.choices.size(), distribution.size());
      ++distribution.at(static_cast<std::size_t>(correct.at(0) - 'A'));
      const auto& evidence = question.evidence.at(0).keys.at(0);
      CHECK_EQ(seen.try_emplace(evidence, question.id).first->second, question.id);
      if (seed == 1) {
        for (const auto& wrong : question.choices) {
          if (wrong.id == correct) continue;
          const auto verdict = grade(quiz, {{question.id, {wrong.id}}});
          CHECK(!verdict.at(i).correct);
        }
      }
    }
  }
  for (const auto count : distribution) CHECK(count >= 65 && count <= 135);
  CHECK(seen.size() > 5);

  options.count = 100;
  options.kinds = {K::SemanticRule};
  const auto bank = generate_quiz(result, options);
  std::set<std::string> codes;
  for (std::size_t i = 0; i < bank.questions.size(); ++i) {
    codes.insert(selected(bank.questions[i], bank.keys[i].answer.front()));
  }
  CHECK(codes == std::set<std::string>({"S01","S02","S03","S04","S05","S06","S07","S08"}));
  pipeline::CompileResult error;
  Diag diagnostic;
  diagnostic.code = diag_code::kNotWritable;
  error.diags.push_back(diagnostic);
  const auto targeted = generate_quiz(error, options);
  CHECK_EQ(targeted.questions.size(), std::size_t{1});
  CHECK_EQ(selected(targeted.questions.at(0), targeted.keys.at(0).answer.at(0)), "S03");
}

TEST_CASE("答辩自测：手写阶乘题、字节快照、档位与答案保密") {
  const auto result = p5_test::compile_fixture("fact_recursive", Profile::Basic);
  const auto seed1 = generate_quiz(result);
  const auto rendered = quiz_json(seed1);
  CHECK_EQ(rendered, p5_test::read_fixture("m4/quiz_fact", "expected-quiz-seed1.json"));
  CHECK(rendered.find("\"keys\":[{\"question\"") == std::string::npos);
  CHECK(rendered.find("],\"keys\":") == std::string::npos);
  CHECK(rendered.find("\"answer\":") == std::string::npos);
  CHECK(rendered.find("\"explanation\":") == std::string::npos);
  CHECK(quiz_json(seed1, true).find("\"keys\":[{\"question\"") != std::string::npos);
  QuizOptions other;
  other.seed = 2;
  const auto different = generate_quiz(result, other);
  Strings first, second;
  for (const auto& q : seed1.questions) first.push_back(q.id);
  for (const auto& q : different.questions) second.push_back(q.id);
  CHECK(first != second);

  QuizOptions all;
  all.count = 10000;
  const auto quiz = generate_quiz(result, all);
  const auto manual = p5_test::read_fixture("m4/quiz_fact", "expected-quiz.md");
  const std::regex row(R"(^\| ([a-z_]+) \| ([^|]+) \| [^|]+ \| (.+) \|$)");
  std::istringstream lines(manual);
  std::size_t checked = 0;
  for (std::string line; std::getline(lines, line);) {
    std::smatch match;
    if (!std::regex_match(line, match, row)) continue;
    const auto kind = match[1].str();
    if (kind == "题型") continue;
    const auto primary = match[2].str();
    const auto it = std::ranges::find_if(quiz.questions, [&](const Question& question) {
      if (kind_name(question.kind) != kind) return false;
      const auto& proof = question.evidence.front();
      if (primary.starts_with("fact@")) {
        return proof.keys.front().starts_with("xref:4@") && proof.ranges[0].begin.line == 7 &&
               proof.ranges[0].begin.col == 21;
      }
      return proof.keys.front() == primary;
    });
    CHECK(it != quiz.questions.end());
    if (it == quiz.questions.end()) continue;
    const auto index = static_cast<std::size_t>(it - quiz.questions.begin());
    std::string text;
    for (const auto& part : quiz.keys.at(index).answer) {
      if (!text.empty()) text += it->kind == K::BackpatchOrder ? " / " : " ";
      text += selected(*it, part);
    }
    CHECK_EQ(text, match[3].str());
    ++checked;
  }
  CHECK_EQ(checked, std::size_t{8});
  std::map<std::string, Strings> answers;
  for (const auto& key : seed1.keys) answers[key.question] = key.answer;
  CHECK(std::ranges::all_of(grade(seed1, answers), &Verdict::correct));
  const auto missing = grade(seed1, {});
  CHECK(std::ranges::none_of(missing, &Verdict::correct));
  CHECK(quiz_text(seed1, false).find("答案与解析") == std::string::npos);
  CHECK(grade_json(missing).find("\"correct\":false") != std::string::npos);

  pipeline::CompileResult unrecorded;
  unrecorded.profile = Profile::Advanced;
  for (const auto kind : {K::AttributeValue, K::AttributeDependency, K::ExplainChain}) {
    all.kinds = {kind};
    for (const auto* target : {&result, static_cast<const pipeline::CompileResult*>(&unrecorded)}) {
      try {
        generate_quiz(*target, all);
        CHECK(false);
      } catch (const std::invalid_argument& error) {
        const auto hint = target->profile == Profile::Basic ? "advanced" : "record_events";
        CHECK(std::string_view(error.what()).find(hint) != std::string_view::npos);
      }
    }
  }
}

TEST_CASE("答辩自测：文本别名与五种判题形式的边界") {
  Quiz quiz;
  const auto add = [&](AnswerForm form, std::string id, Strings answer) {
    quiz.questions.push_back({id, K::Postfix, {}, 1, {}, {}, form, {}, {}});
    quiz.keys.push_back({id, std::move(answer), {}, {{"s5","k"}}});
  };
  add(AnswerForm::Integer, "i", {"-3"});
  add(AnswerForm::Single, "s", {"B"});
  add(AnswerForm::Multiple, "m", {"A","C"});
  add(AnswerForm::Sequence, "q", {"B","A","C"});
  add(AnswerForm::Text, "t", {"k 1 -"});
  const auto valid = grade(quiz, {{"i", {" -003 "}}, {"s", {" b "}}, {"m", {" c", "A ", "C"}},
                                  {"q", {"b"," a ","c"}}, {"t", {" S5   1\t- "}}});
  CHECK(std::ranges::all_of(valid, &Verdict::correct));
  auto bad = grade(quiz, {{"i", {"-3a"}}, {"s", {"b","b"}}, {"m", {"a","b","c"}},
                          {"q", {"b","a"}}, {"t", {"s6 1 -"}}});
  CHECK(std::ranges::none_of(bad, &Verdict::correct));
  CHECK(bad.at(3).first_mismatch == std::size_t{2});
  bad = grade(quiz, {{"q", {"b","c","a"}}});
  CHECK(bad.at(3).first_mismatch == std::size_t{1});
}
}  // namespace
