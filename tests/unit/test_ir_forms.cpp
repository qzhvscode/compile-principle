#include <algorithm>
#include <array>
#include <map>
#include <random>
#include <sstream>
#include <tuple>

#include "../../src/backend/module.hpp"
#include "../../src/ir/forms.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"

namespace p5_test {
pl0::pipeline::CompileResult compile_fixture(std::string_view name, pl0::Profile profile);
std::string read_fixture(std::string_view name, std::string_view file);
}

namespace {

using namespace pl0;
using namespace pl0::ir;
using Q = QOp;
using O = Operand;
using F = FormArg::Kind;
using namespace std::string_view_literals;

const std::map<std::string_view, Q> kArithmetic{
    {"+", Q::Add}, {"-", Q::Sub}, {"*", Q::Mul}, {"/", Q::Div},
    {"mod", Q::Mod}, {"neg", Q::Neg}, {"odd", Q::Odd}};
const std::map<std::string_view, Q> kRelations{
    {"=", Q::JEq}, {"<>", Q::JNe}, {"<", Q::JLt}, {"<=", Q::JLe}, {">", Q::JGt}, {">=", Q::JGe}};

std::vector<Triple> expand(const IndirectCode& code) {
  std::vector<Triple> direct;
  for (std::size_t i = 0; i < code.order.size(); ++i) {
    auto row = code.table.at(code.order[i]);
    const auto& origin = code.origins.at(i);
    row.quad = origin.quad;
    row.temp = origin.temp;
    for (std::size_t j = 0; j < row.args.size(); ++j) {
      if (row.args[j].kind != F::Ref) {
        CHECK(!origin.refs[j]);
        continue;
      }
      const auto ref = static_cast<std::size_t>(origin.refs[j].value());
      CHECK_EQ(code.order.at(ref), static_cast<std::size_t>(row.args[j].value));
      CHECK(ref < i);
      row.args[j].value = static_cast<std::int64_t>(ref);
    }
    direct.push_back(row);
  }
  return direct;
}

std::vector<Quad> roundtrip(const std::vector<Triple>& rows) {
  const auto operand = [&](FormArg arg) {
    const auto index = static_cast<std::size_t>(arg.value);
    switch (arg.kind) {
      case F::None: return O{};
      case F::Const: return O::constant(arg.value);
      case F::Sym: return O::sym(static_cast<SymId>(arg.value));
      case F::Ref: return O::temp(rows.at(index).temp.value());
      case F::Target: return O::quad_index(static_cast<std::uint32_t>(rows.at(index).quad));
    }
    throw std::logic_error("未知三元式参数");
  };

  const std::map<std::string_view, Q> simple{
      {"enter", Q::Enter}, {"ret", Q::Ret}, {"param", Q::Param},
      {"call", Q::Call}, {"write", Q::Write}, {"nop", Q::Nop}};
  std::vector<Quad> code;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto& row = rows[i];
    const auto [left, right] = row.args;
    CHECK_EQ(row.quad, code.size());
    if (kArithmetic.contains(row.op)) {
      code.push_back({kArithmetic.at(row.op), operand(left), operand(right), O::temp(row.temp.value())});
    } else if (kRelations.contains(row.op)) {
      const auto compare = i;
      const auto& jt = rows.at(++i);
      CHECK_EQ(jt.op, "jt");
      CHECK(jt.args[0].kind == F::Ref && static_cast<std::size_t>(jt.args[0].value) == compare);
      CHECK_EQ(jt.quad, row.quad);
      code.push_back({kRelations.at(row.op), operand(left), operand(right), operand(jt.args[1])});
    } else if (row.op == ":=") {
      code.push_back({Q::Assign, operand(right), {}, operand(left)});
    } else if (row.op == "read") {
      code.push_back({Q::Read, {}, {}, operand(left)});
    } else if (row.op == "label") {
      code.push_back({Q::Label, {}, {}, O::label(left.value)});
    } else if (row.op == "j") {
      code.push_back({Q::Jmp, {}, {}, operand(left)});
    } else if (row.op == "jf") {
      code.push_back({Q::Jz, operand(left), {}, operand(right)});
    } else {
      code.push_back({simple.at(row.op), operand(left), operand(right), {}});
    }
  }
  return code;
}

void same_quad(const Quad& actual, const Quad& expected) {
  CHECK(actual.op == expected.op);
  CHECK(actual.a1.kind == expected.a1.kind && actual.a1.value == expected.a1.value);
  CHECK(actual.a2.kind == expected.a2.kind && actual.a2.value == expected.a2.value);
  CHECK(actual.res.kind == expected.res.kind && actual.res.value == expected.res.value);
}

std::vector<int> run(const Module& module, std::string_view input) {
  const auto program = backend::compile_module(module);
  std::istringstream data{std::string(input)};
  backend::VM vm(program, data);
  for (int step = 0; !vm.halted() && step < 10000; ++step) vm.step();
  CHECK(vm.halted());
  return vm.output;
}

std::string_view text_block(std::string_view markdown, std::size_t index) {
  constexpr auto opener = "\x60\x60\x60text\n"sv;
  auto start = markdown.find(opener);
  while (index-- > 0 && start != std::string_view::npos) {
    start = markdown.find(opener, start + opener.size());
  }
  if (start == std::string_view::npos) throw std::logic_error("缺少手算形式");
  markdown.remove_prefix(start + opener.size());
  return markdown.substr(0, markdown.find("\x60\x60\x60"));
}

using Number = std::int64_t;
using Effect = std::tuple<Q, Number, Number>;
using Effects = std::vector<Effect>;

Number arithmetic(Q op, Number a, Number b) {
  switch (op) {
    case Q::Add: return a + b;
    case Q::Sub: return a - b;
    case Q::Mul: return a * b;
    case Q::Div: return a / b;
    case Q::Mod: return a % b;
    case Q::Neg: return -a;
    case Q::Odd: return a % 2 != 0;
    default: throw std::logic_error("未知算术操作");
  }
}

bool condition(Q op, Number a, Number b) {
  switch (op) {
    case Q::JEq: return a == b;
    case Q::JNe: return a != b;
    case Q::JLt: return a < b;
    case Q::JLe: return a <= b;
    case Q::JGt: return a > b;
    case Q::JGe: return a >= b;
    case Q::Jz: return a == 0;
    default: throw std::logic_error("未知条件跳转");
  }
}

Effects eval_quads(std::span<const Quad> code, const std::vector<Number>& vars) {
  std::map<Number, Number> temps;
  const auto value = [&](Operand op) {
    if (op.kind == O::Kind::Temp) return temps.at(op.value);
    if (op.kind == O::Kind::Sym) return vars.at(static_cast<std::size_t>(op.value));
    return op.value;
  };
  Effects effects;
  for (const auto& q : code) {
    if (q.op >= Q::Add && q.op <= Q::Odd) {
      temps.emplace(q.res.value, arithmetic(q.op, value(q.a1), value(q.a2)));
    } else if (q.op >= Q::JEq && q.op <= Q::Jz) {
      effects.emplace_back(q.op, condition(q.op, value(q.a1), value(q.a2)), q.res.value);
    } else if (q.op == Q::Jmp) {
      effects.emplace_back(q.op, 1, q.res.value);
    } else if (q.op == Q::Assign) {
      effects.emplace_back(q.op, q.res.value, value(q.a1));
    } else if (q.op == Q::Read) {
      effects.emplace_back(q.op, q.res.value, 0);
    } else if (q.op == Q::Write || q.op == Q::Param) {
      effects.emplace_back(q.op, value(q.a1), 0);
    } else {
      effects.emplace_back(q.op, q.a1.value, q.a2.value);
    }
  }
  return effects;
}

Effects eval_postfix(const PostfixGroup& group, const std::vector<Number>& vars) {
  std::vector<FormArg> stack;
  const auto pop = [&] {
    if (stack.empty()) throw std::logic_error("逆波兰式求值栈下溢");
    const auto item = stack.back();
    stack.pop_back();
    return item;
  };
  const auto value = [&](FormArg arg) {
    return arg.kind == F::Sym ? vars.at(static_cast<std::size_t>(arg.value)) : arg.value;
  };
  Effects effects;
  for (std::size_t i = 0; i < group.words.size(); ++i) {
    const auto& word = group.words[i];
    const auto op = word.op;
    if (op.empty()) {
      stack.push_back(word.arg);
    } else if (kArithmetic.contains(op)) {
      const auto rhs = value(pop());
      const bool unary = op == "neg" || op == "odd";
      const auto lhs = unary ? rhs : value(pop());
      stack.push_back({F::Const, arithmetic(kArithmetic.at(op), lhs, unary ? 0 : rhs)});
    } else if (op == "j") {
      effects.emplace_back(Q::Jmp, 1, pop().value);
    } else if (op.starts_with('j')) {
      const auto rhs = value(pop());
      const auto cmp = op == "jf" ? Q::Jz : kRelations.at(op.substr(1));
      const auto decision = cmp == Q::Jz ? condition(cmp, rhs, 0) : condition(cmp, value(pop()), rhs);
      const auto target = group.words.at(++i).arg;
      CHECK(target.kind == F::Target);
      effects.emplace_back(cmp, decision, target.value);
    } else if (op == ":=") {
      const auto rhs = value(pop());
      effects.emplace_back(Q::Assign, pop().value, rhs);
    } else if (op == "read" || op == "enter") {
      effects.emplace_back(op == "read" ? Q::Read : Q::Enter, pop().value, 0);
    } else if (op == "write" || op == "param") {
      effects.emplace_back(op == "write" ? Q::Write : Q::Param, value(pop()), 0);
    } else if (op == "call") {
      const auto argc = pop().value;
      effects.emplace_back(Q::Call, pop().value, argc);
    } else if (op == "ret") {
      effects.emplace_back(Q::Ret, 0, 0);
    } else {
      throw std::logic_error("未知逆波兰式操作");
    }
  }
  CHECK(stack.empty());
  return effects;
}

void check_postfix(const Module& module, const Postfix& postfix) {
  std::mt19937 engine(23);
  for (int sample = 0; sample < 32; ++sample) {
    std::vector<Number> vars(module.symbols.size());
    for (std::size_t i = 0; i < vars.size(); ++i) {
      // 课件例中的 c 和 d 值域分离，同时覆盖关系分支两侧。
      vars[i] = sample == 0 ? static_cast<Number>(i)
                            : static_cast<Number>(i * 32 + engine() % 29) - 128;
    }
    if (sample > 0 && vars.size() > 1) vars[1] = sample % 11;
    if (sample > 0 && vars.size() > 2) vars[2] = sample % 14;
    for (std::size_t i = 0; i < postfix.size(); ++i) {
      const auto& groups = postfix[i].code;
      const auto& code = module.functions.at(i).code;
      for (std::size_t j = 0; j < groups.size(); ++j) {
        const auto end = j + 1 < groups.size() ? groups[j + 1].quad : code.size();
        const auto part = std::span<const Quad>(code).subspan(groups[j].quad, end - groups[j].quad);
        CHECK(eval_quads(part, vars) == eval_postfix(groups[j], vars));
      }
    }
  }
}

TEST_CASE("IR 三种形式：五份手算、回转 VM 与后缀式组求值") {
  for (const auto fixture : {"arithmetic"sv, "branch_loop"sv, "nested_call"sv,
                             "fact_recursive"sv, "../m3/textbook_s23"sv}) {
    const auto result = p5_test::compile_fixture(fixture, Profile::Basic);
    if (!result.module) continue;
    const auto& original = *result.module;
    const auto expected = p5_test::read_fixture(fixture, "expected-forms.md");
    const auto triples = to_triples(original);
    const auto indirect = to_indirect(original);
    const auto postfix = to_postfix(original);
    CHECK_EQ(postfix_text(postfix), text_block(expected, 0));
    CHECK_EQ(triples_text(triples), text_block(expected, 1));
    CHECK_EQ(indirect_triples_text(indirect), text_block(expected, 2));
    check_postfix(original, postfix);

    auto direct_module = original;
    auto indirect_module = original;
    for (std::size_t i = 0; i < original.functions.size(); ++i) {
      auto direct = roundtrip(triples.at(i).code);
      auto expanded = roundtrip(expand(indirect.at(i).code));
      const auto& code = original.functions[i].code;
      CHECK_EQ(direct.size(), code.size());
      CHECK_EQ(expanded.size(), code.size());
      for (std::size_t j = 0; j < code.size(); ++j) {
        same_quad(direct.at(j), code[j]);
        same_quad(expanded.at(j), code[j]);
      }
      direct_module.functions[i].code = std::move(direct);
      indirect_module.functions[i].code = std::move(expanded);
    }
    for (const auto input : fixture == "fact_recursive" ? std::vector{"3", "0", "1", "11"}
                              : fixture == "../m3/textbook_s23" ? std::vector{"2\n3\n8\n4\n12\n"}
                                                               : std::vector{""}) {
      const auto expected_output = run(original, input);
      if (fixture == "../m3/textbook_s23") CHECK(expected_output == std::vector{17});
      CHECK(run(direct_module, input) == expected_output);
      CHECK(run(indirect_module, input) == expected_output);
    }
  }
}

TEST_CASE("间接三元式：变量写入、读入、调用和基本块边界阻止共享") {
  const auto add = [](int temp) { return Quad{Q::Add, O::sym(1), O::constant(2), O::temp(temp)}; };
  const Module module{{},
      {{0, 0, {add(0), add(1), {Q::Assign, O::constant(0), {}, O::sym(2)}, add(2),
               {Q::Assign, O::constant(0), {}, O::sym(1)}, add(3),
               {Q::Read, {}, {}, O::sym(1)}, add(4), {Q::Call, O::sym(0), O::constant(0)},
               add(5), {Q::Jmp, {}, {}, O::quad_index(12)}, add(6), add(7), add(8)}}}};
  const auto indirect = to_indirect(module);
  const auto& order = indirect.at(0).code.order;
  CHECK_EQ(order.at(0), order.at(1));
  CHECK_EQ(order.at(1), order.at(3));
  CHECK(order.at(3) != order.at(5));
  CHECK(order.at(5) != order.at(7));
  CHECK(order.at(7) != order.at(9));
  CHECK(order.at(9) != order.at(11));
  CHECK(order.at(11) != order.at(12));
  CHECK_EQ(order.at(12), order.at(13));
}

}  // namespace
