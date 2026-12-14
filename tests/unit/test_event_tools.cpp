#include <algorithm>
#include <array>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/explain/event_tools.hpp"
#include "../../src/lex/lexer.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::explain;
using E = EventKind;
using A = ActionId;
using N = NontermId;
using K = TokenKind;

constexpr auto kCaseFiles = "cases/m0";

class NoDiagnostics final : public DiagSink {
 public:
  void report(Diag) override {}
};

std::filesystem::path tests_path() {
  return std::filesystem::path(__FILE__).parent_path().parent_path();
}

std::string read(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("找不到测试文件：" + path.string());
  return {std::istreambuf_iterator<char>{file}, {}};
}

std::string normalize(std::string text) {
  std::erase(text, '\r');
  return text;
}

template <class Id>
Id by_name(std::string_view name, std::string_view (*lookup)(Id) noexcept) {
  for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(Id::Count_); ++i) {
    if (lookup(static_cast<Id>(i)) == name) return static_cast<Id>(i);
  }
  throw std::logic_error("测试文件中的未知名称：" + std::string{name});
}

std::string action_marker(std::string_view name) {
  std::string marker = "@";
  for (char ch : name) {
    if (ch >= 'A' && ch <= 'Z') {
      if (marker.size() > 1) marker += '_';
      ch = static_cast<char>(ch - 'A' + 'a');
    }
    marker += ch;
  }
  return marker;
}

SourceRange point(SourcePos p) {
  return {0, p, p};
}

struct Baseline {
  std::string source;
  std::string text;
  std::deque<Token> tokens;
  std::vector<Event> events;

  explicit Baseline(std::string_view name) {
    const auto dir = tests_path() / kCaseFiles / std::string{name};
    source = read(dir / "prog.pl0");
    text = normalize(read(dir / "expected-events.txt"));
    NameTable names;
    NoDiagnostics diagnostics;
    Lexer lexer(source, names, diagnostics);
    do {
      tokens.push_back(lexer.next());
    } while (tokens.back().kind != K::Eof);

    std::istringstream lines(text);
    std::vector<std::pair<std::size_t, SourceRange>> stack;
    std::size_t cursor = 0;
    SourceRange prior{};
    // 文件决定事件种类、编号和顺序。真实词法流提供 Token 与结构锚点，
    // 录制结果的字节比较独立验证文件里记录的词面、属性和位置。
    for (std::string line; std::getline(lines, line);) {
      std::istringstream record(line);
      std::string kind;
      std::string field;
      record >> kind >> field;
      if (kind == "ENTER") {
        const auto id = by_name<N>(field, nonterm_name);
        const auto range = point(tokens.at(cursor).range.begin);
        events.push_back({E::Enter, static_cast<std::uint16_t>(id), nullptr, range});
        stack.emplace_back(cursor, range);
      } else if (kind == "EXIT") {
        const auto id = by_name<N>(field, nonterm_name);
        if (stack.empty()) throw std::logic_error("基准的 Exit 缺少 Enter");
        const auto [before, enter] = stack.back();
        stack.pop_back();
        events.push_back(
            {E::Exit, static_cast<std::uint16_t>(id), nullptr, before == cursor ? enter : prior});
      } else if (kind == "ACTION") {
        const auto id = by_name<A>(action_marker(field), action_name);
        events.push_back({E::Action, static_cast<std::uint16_t>(id), nullptr, prior});
      } else if (kind == "TOKEN") {
        const auto& token = tokens.at(cursor++);
        prior = point(token.range.end);
        events.push_back({E::Token, 0, &token, token.range});
      } else {
        throw std::logic_error("未知基准记录：" + line);
      }
    }
    CHECK_EQ(cursor, tokens.size());
    CHECK(stack.empty());
  }

  Baseline(const Baseline&) = delete;
  Baseline& operator=(const Baseline&) = delete;
};

void replay(std::span<const Event> events, EventSink& sink) {
  for (const auto& event : events) sink.on_event(event);
}

bool has(const EventValidator& validator, std::string_view part) {
  return std::ranges::any_of(validator.violations(), [part](const EventViolation& item) {
    return item.message.find(part) != std::string::npos;
  });
}

Event marker(E kind, N id) {
  return {kind, static_cast<std::uint16_t>(id)};
}
Event action(A id) {
  return {E::Action, static_cast<std::uint16_t>(id)};
}

TEST_CASE("事件工具：四份 M0 磁盘基准与真实词法流逐词一致") {
  for (const auto name : {"arithmetic", "branch_loop", "nested_call", "fact_recursive"}) {
    const Baseline sample(name);
    EventValidator validator(sample.source);
    EventRecorder recorder;
    TeeEventSink both(validator, recorder);
    replay(sample.events, both);
    for (const auto& problem : validator.finish()) {
      check::fail(
          __FILE__, __LINE__,
          std::string{name} + " #" + std::to_string(problem.sequence) + " " + problem.message);
    }
    CHECK_EQ(recorder.text(), sample.text);
  }
}

// 只解读测试用文法表的记号，逐项比对校验器的静态右部与动作宿主。
TEST_CASE("事件工具：静态产生式表与文法全部候选和 26 个动作一致") {
  const auto grammar = read(tests_path().parent_path() / "grammar/pl0.grammar");
  std::istringstream lines(grammar);
  const auto rules = event_productions();
  std::size_t index = 0;
  std::array<unsigned, static_cast<std::size_t>(A::Count_)> actions{};
  N lhs{};
  for (std::string line; std::getline(lines, line);) {
    std::istringstream words(line);
    std::string first;
    if (!(words >> first) || first.starts_with('#') || first.starts_with('%')) continue;
    if (first != "|") {
      lhs = by_name<N>(first, nonterm_name);
      std::string arrow;
      words >> arrow;
      CHECK_EQ(arrow, "->");
    }
    std::vector<EventSlot> rhs;
    const auto compare = [&] {
      CHECK(index < rules.size());
      if (index >= rules.size()) return;
      CHECK(rules[index].lhs == lhs);
      CHECK(std::ranges::equal(rhs, rules[index].slots()));
      ++index;
      rhs.clear();
    };
    for (std::string part; words >> part;) {
      if (part == "|") {
        compare();
      } else if (part.starts_with('@')) {
        const auto id = by_name<A>(part, action_name);
        ++actions.at(static_cast<std::size_t>(id));
        CHECK(action_host(id) == lhs);
        rhs.push_back({E::Action, static_cast<std::uint16_t>(id)});
      } else if (part.starts_with('\'') || part == "IDENT" || part == "INTEGER" || part == "EOF") {
        const auto word = part.starts_with('\'') ? part.substr(1, part.size() - 2) : part;
        const auto id = by_name<K>(word, token_kind_name);
        rhs.push_back({E::Token, static_cast<std::uint16_t>(id)});
      } else if (part != "ε") {
        rhs.push_back({E::Enter, static_cast<std::uint16_t>(by_name<N>(part, nonterm_name))});
      }
    }
    compare();
  }
  CHECK_EQ(index, rules.size());
  CHECK_EQ(rules.size(), 69U);
  CHECK_EQ(actions.front(), 0U);
  for (std::size_t i = 1; i < actions.size(); ++i) CHECK_EQ(actions[i], 1U);
}

TEST_CASE("事件工具：空流、错根、非法编号、孤立事件与栈错配") {
  EventValidator empty;
  CHECK(!empty.finish().empty());
  CHECK(has(empty, "为空"));
  const auto count = empty.violations().size();
  CHECK_EQ(empty.finish().size(), count);

  EventValidator validator;
  validator.on_event(marker(E::Enter, N::Block));
  validator.on_event(marker(E::Enter, N{}));
  validator.on_event(marker(E::Exit, N::Count_));
  validator.on_event(marker(E::Exit, N::Prog));
  validator.on_event(action(A::Count_));
  validator.finish();
  CHECK(has(validator, "根产生式"));
  CHECK(has(validator, "Enter 非终结符编号非法"));
  CHECK(has(validator, "Exit 非终结符编号非法"));
  CHECK(has(validator, "栈顶不匹配"));
  CHECK(has(validator, "Action 语义动作编号非法"));
  CHECK(has(validator, "未闭合"));

  EventValidator stray;
  stray.on_event({E::Token});
  stray.on_event({static_cast<E>(255)});
  CHECK(has(stray, "孤立"));
  CHECK(has(stray, "缺少单词指针"));
  CHECK(has(stray, "未知事件"));
  CHECK_EQ(stray.violations().front().sequence, 0U);
}

TEST_CASE("事件工具：宿主、动作提前、倒序或重复都会被报告") {
  const Baseline sample("branch_loop");
  for (const auto& [from, to] :
       {std::pair{A::IfThen, A::IfElse}, std::pair{A::WhileHead, A::WhileDo}}) {
    auto events = sample.events;
    const auto it = std::ranges::find_if(events, [from](const Event& e) {
      return e.kind == E::Action && e.id == static_cast<std::uint16_t>(from);
    });
    CHECK(it != events.end());
    if (it == events.end()) continue;
    it->id = static_cast<std::uint16_t>(to);
    EventValidator validator(sample.source);
    replay(events, validator);
    CHECK(!validator.finish().empty());
    CHECK(has(validator, from == A::IfThen ? "直接宿主" : "顺序"));
  }
  auto events = sample.events;
  const auto block = std::ranges::find_if(events, [](const Event& e) {
    return e.kind == E::Action && e.id == static_cast<std::uint16_t>(A::BlockReady);
  });
  const auto duplicate = *block;
  events.insert(block, duplicate);
  events.insert(events.begin() + 1, duplicate);
  EventValidator validator(sample.source);
  replay(events, validator);
  CHECK(has(validator, "动作直接宿主应为 Block"));
  CHECK(has(validator, "重复"));
}

TEST_CASE("事件工具：识别源码种别、名字、数值、区间和数量失配") {
  const Baseline sample("arithmetic");
  const auto ident = std::ranges::find_if(sample.events, [](const Event& e) {
    return e.kind == E::Token && e.token->kind == K::Ident;
  });
  const auto integer = std::ranges::find_if(sample.events, [](const Event& e) {
    return e.kind == E::Token && e.token->kind == K::Integer;
  });
  const auto ident_index = static_cast<std::size_t>(ident - sample.events.begin());
  const auto int_index = static_cast<std::size_t>(integer - sample.events.begin());
  const auto replace = [&](std::size_t index, Token replacement, std::string_view wanted) {
    auto events = sample.events;
    events.at(index).token = &replacement;
    EventValidator validator(sample.source);
    replay(events, validator);
    validator.finish();
    CHECK(has(validator, wanted));
  };
  Token edited = *ident->token;
  edited.kind = K::Integer;
  replace(ident_index, edited, "种别与源码");
  edited.kind = K::Count_;
  replace(ident_index, edited, "种别码非法");
  edited = *ident->token;
  edited.lexeme = "different";
  replace(ident_index, edited, "名字与源码");
  edited = *integer->token;
  ++edited.value;
  replace(int_index, edited, "属性值与源码");
  edited = *ident->token;
  ++edited.range.end.offset;
  replace(ident_index, edited, "字节区间与源码");

  auto missing = sample.events;
  missing.erase(missing.begin() + static_cast<std::ptrdiff_t>(ident_index));
  EventValidator fewer(sample.source);
  replay(missing, fewer);
  fewer.finish();
  CHECK(has(fewer, "数量少于"));

  auto extra = sample.events;
  extra.push_back(*integer);
  EventValidator more(sample.source);
  replay(extra, more);
  CHECK(has(more, "数量超过"));
}

TEST_CASE("事件工具：恢复时可配置允许跳过词，区间和锚点仍检查") {
  Baseline sample("arithmetic");
  for (auto& token : sample.tokens) {
    ++token.range.begin.line;
    ++token.range.end.line;
    token.range.begin.offset += 5;
    token.range.end.offset += 5;
  }
  for (auto& event : sample.events) {
    ++event.range.begin.line;
    ++event.range.end.line;
    event.range.begin.offset += 5;
    event.range.end.offset += 5;
  }
  sample.events.front().range = {};
  sample.events.insert(sample.events.begin() + 1, Event{E::Error, 2001});
  const std::string source = "junk\n" + sample.source;
  EventValidator relaxed(source, {.allow_skipped_tokens_after_error = true});
  replay(sample.events, relaxed);
  CHECK(relaxed.finish().empty());
  EventValidator strict(source);
  replay(sample.events, strict);
  CHECK(!strict.finish().empty());

  EventValidator bounds("");
  bounds.on_event(
      {E::Enter, static_cast<std::uint16_t>(N::Prog), nullptr, {0, {1, 1, 2}, {1, 2, 1}}});
  CHECK(has(bounds, "倒序、越界"));
  CHECK(has(bounds, "零宽"));
  CHECK(has(bounds, "超前词起点"));
}

class GroupedDigits final : public std::numpunct<char> {
  char do_thousands_sep() const override { return ','; }
  std::string do_grouping() const override { return "\3"; }
};

TEST_CASE("事件工具：录制器固定经典 locale、LF 并透传") {
  struct Restore {
    std::locale saved = std::locale();
    ~Restore() { std::locale::global(saved); }
  } restore;
  std::locale::global(std::locale(std::locale::classic(), new GroupedDigits));
  EventValidator downstream;
  EventRecorder recorder(&downstream);
  recorder.on_event(marker(E::Enter, N::Prog));
  const SourceRange range{0, {1234, 5, 4}, {1234, 9, 8}};
  const Token token{K::Integer, "1234", 1234, range};
  recorder.on_event({E::Token, 0, &token, range});
  recorder.on_event(
      {E::Action, static_cast<std::uint16_t>(A::ProgramBegin), nullptr, point(range.end)});
  recorder.on_event({E::Error, 2001, nullptr, range});
  recorder.on_event({E::Error, 0, nullptr, range});
  recorder.on_event(marker(E::Exit, N::Prog));
  CHECK_EQ(recorder.text(),
           "ENTER Prog\nTOKEN INTEGER 1234 1234:5-1234:9\n"
           "ACTION ProgramBegin 1234:9\nERROR 2001 1234:5-1234:9\n"
           "ERROR - 1234:5-1234:9\nEXIT Prog\n");
  CHECK(has(downstream, "文法右部"));
}

}  // namespace
