#include <algorithm>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/explain/event_tools.hpp"
#include "../../src/ir/translator.hpp"
#include "../../src/lex/name_table.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::ir;
using N = NontermId;
using A = ActionId;
using K = TokenKind;
using Q = QOp;
using O = Operand;
using S = SymKind;

class CollectedDiags final : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

// +Rule/-Rule、@action、!编号和字面词逐项对应 Enter/Exit、Action、Error 和 Token。
// 产生式、ε 和动作均手写列出，辅助类只转换记录并核对源码词面。
class EventScript {
 public:
  EventScript(NameTable& names, std::string_view source, std::string_view script) {
    std::istringstream words{std::string{script}};
    std::vector<std::pair<N, std::size_t>> stack;
    std::size_t cursor = 0;
    SourcePos prior{};
    for (std::string word; words >> word;) {
      const auto next = source.find_first_not_of(" \t\r\n", cursor);
      const auto offset = next == std::string_view::npos ? source.size() : next;
      if (word.size() > 1 && (word.front() == '+' || word.front() == '-')) {
        const auto rule = find_enum<N>(word.substr(1), nonterm_name);
        if (word.front() == '+') {
          stack.emplace_back(rule, offset);
          append(EventKind::Enter, static_cast<std::uint16_t>(rule), point(source, offset));
        } else {
          if (stack.empty() || stack.back().first != rule) throw std::logic_error(word);
          append(EventKind::Exit, static_cast<std::uint16_t>(rule),
                 point(source, std::max(cursor, stack.back().second)));
          stack.pop_back();
        }
      } else if (word.front() == '@') {
        append(EventKind::Action, static_cast<std::uint16_t>(find_enum<A>(word, action_name)),
               prior);
        actions.emplace(prior.line, prior.col);
      } else if (word.front() == '!') {
        append(EventKind::Error, static_cast<std::uint16_t>(std::stoi(word.substr(1))),
               point(source, offset));
      } else {
        const auto kind = token_kind(word);
        if (kind == K::Eof) {
          if (offset != source.size()) throw std::logic_error("脚本没有消费全部源码");
          word.clear();
        } else if (source.substr(offset, word.size()) != word) {
          throw std::logic_error("脚本词面与源码不一致：" + word);
        }
        cursor = offset + word.size();
        prior = point(source, cursor);
        std::int64_t value = 0;
        if (kind == K::Ident) value = names.intern(word);
        if (kind == K::Integer) value = std::stoll(word);
        tokens_.push_back(Token{kind, std::move(word), value, {0, point(source, offset), prior}});
        events_.push_back(Event{EventKind::Token, 0, &tokens_.back(), tokens_.back().range});
      }
    }
    if (!stack.empty()) throw std::logic_error("脚本的产生式未退出");
  }

  std::vector<ProvId> seed_tokens(explain::ProvRegistry& registry, std::size_t count) {
    std::vector<ProvId> ids;
    for (std::size_t i = 0; i < count; ++i) {
      auto& token = tokens_.at(i);
      token.prov = registry.add(Stage::Token, token.range);
      ids.push_back(token.prov);
    }
    return ids;
  }

  std::size_t token_count() const { return tokens_.size(); }

  void seed_first_action(ProvId id) {
    const auto action_it = std::ranges::find_if(
        events_, [](const Event& event) { return event.kind == EventKind::Action; });
    if (action_it == events_.end()) throw std::logic_error("脚本缺少动作");
    action_it->prov = id;
  }

  Token& token_at(std::size_t index) { return tokens_.at(index); }
  std::vector<Event>& raw_events() { return events_; }

  EventScript(const EventScript&) = delete;
  EventScript& operator=(const EventScript&) = delete;

  void replay(Translator& translator, bool report_errors = true) const {
    replay_into(translator, report_errors ? &translator.diagnostics() : nullptr);
  }

  void replay_into(EventSink& sink, DiagSink* diagnostics = nullptr) const {
    for (const auto& event : events_) {
      if (diagnostics && event.kind == EventKind::Error) {
        Diag diag;
        diag.code = event.id;
        diag.range = event.range;
        diag.message = "脚本中的语法错误";
        diagnostics->report(std::move(diag));
      }
      sink.on_event(event);
    }
  }

  std::set<std::pair<std::uint32_t, std::uint32_t>> actions;

 private:
  static SourcePos point(std::string_view source, std::size_t offset) {
    SourcePos pos{1, 1, static_cast<std::uint32_t>(offset)};
    for (char ch : source.substr(0, offset)) {
      if (ch == '\n') {
        ++pos.line;
        pos.col = 1;
      } else {
        ++pos.col;
      }
    }
    return pos;
  }

  template <class E>
  static E find_enum(std::string_view name, std::string_view (*spelling)(E) noexcept) {
    for (std::uint16_t i = 1; i < static_cast<std::uint16_t>(E::Count_); ++i) {
      if (spelling(static_cast<E>(i)) == name) return static_cast<E>(i);
    }
    throw std::logic_error("脚本中的未知非终结符或动作");
  }

  static K token_kind(std::string_view word) {
    if (word == "EOF") return K::Eof;
    for (auto i = static_cast<unsigned>(K::KwProgram); i < static_cast<unsigned>(K::Count_); ++i) {
      if (token_kind_name(static_cast<K>(i)) == word) return static_cast<K>(i);
    }
    return word.front() >= '0' && word.front() <= '9' ? K::Integer : K::Ident;
  }

  void append(EventKind kind, std::uint16_t id, SourcePos pos) {
    events_.push_back(Event{kind, id, nullptr, {0, pos, pos}});
  }

  std::deque<Token> tokens_;
  std::vector<Event> events_;
};

constexpr auto k_arithmetic = R"events(
+Prog program arithmetic @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt var +VarItem x @declare_var
-VarItem +VarTail -VarTail -VarOpt +ProcOpt -ProcOpt @block_ready +Body begin +Statement x := +Exp
+SignOpt -SignOpt +Term +Factor 1 @load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @assign -Statement +StatementTail ; +Statement write ( +WriteItem +Exp +SignOpt -SignOpt
+Term +Factor x @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail +AddOp + -AddOp +Term
+Factor 2 @load_integer -Factor +MulTail +MulOp * -MulOp +Factor 3 @load_integer -Factor @multiplicative
+MulTail -MulTail -MulTail -Term @additive +AddTail -AddTail -AddTail -Exp @write -WriteItem +WriteTail
-WriteTail ) -Statement +StatementTail -StatementTail -StatementTail end -Body -Block EOF @program_end
-Prog
)events";

constexpr auto k_branch_loop = R"events(
+Prog program branchloop @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt var +VarItem x @declare_var
-VarItem +VarTail -VarTail -VarOpt +ProcOpt -ProcOpt @block_ready +Body begin +Statement x := +Exp
+SignOpt -SignOpt +Term +Factor 0 @load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @assign -Statement +StatementTail ; +Statement while @while_head +Condition +Exp +SignOpt
-SignOpt +Term +Factor x @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp
+RelOp < -RelOp +Exp +SignOpt -SignOpt +Term +Factor 3 @load_integer -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp @compare -Condition do @while_do +Statement +Body begin +Statement if
+Condition odd +Exp +SignOpt -SignOpt +Term +Factor x @load_name -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp @test_odd -Condition then @if_then +Statement write ( +WriteItem +Exp
+SignOpt -SignOpt +Term +Factor x @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement +ElseOpt else @if_else +Statement
write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor 0 @load_integer -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement -ElseOpt @if_end
-Statement +StatementTail ; +Statement x := +Exp +SignOpt -SignOpt +Term +Factor x @load_name -Factor
+MulTail -MulTail -Term @apply_sign +AddTail +AddOp + -AddOp +Term +Factor 1 @load_integer -Factor
+MulTail -MulTail -Term @additive +AddTail -AddTail -AddTail -Exp @assign -Statement +StatementTail
-StatementTail -StatementTail end -Body -Statement @while_end -Statement +StatementTail -StatementTail
-StatementTail end -Body -Block EOF @program_end -Prog
)events";

constexpr auto k_nested_call = R"events(
+Prog program nestedcall @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt var +VarItem sum
@declare_var -VarItem +VarTail -VarTail -VarOpt +ProcOpt +ProcItem procedure outer @proc_begin (
+FormalOpt +FormalItem limit @declare_param -FormalItem +FormalTail -FormalTail -FormalOpt ) ; +Block
+ConstOpt -ConstOpt +VarOpt var +VarItem k @declare_var -VarItem +VarTail -VarTail -VarOpt +ProcOpt
+ProcItem procedure inner @proc_begin ( +FormalOpt +FormalItem delta @declare_param -FormalItem
+FormalTail -FormalTail -FormalOpt ) ; +Block +ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt -ProcOpt
@block_ready +Body begin +Statement sum := +Exp +SignOpt -SignOpt +Term +Factor sum @load_name -Factor
+MulTail -MulTail -Term @apply_sign +AddTail +AddOp + -AddOp +Term +Factor delta @load_name -Factor
+MulTail -MulTail -Term @additive +AddTail -AddTail -AddTail -Exp @assign -Statement +StatementTail
-StatementTail end -Body -Block @proc_end -ProcItem +ProcTail -ProcTail -ProcOpt @block_ready +Body begin
+Statement k := +Exp +SignOpt -SignOpt +Term +Factor limit @load_name -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp @assign -Statement +StatementTail ; +Statement call inner +ActualOpt (
+ActualItem +Exp +SignOpt -SignOpt +Term +Factor k @load_name -Factor +MulTail -MulTail -Term @apply_sign
+AddTail -AddTail -Exp @argument -ActualItem +ActualTail -ActualTail ) -ActualOpt @call -Statement
+StatementTail -StatementTail -StatementTail end -Body -Block @proc_end -ProcItem +ProcTail -ProcTail
-ProcOpt @block_ready +Body begin +Statement sum := +Exp +SignOpt -SignOpt +Term +Factor 1 @load_integer
-Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @assign -Statement +StatementTail ;
+Statement call outer +ActualOpt ( +ActualItem +Exp +SignOpt -SignOpt +Term +Factor 5 @load_integer
-Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @argument -ActualItem +ActualTail
-ActualTail ) -ActualOpt @call -Statement +StatementTail ; +Statement write ( +WriteItem +Exp +SignOpt
-SignOpt +Term +Factor sum @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp
@write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail -StatementTail -StatementTail
-StatementTail end -Body -Block EOF @program_end -Prog
)events";

constexpr auto k_fact_recursive = R"events(
+Prog program demo @program_begin ; +Block +ConstOpt const +ConstItem max := 10 @declare_const -ConstItem
+ConstTail -ConstTail -ConstOpt +VarOpt var +VarItem n @declare_var -VarItem +VarTail , +VarItem r
@declare_var -VarItem +VarTail -VarTail -VarTail -VarOpt +ProcOpt +ProcItem procedure fact @proc_begin (
+FormalOpt +FormalItem k @declare_param -FormalItem +FormalTail -FormalTail -FormalOpt ) ; +Block
+ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt -ProcOpt @block_ready +Body begin +Statement if +Condition
+Exp +SignOpt -SignOpt +Term +Factor k @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp +RelOp <= -RelOp +Exp +SignOpt -SignOpt +Term +Factor 1 @load_integer -Factor +MulTail
-MulTail -Term @apply_sign +AddTail -AddTail -Exp @compare -Condition then @if_then +Statement r := +Exp
+SignOpt -SignOpt +Term +Factor 1 @load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @assign -Statement +ElseOpt else @if_else +Statement +Body begin +Statement call fact
+ActualOpt ( +ActualItem +Exp +SignOpt -SignOpt +Term +Factor k @load_name -Factor +MulTail -MulTail
-Term @apply_sign +AddTail +AddOp - -AddOp +Term +Factor 1 @load_integer -Factor +MulTail -MulTail -Term
@additive +AddTail -AddTail -AddTail -Exp @argument -ActualItem +ActualTail -ActualTail ) -ActualOpt
@call -Statement +StatementTail ; +Statement r := +Exp +SignOpt -SignOpt +Term +Factor r @load_name
-Factor +MulTail +MulOp * -MulOp +Factor k @load_name -Factor @multiplicative +MulTail -MulTail -MulTail
-Term @apply_sign +AddTail -AddTail -Exp @assign -Statement +StatementTail -StatementTail -StatementTail
end -Body -Statement -ElseOpt @if_end -Statement +StatementTail -StatementTail end -Body -Block @proc_end
-ProcItem +ProcTail -ProcTail -ProcOpt @block_ready +Body begin +Statement read ( +ReadItem n @read
-ReadItem +ReadTail -ReadTail ) -Statement +StatementTail ; +Statement if +Condition +Exp +SignOpt
-SignOpt +Term +Factor n @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp
+RelOp > -RelOp +Exp +SignOpt -SignOpt +Term +Factor max @load_name -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp @compare -Condition then @if_then +Statement write ( +WriteItem +Exp
+SignOpt -SignOpt +Term +Factor 0 @load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement +ElseOpt else @if_else +Statement
+Body begin +Statement call fact +ActualOpt ( +ActualItem +Exp +SignOpt -SignOpt +Term +Factor n
@load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @argument -ActualItem
+ActualTail -ActualTail ) -ActualOpt @call -Statement +StatementTail ; +Statement write ( +WriteItem +Exp
+SignOpt -SignOpt +Term +Factor r @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail -StatementTail
-StatementTail end -Body -Statement -ElseOpt @if_end -Statement +StatementTail -StatementTail
-StatementTail end -Body -Block EOF @program_end -Prog
)events";

constexpr auto k_zero = R"events(
+Prog program demo @program_begin ; +Block +ConstOpt const +ConstItem z := 0 @declare_const -ConstItem
+ConstTail -ConstTail -ConstOpt +VarOpt -VarOpt +ProcOpt -ProcOpt @block_ready +Body begin +Statement
write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor 1 @load_integer -Factor +MulTail +MulOp / -MulOp
+Factor 0 @load_integer -Factor @multiplicative +MulTail -MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail ; +Statement write (
+WriteItem +Exp +SignOpt -SignOpt +Term +Factor 1 @load_integer -Factor +MulTail +MulOp / -MulOp +Factor
z @load_name -Factor @multiplicative +MulTail -MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp
@write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail -StatementTail -StatementTail end
-Body -Block EOF @program_end -Prog
)events";

constexpr auto k_duplicate = R"events(
+Prog program demo @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt +ProcItem
procedure p @proc_begin ( +FormalOpt -FormalOpt ) ; +Block +ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt
-ProcOpt @block_ready +Body begin +Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor 1
@load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @write -WriteItem
+WriteTail -WriteTail ) -Statement +StatementTail -StatementTail end -Body -Block @proc_end -ProcItem
+ProcTail ; +ProcItem procedure p @proc_begin ( +FormalOpt -FormalOpt ) ; +Block +ConstOpt -ConstOpt
+VarOpt -VarOpt +ProcOpt -ProcOpt @block_ready +Body begin +Statement write ( +WriteItem +Exp +SignOpt
-SignOpt +Term +Factor 2 @load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp
@write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail -StatementTail end -Body -Block
@proc_end -ProcItem +ProcTail -ProcTail -ProcTail -ProcOpt @block_ready +Body begin +Statement write (
+WriteItem +Exp +SignOpt -SignOpt +Term +Factor missing @load_name -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail ;
+Statement call p +ActualOpt -ActualOpt @call -Statement +StatementTail -StatementTail -StatementTail end
-Body -Block EOF @program_end -Prog
)events";

constexpr auto k_recovery = R"events(
+Prog program demo @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt -ProcOpt
@block_ready +Body begin +Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor 1
@load_integer -Factor +MulTail +MulOp / -MulOp +Factor !2009 -Factor +MulTail -MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail ;
+Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor missing @load_name -Factor +MulTail
-MulTail -Term @apply_sign +AddTail -AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement
+StatementTail ; +Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor 1 @load_integer
-Factor +MulTail +MulOp / -MulOp +Factor 0 @load_integer -Factor @multiplicative +MulTail -MulTail
-MulTail -Term @apply_sign +AddTail -AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement
+StatementTail -StatementTail -StatementTail -StatementTail end -Body -Block EOF @program_end -Prog
)events";

constexpr auto k_extra = R"events(
+Prog program demo @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt var +VarItem x @declare_var
-VarItem +VarTail -VarTail -VarOpt +ProcOpt +ProcItem procedure p @proc_begin ( +FormalOpt +FormalItem a
@declare_param -FormalItem +FormalTail , +FormalItem b @declare_param -FormalItem +FormalTail -FormalTail
-FormalTail -FormalOpt ) ; +Block +ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt -ProcOpt @block_ready
+Body begin +Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor a @load_name -Factor
+MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @write -WriteItem +WriteTail , +WriteItem +Exp
+SignOpt -SignOpt +Term +Factor b @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail
-AddTail -Exp @write -WriteItem +WriteTail -WriteTail -WriteTail ) -Statement +StatementTail
-StatementTail end -Body -Block @proc_end -ProcItem +ProcTail -ProcTail -ProcOpt @block_ready +Body begin
+Statement x := +Exp +SignOpt -SignOpt +Term +Factor 0 @load_integer -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp @assign -Statement +StatementTail ; +Statement while @while_head
+Condition +Exp +SignOpt -SignOpt +Term +Factor x @load_name -Factor +MulTail -MulTail -Term @apply_sign
+AddTail -AddTail -Exp +RelOp < -RelOp +Exp +SignOpt -SignOpt +Term +Factor 1 @load_integer -Factor
+MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @compare -Condition do @while_do +Statement
+Body begin +Statement if +Condition +Exp +SignOpt -SignOpt +Term +Factor x @load_name -Factor +MulTail
-MulTail -Term @apply_sign +AddTail -AddTail -Exp +RelOp = -RelOp +Exp +SignOpt -SignOpt +Term +Factor 0
@load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @compare -Condition then
@if_then +Statement call p +ActualOpt ( +ActualItem +Exp +SignOpt - -SignOpt +Term +Factor 3 @load_integer
-Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @argument -ActualItem +ActualTail ,
+ActualItem +Exp +SignOpt -SignOpt +Term +Factor x @load_name -Factor +MulTail -MulTail -Term @apply_sign
+AddTail +AddOp + -AddOp +Term +Factor 2 @load_integer -Factor +MulTail +MulOp * -MulOp +Factor 3
@load_integer -Factor @multiplicative +MulTail -MulTail -MulTail -Term @additive +AddTail -AddTail
-AddTail -Exp @argument -ActualItem +ActualTail -ActualTail -ActualTail ) -ActualOpt @call -Statement
+ElseOpt -ElseOpt @if_end -Statement +StatementTail ; +Statement x := +Exp +SignOpt -SignOpt +Term
+Factor x @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail +AddOp + -AddOp +Term +Factor 1
@load_integer -Factor +MulTail -MulTail -Term @additive +AddTail -AddTail -AddTail -Exp @assign
-Statement +StatementTail -StatementTail -StatementTail end -Body -Statement @while_end -Statement
+StatementTail -StatementTail -StatementTail end -Body -Block EOF @program_end -Prog
)events";

std::string fixture(std::string_view name, const char* file) {
  const auto path = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases/m0" /
                    std::string{name} / file;
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::logic_error("找不到手算基准文件");
  return {std::istreambuf_iterator<char>{input}, {}};
}

O golden_operand(std::string value, bool jump_target) {
  if (value == "-") return {};
  if (value.starts_with('s')) return O::sym(static_cast<SymId>(std::stoul(value.substr(1))));
  if (value.starts_with('t')) return O::temp(std::stoll(value.substr(1)));
  if (jump_target) return O::quad_index(static_cast<std::uint32_t>(std::stoul(value)));
  return O::constant(std::stoll(value));
}

std::vector<std::vector<Quad>> golden_quads(std::string_view name) {
  const std::map<std::string, Q> ops = {
      {"Enter", Q::Enter}, {"Assign", Q::Assign}, {"Mul", Q::Mul},     {"Add", Q::Add},
      {"Write", Q::Write}, {"Ret", Q::Ret},       {"JLt", Q::JLt},     {"Jmp", Q::Jmp},
      {"Odd", Q::Odd},     {"Jz", Q::Jz},         {"Param", Q::Param}, {"Call", Q::Call},
      {"JLe", Q::JLe},     {"Sub", Q::Sub},       {"Read", Q::Read},   {"JGt", Q::JGt},
  };
  // 同时读取单函数、含函数列的表，以及阶乘中的两张表。
  const std::regex row(R"(^\|\s*(?:[^|]*\|\s*)?(\d+)\s*\|\s*\((\w+), ([^,]+), ([^,]+), ([^)]+)\))");
  std::vector<std::vector<Quad>> code;
  std::istringstream document(fixture(name, "expected-quads.md"));
  for (std::string line; std::getline(document, line);) {
    std::smatch match;
    if (!std::regex_search(line, match, row)) continue;
    const auto index = std::stoul(match[1].str());
    const auto op = match[2].str();
    if (index == 0) code.emplace_back();
    if (code.empty() || code.back().size() != index) throw std::logic_error("手算表下标不连续");
    code.back().push_back(Quad{ops.at(op), golden_operand(match[3].str(), false),
                               golden_operand(match[4].str(), false),
                               golden_operand(match[5].str(), op.starts_with('J'))});
  }
  if (name == "fact_recursive") std::reverse(code.begin(), code.end());
  return code;
}

void same_operand(O actual, O expected) {
  CHECK(actual.kind == expected.kind);
  CHECK_EQ(actual.value, expected.value);
}

void check_prov(const Translator& t, const EventScript& s, ProvId prov) {
  CHECK(prov != kNoProv);
  const auto it = t.sources().find(prov);
  CHECK(it != t.sources().end());
  if (it != t.sources().end()) {
    const auto& range = it->second;
    CHECK(s.actions.contains({range.begin.line, range.begin.col}));
    CHECK_EQ(range.begin.offset, range.end.offset);
  }
}

void compare_quads(std::string_view name, const Module& module, const Translator& t,
                   const EventScript& script) {
  const auto golden = golden_quads(name);
  CHECK_EQ(module.functions.size(), golden.size());
  if (module.functions.size() != golden.size()) return;
  std::set<ProvId> used;
  for (std::size_t i = 0; i < golden.size(); ++i) {
    const auto& code = module.functions[i].code;
    CHECK_EQ(code.size(), golden[i].size());
    if (code.size() != golden[i].size()) continue;
    for (std::size_t j = 0; j < code.size(); ++j) {
      const auto& q = code[j];
      const auto& want = golden[i][j];
      CHECK(q.op == want.op);
      same_operand(q.a1, want.a1);
      same_operand(q.a2, want.a2);
      same_operand(q.res, want.res);
      check_prov(t, script, q.prov);
      CHECK(used.insert(q.prov).second);
    }
  }
  CHECK(!t.sources().empty());
  ProvId expected_id = 1;
  for (const auto& record : t.registry().records()) CHECK_EQ(record.id, expected_id++);
  for (const auto& [id, range] : t.sources()) {
    CHECK(id != kNoProv);
    CHECK(t.registry().contains(id));
    if (!t.registry().contains(id)) continue;
    const auto& record = t.registry().at(id);
    const bool is_patch = std::ranges::any_of(t.ledger(), [id](const PatchEntry& entry) {
      return entry.op == PatchOp::Backpatch && entry.prov == id;
    });
    CHECK(record.stage == (is_patch ? Stage::Parse : Stage::Quad));
    CHECK(record.range.has_value());
    if (!record.range) continue;
    CHECK_EQ(record.range->file, range.file);
    CHECK_EQ(record.range->begin.line, range.begin.line);
    CHECK_EQ(record.range->begin.col, range.begin.col);
    CHECK_EQ(record.range->begin.offset, range.begin.offset);
    CHECK_EQ(record.range->end.line, range.end.line);
    CHECK_EQ(record.range->end.col, range.end.col);
    CHECK_EQ(record.range->end.offset, range.end.offset);
    check_prov(t, script, id);
  }
}

struct ExpectedPatch {
  std::uint32_t site;
  std::optional<std::uint32_t> target{};
};

void check_ledger(const Translator& t, const EventScript& script, SymId proc,
                  std::initializer_list<ExpectedPatch> expected) {
  auto next = expected.begin();
  const auto& ledger = t.ledger();
  for (std::size_t i = 0; i < ledger.size(); ++i) {
    const auto& row = ledger[i];
    if (row.proc != proc) continue;
    CHECK_EQ(row.seq, i);
    CHECK(next != expected.end());
    if (next == expected.end()) return;
    check_prov(t, script, row.prov);
    CHECK(row.sites == std::vector{next->site});
    CHECK(row.target == next->target);
    if (next->target) {
      CHECK(row.op == PatchOp::Backpatch);
      CHECK(row.inputs == (std::vector<std::vector<std::uint32_t>>{{next->site}}));
      CHECK_EQ(row.changes.size(), 1U);
      if (row.changes.size() == 1) {
        CHECK_EQ(row.changes.front().index, next->site);
        same_operand(row.changes.front().before, {});
        same_operand(row.changes.front().after, O::quad_index(*next->target));
      }
    } else {
      CHECK(row.op == PatchOp::MakeList);
      CHECK(row.inputs.empty());
      CHECK(row.changes.empty());
    }
    ++next;
  }
  CHECK(next == expected.end());
}

struct ExpectedSymbol {
  std::string_view name;
  S kind;
  std::int32_t level;
  SymId scope;
  std::int32_t offset = 0;
  std::int32_t frame = 0;
  std::vector<SymId> params{};
};

void check_symbols(const Module& m, std::initializer_list<ExpectedSymbol> rows) {
  CHECK_EQ(m.symbols.size(), rows.size());
  if (m.symbols.size() != rows.size()) return;
  std::size_t i = 0;
  for (const auto& want : rows) {
    const auto& s = m.symbols[i];
    CHECK_EQ(s.id, i++);
    CHECK_EQ(s.name, want.name);
    CHECK(s.kind == want.kind);
    CHECK_EQ(s.level, want.level);
    CHECK_EQ(s.scope, want.scope);
    CHECK_EQ(s.offset, want.offset);
    CHECK_EQ(s.frame_size, want.frame);
    CHECK(s.params == want.params);
  }
}

std::vector<int> execute(const backend::Program& program, std::string_view data, bool display) {
  std::istringstream input{std::string{data}};
  backend::VMOptions options;
  options.display = display;
  backend::VM vm(program, input, options);
  while (!vm.halted()) vm.step();
  return vm.output;
}

struct Run {
  std::string_view input;
  std::vector<int> output;
};

void check_vm(const Module& m, const Translator& t, std::initializer_list<Run> cases) {
  for (bool optimize : {false, true}) {
    const auto program = backend::compile_module(m, backend::ModuleLayout{t.sources()}, optimize);
    CHECK(std::any_of(program.code.begin(), program.code.end(), [&](const auto& instruction) {
      const auto it = t.sources().find(instruction.prov);
      return it != t.sources().end() && instruction.line == static_cast<int>(it->second.begin.line);
    }));
    for (bool display : {false, true}) {
      for (const auto& run : cases) CHECK(execute(program, run.input, display) == run.output);
    }
  }
}

struct Scenario {
  NameTable names;
  CollectedDiags diags;
  Translator translator{names, diags};
};

void replay_golden(const EventScript& script, std::string_view source, std::string_view name,
                   Translator& translator) {
  explain::EventValidator validator(source);
  explain::EventRecorder recorder(&translator);
  explain::TeeEventSink pipeline(validator, recorder);
  script.replay_into(pipeline);
  for (const auto& problem : validator.finish()) {
    check::fail(
        __FILE__, __LINE__,
        std::string{name} + " #" + std::to_string(problem.sequence) + " " + problem.message);
  }
  auto expected = fixture(name, "expected-events.txt");
  std::erase(expected, '\r');
  CHECK_EQ(recorder.text(), expected);
}

TEST_CASE("翻译与 VM：算术手算四元式逐条一致，关闭和开启优化均输出 7") {
  Scenario s;
  const auto source = fixture("arithmetic", "prog.pl0");
  EventScript script(s.names, source, k_arithmetic);
  replay_golden(script, source, "arithmetic", s.translator);
  auto result = s.translator.finish();
  CHECK(result.executable && result.module);
  CHECK(s.diags.items.empty());
  if (!result.module) return;
  compare_quads("arithmetic", *result.module, s.translator, script);
  check_symbols(*result.module,
                {{"arithmetic", S::Proc, -1, kNoSym, 0, 4}, {"x", S::Var, 0, 0, 3}});
  CHECK(s.translator.ledger().empty());
  check_vm(*result.module, s.translator, {{"", {7}}});
}

TEST_CASE("翻译与 VM：分支循环逐条对拍，账本顺序与 odd 输出一致") {
  Scenario s;
  const auto source = fixture("branch_loop", "prog.pl0");
  EventScript script(s.names, source, k_branch_loop);
  replay_golden(script, source, "branch_loop", s.translator);
  auto result = s.translator.finish();
  CHECK(result.executable && result.module);
  CHECK(s.diags.items.empty());
  if (!result.module) return;
  compare_quads("branch_loop", *result.module, s.translator, script);
  check_symbols(*result.module,
                {{"branchloop", S::Proc, -1, kNoSym, 0, 4}, {"x", S::Var, 0, 0, 3}});
  check_ledger(s.translator, script, 0,
               {{2}, {3}, {2, 4}, {5}, {6}, {6, 7}, {8}, {5, 9}, {8, 10}, {3, 13}});
  check_vm(*result.module, s.translator, {{"", {0, 1, 0}}});
}

TEST_CASE("翻译与 VM：嵌套调用逐条对拍并验证三层静态作用域") {
  Scenario s;
  const auto source = fixture("nested_call", "prog.pl0");
  EventScript script(s.names, source, k_nested_call);
  replay_golden(script, source, "nested_call", s.translator);
  auto result = s.translator.finish();
  CHECK(result.executable && result.module);
  CHECK(s.diags.items.empty());
  if (!result.module) return;
  compare_quads("nested_call", *result.module, s.translator, script);
  check_symbols(*result.module, {{"nestedcall", S::Proc, -1, kNoSym, 0, 4},
                                 {"sum", S::Var, 0, 0, 3},
                                 {"outer", S::Proc, 0, 0, 0, 5, {3}},
                                 {"limit", S::Param, 1, 2, 3},
                                 {"k", S::Var, 1, 2, 4},
                                 {"inner", S::Proc, 1, 2, 0, 4, {6}},
                                 {"delta", S::Param, 2, 5, 3}});
  CHECK(s.translator.ledger().empty());
  const auto rows = s.translator.symbols().xref();
  CHECK_EQ(rows.size(), 6U);
  const auto& refs = rows.at(0).references;
  CHECK_EQ(refs.size(), 4U);
  CHECK_EQ(refs.at(0).level_diff, 2);
  CHECK_EQ(refs.at(1).level_diff, 2);
  CHECK(refs.at(0).use == RefUse::Write);
  CHECK(refs.at(1).use == RefUse::Read);
  check_vm(*result.module, s.translator, {{"", {6}}});
}

TEST_CASE("翻译与 VM：阶乘主程序和递归体逐条对拍，四组输入都正确") {
  Scenario s;
  const auto source = fixture("fact_recursive", "prog.pl0");
  EventScript script(s.names, source, k_fact_recursive);
  replay_golden(script, source, "fact_recursive", s.translator);
  auto result = s.translator.finish();
  CHECK(result.executable && result.module);
  CHECK(s.diags.items.empty());
  if (!result.module) return;
  compare_quads("fact_recursive", *result.module, s.translator, script);
  check_symbols(*result.module, {{"demo", S::Proc, -1, kNoSym, 0, 5},
                                 {"max", S::Const, 0, 0},
                                 {"n", S::Var, 0, 0, 3},
                                 {"r", S::Var, 0, 0, 4},
                                 {"fact", S::Proc, 0, 0, 0, 4, {5}},
                                 {"k", S::Param, 1, 4, 3}});
  CHECK_EQ(result.module->symbols.at(1).value, 10);
  check_ledger(s.translator, script, 4, {{1}, {2}, {1, 3}, {4}, {2, 5}, {4, 10}});
  check_ledger(s.translator, script, 0, {{2}, {3}, {2, 4}, {5}, {3, 6}, {5, 9}});
  const auto rows = s.translator.symbols().xref();
  const auto& calls = rows.at(3).references;
  CHECK_EQ(calls.size(), 2U);
  CHECK_EQ(calls.at(0).level_diff, 1);
  CHECK_EQ(calls.at(1).level_diff, 0);
  check_vm(*result.module, s.translator, {{"3", {6}}, {"0", {1}}, {"1", {1}}, {"11", {0}}});
}

TEST_CASE("翻译与 VM：裸 if、单目负号、多个实参与 write 列表") {
  const auto source = R"(
program demo; var x
procedure p(a, b); begin write(a, b) end
begin x := 0; while x < 1 do
  begin if x = 0 then call p(-3, x + 2 * 3); x := x + 1 end
end)";
  Scenario s;
  EventScript script(s.names, source, k_extra);
  script.replay(s.translator);
  auto result = s.translator.finish();
  CHECK(result.executable && result.module);
  CHECK(s.diags.items.empty());
  if (!result.module) return;
  const auto& code = result.module->functions.at(0).code;
  bool has_neg = false;
  bool contiguous = false;
  for (std::size_t i = 0; i < code.size(); ++i) {
    if (code[i].op == Q::Neg && code[i].a1.kind == O::Kind::Const && code[i].a1.value == 3) {
      has_neg = true;
    }
    if (i >= 2 && code[i].op == Q::Call) {
      contiguous = code[i - 2].op == Q::Param && code[i - 1].op == Q::Param;
      same_operand(code[i].a2, O::constant(2));
    }
  }
  CHECK(has_neg);
  CHECK(contiguous);
  check_vm(*result.module, s.translator, {{"", {-3, 6}}});
}

TEST_CASE("翻译：S07 字面量零和常量名零均警告并保留 Div") {
  Scenario s;
  const std::string_view source =
      "program demo; const z := 0\nbegin write(1 / 0);\nwrite(1 / z) end";
  EventScript script(s.names, source, k_zero);
  script.replay(s.translator);
  auto result = s.translator.finish();
  CHECK(result.executable && result.module);
  CHECK_EQ(s.diags.items.size(), 2U);
  // 诊断区间精确覆盖从 `/` 起点到除数最后一个单词终点："/ 0"（2:15-2:18）与 "/ z"（3:9-3:12）。
  constexpr std::uint32_t expected_cols[2][2] = {{15U, 18U}, {9U, 12U}};
  for (std::size_t i = 0; i < s.diags.items.size(); ++i) {
    const auto& d = s.diags.items[i];
    CHECK_EQ(d.code, diag_code::kKnownZeroDivisor);
    CHECK(d.severity == Severity::Warning);
    CHECK_EQ(d.range.begin.line, i + 2);
    CHECK_EQ(d.range.end.line, i + 2);
    CHECK_EQ(d.range.begin.col, expected_cols[i][0]);
    CHECK_EQ(d.range.end.col, expected_cols[i][1]);
    CHECK_EQ(source.substr(d.range.begin.offset, d.range.end.offset - d.range.begin.offset),
             i == 0 ? "/ 0" : "/ z");
  }
  if (!result.module) return;
  std::vector<ProvId> divisions;
  for (const auto& q : result.module->functions.at(0).code) {
    if (q.op == Q::Div) {
      same_operand(q.a2, O::constant(0));
      divisions.push_back(q.prov);
    }
  }
  CHECK_EQ(divisions.size(), 2U);
  for (bool optimize : {false, true}) {
    const auto pg = backend::compile_module(*result.module, {s.translator.sources()}, optimize);
    try {
      execute(pg, "", false);
      CHECK(false);
    } catch (const std::runtime_error& error) {
      const auto message = std::string_view{error.what()};
      CHECK(message.find("E5000") != std::string_view::npos);
      CHECK(message.find("line=2 ") != std::string_view::npos);
      CHECK(message.find("除数为零") != std::string_view::npos);
    }
  }
}

TEST_CASE("翻译：表达式恢复跳过动作，后续语义错误及 S07 仍可报告") {
  Scenario s;
  EventScript script(s.names, "program demo; begin write(1 / ); write(missing); write(1 / 0) end",
                     k_recovery);
  script.replay(s.translator);
  const auto result = s.translator.finish();
  CHECK(!result.executable);
  CHECK(!result.module);
  CHECK_EQ(s.translator.sources().size(), 1U);  // 错误前仅有 Enter。
  CHECK_EQ(s.diags.items.size(), 3U);
  if (s.diags.items.size() == 3) {
    CHECK_EQ(s.diags.items[0].code, diag_code::kExpectedExpression);
    CHECK_EQ(s.diags.items[1].code, diag_code::kUndeclaredName);
    CHECK_EQ(s.diags.items[2].code, diag_code::kKnownZeroDivisor);
  }
}

TEST_CASE("翻译：重复过程进入恢复作用域，结束后仍检查主程序") {
  Scenario s;
  EventScript script(s.names,
                     "program demo; procedure p(); begin write(1) end; "
                     "procedure p(); begin write(2) end begin write(missing); call p end",
                     k_duplicate);
  script.replay(s.translator);
  const auto result = s.translator.finish();
  CHECK(!result.executable);
  CHECK(!result.module);
  CHECK_EQ(s.diags.items.size(), 2U);
  if (s.diags.items.size() == 2) {
    CHECK_EQ(s.diags.items[0].code, diag_code::kDuplicateDeclaration);
    CHECK_EQ(s.diags.items[1].code, diag_code::kUndeclaredName);
  }
  const auto symbols = s.translator.symbols().symbols();
  CHECK_EQ(symbols.size(), 3U);  // demo、首个 p、重复 p 的隐藏恢复符号。
  CHECK_EQ(symbols.at(1).use.calls, 1U);
  CHECK_EQ(s.translator.symbols().xref().size(), 1U);  // 隐藏恢复符号不进 xref。
}

TEST_CASE("翻译：共享诊断接收器观察到词法错误后只做语义检查") {
  Scenario s;
  Diag error;
  error.code = diag_code::kInvalidCharacter;
  s.translator.diagnostics().report(std::move(error));
  EventScript script(s.names, fixture("arithmetic", "prog.pl0"), k_arithmetic);
  script.replay(s.translator);
  CHECK(!s.translator.finish().executable);
  CHECK(s.translator.sources().empty());
  CHECK(s.translator.ledger().empty());
  CHECK_EQ(s.diags.items.size(), 1U);
  CHECK_EQ(s.translator.symbols().symbol(1).use.references, 2U);
}

TEST_CASE("翻译：仅收到 Error 事件也会停止 IR 并安全跳过 IfEnd") {
  const auto events = R"(
+Prog program demo @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt -ProcOpt
@block_ready +Body begin +Statement if +Condition odd +Exp +SignOpt -SignOpt +Term
+Factor 1 @load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp
@test_odd -Condition then @if_then +Statement !2010 -Statement +ElseOpt -ElseOpt -Statement
+StatementTail ; +Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term
+Factor missing @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp
@write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail -StatementTail -StatementTail
end -Body -Block EOF @program_end -Prog
)";
  Scenario s;
  EventScript script(s.names, "program demo; begin if odd 1 then ; write(missing) end", events);
  script.replay(s.translator, false);
  const auto result = s.translator.finish();
  CHECK(!result.executable);
  CHECK(!result.module);
  CHECK_EQ(s.translator.ledger().size(), 3U);  // 真、假链与 then 回填均在恢复之前。
  CHECK_EQ(s.diags.items.size(), 1U);
  if (s.diags.items.size() == 1) CHECK_EQ(s.diags.items[0].code, diag_code::kUndeclaredName);
}

TEST_CASE("IR：归档检验构建时的父过程，移动后仍能回填已有链") {
  QuadBuilder original;
  original.begin_function(0, 0);
  original.begin_function(1, 1);
  original.begin_function(3, 2);
  original.emit(Q::Enter, O::sym(3));
  auto next = original.makelist(original.emit(Q::Jmp));
  auto builder = std::move(original);
  builder.backpatch(next, builder.nextquad());
  builder.emit(Q::Ret);
  builder.end_function();
  builder.emit(Q::Enter, O::sym(1));
  builder.emit(Q::Ret);
  builder.end_function();
  builder.begin_function(2, 1);
  builder.emit(Q::Enter, O::sym(2));
  builder.emit(Q::Ret);
  builder.end_function();
  builder.emit(Q::Enter, O::sym(0));
  builder.emit(Q::Ret);
  builder.end_function();

  std::vector<Symbol> symbols(4);
  for (SymId i = 0; i < 4; ++i) {
    symbols[i].id = i;
    symbols[i].kind = S::Proc;
  }
  symbols[0].level = -1;
  symbols[1].scope = symbols[2].scope = 0;
  symbols[3].level = 1;
  symbols[3].scope = 2;  // 与实际父过程同层，但为另一个作用域。
  bool rejected = false;
  try {
    builder.finish_module(symbols);
  } catch (const std::logic_error& error) {
    rejected = std::string_view{error.what()}.find("父作用域") != std::string_view::npos;
  }
  CHECK(rejected);
  symbols[3].scope = 1;
  CHECK_EQ(builder.finish_module(symbols).functions.size(), 4U);
}

bool has_ancestor_at(const explain::ProvRegistry& registry, ProvId id, Stage stage,
                     std::uint32_t line, std::uint32_t col) {
  return std::ranges::any_of(registry.ancestors(id), [&](ProvId parent) {
    const auto& record = registry.at(parent);
    return record.stage == stage && record.range && record.range->begin.line == line &&
           record.range->begin.col == col;
  });
}

TEST_CASE("翻译溯源：四个 M0 样例每条四元式均可追到 Token，xref 引用已登记") {
  for (const auto& [name, script_text] :
       {std::pair{"arithmetic", k_arithmetic}, std::pair{"branch_loop", k_branch_loop},
        std::pair{"nested_call", k_nested_call}, std::pair{"fact_recursive", k_fact_recursive}}) {
    Scenario s;
    EventScript script(s.names, fixture(name, "prog.pl0"), script_text);
    script.replay(s.translator);
    auto result = s.translator.finish();
    CHECK(result.executable && result.module);
    if (!result.module) continue;

    const auto& registry = s.translator.registry();
    CHECK(registry.at(1).stage == Stage::Token);
    for (const auto& f : result.module->functions) {
      for (const auto& q : f.code) {
        const auto& record = registry.at(q.prov);
        CHECK(record.stage == Stage::Quad);
        CHECK(registry.at(record.parents.front()).stage == Stage::Parse);
        if (q.op == Q::Enter || q.op == Q::Ret) {
          CHECK_EQ(record.parents.size(), 2U);
          CHECK_EQ(record.parents.back(), result.module->symbols.at(f.proc).prov);
        }
        CHECK(std::ranges::any_of(registry.ancestors(q.prov), [&](ProvId id) {
          return registry.at(id).stage == Stage::Token;
        }));
        CHECK_EQ(s.translator.sources().at(q.prov).begin.offset, record.range.value().begin.offset);
      }
    }
    for (const auto& row : s.translator.symbols().xref()) {
      CHECK(registry.at(row.prov).stage == Stage::Symbol);
      for (const auto& ref : row.references) CHECK(registry.at(ref.prov).stage == Stage::Parse);
    }

    const auto& code = result.module->functions.front().code;
    if (std::string_view{name} == "arithmetic") {
      CHECK(code.at(2).op == Q::Mul);
      CHECK(code.at(3).op == Q::Add);
      const auto ancestors = registry.ancestors(code.at(3).prov);
      CHECK(std::ranges::binary_search(ancestors, code.at(2).prov));
      CHECK(has_ancestor_at(registry, code.at(3).prov, Stage::Token, 5, 11));  // +
      CHECK(has_ancestor_at(registry, code.at(3).prov, Stage::Token, 5, 9));   // x
      CHECK(has_ancestor_at(registry, code.at(3).prov, Stage::Token, 5, 17));  // 3
    } else if (std::string_view{name} == "fact_recursive") {
      const auto& comparison = code.at(2);
      CHECK(comparison.op == Q::JGt);
      CHECK_EQ(comparison.a1.value, 2);
      CHECK(comparison.a2.kind == O::Kind::Const);
      CHECK_EQ(comparison.a2.value, 10);
      const auto ancestors = registry.ancestors(comparison.prov);
      CHECK(std::ranges::binary_search(ancestors, result.module->symbols.at(1).prov));
      CHECK(has_ancestor_at(registry, comparison.prov, Stage::Token, 11, 10));  // max
    } else if (std::string_view{name} == "branch_loop") {
      std::size_t patches = 0;
      for (const auto& item : s.translator.ledger()) {
        if (item.op != PatchOp::Backpatch) continue;
        ++patches;
        const auto& record = registry.at(item.prov);
        CHECK(record.stage == Stage::Parse);
        CHECK(registry.at(record.parents.front()).stage == Stage::Parse);
        for (const auto& change : item.changes) {
          const auto producer = code.at(change.index).prov;
          CHECK(std::ranges::find(record.parents, producer) != record.parents.end());
        }
      }
      CHECK_EQ(patches, 5U);
    }
  }
}

TEST_CASE("翻译溯源：外部注册表的词和动作编号得到复用") {
  NameTable names;
  CollectedDiags diags;
  explain::ProvRegistry registry;
  EventScript script(names, fixture("arithmetic", "prog.pl0"), k_arithmetic);
  const auto original = script.seed_tokens(registry, 3);
  const auto event = registry.add(Stage::Parse, std::nullopt, original);
  script.seed_first_action(event);
  Translator translator(names, diags, registry);
  script.replay(translator);
  const auto result = translator.finish();
  CHECK(result.executable && result.module);
  if (!result.module) return;
  CHECK(&translator.registry() == &registry);
  CHECK_EQ(std::ranges::count(registry.records(), Stage::Token, &explain::ProvRecord::stage),
           static_cast<std::ptrdiff_t>(script.token_count()));
  const auto& decl = registry.at(result.module->symbols.front().prov);
  CHECK(decl.stage == Stage::Symbol);
  const auto& begin = registry.at(decl.parents.front());
  CHECK((begin.parents == std::vector<ProvId>{event, original.at(1)}));
  ProvId expected = 1;
  for (const auto& record : registry.records()) CHECK_EQ(record.id, expected++);
  for (const auto& [id, range] : translator.sources()) {
    const auto& record = registry.at(id);
    CHECK(record.stage == Stage::Quad);
    CHECK_EQ(range.begin.offset, record.range.value().begin.offset);
  }
}

TEST_CASE("翻译：中毒后异常运算符绝不抛异常，且保留后续 S07 与语义检查") {
  const auto events = R"(
+Prog program demo @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt var +VarItem x @declare_var
-VarItem +VarTail -VarTail -VarOpt +ProcOpt -ProcOpt @block_ready +Body begin +Statement if
+Condition +Exp +SignOpt -SignOpt +Term +Factor x @load_name -Factor +MulTail -MulTail -Term
@apply_sign +AddTail -AddTail -Exp +RelOp !2011 := -RelOp +Exp +SignOpt -SignOpt +Term +Factor 1
@load_integer -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @compare
-Condition then @if_then +Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor 1
@load_integer -Factor +MulTail +MulOp := -MulOp +Factor 2 @load_integer -Factor @multiplicative
+MulTail -MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @write -WriteItem +WriteTail
-WriteTail ) -Statement +ElseOpt -ElseOpt @if_end -Statement +StatementTail ; +Statement write (
+WriteItem +Exp +SignOpt -SignOpt +Term +Factor 1 @load_integer -Factor +MulTail +MulOp / -MulOp
+Factor 0 @load_integer -Factor @multiplicative +MulTail -MulTail -MulTail -Term @apply_sign
+AddTail -AddTail -Exp @write -WriteItem +WriteTail -WriteTail ) -Statement +StatementTail ;
+Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor missing @load_name -Factor
+MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @write -WriteItem +WriteTail -WriteTail
) -Statement +StatementTail -StatementTail -StatementTail -StatementTail end -Body -Block EOF
@program_end -Prog
)";
  Scenario s;
  EventScript script(
      s.names,
      "program demo; var x begin if x := 1 then write(1 := 2); write(1 / 0); write(missing) end",
      events);
  script.replay(s.translator);
  const auto result = s.translator.finish();
  CHECK(!result.executable);
  CHECK(!result.module);
  CHECK_EQ(s.diags.items.size(), 3U);
  if (s.diags.items.size() == 3) {
    CHECK_EQ(s.diags.items[0].code, diag_code::kExpectedRelation);
    CHECK_EQ(s.diags.items[1].code, diag_code::kKnownZeroDivisor);
    CHECK_EQ(s.diags.items[2].code, diag_code::kUndeclaredName);
  }
}

TEST_CASE("翻译：中毒时 Exit 多余或缺失均安全恢复并保持后续语义检查") {
  // 场景 1：多余 Exit（全栈无匹配）被忽略，后续语义检查正常。
  {
    Scenario s;
    EventScript script(s.names, "program demo; begin write(1 / ); write(missing); write(1 / 0) end",
                       k_recovery);
    auto& events = script.raw_events();
    const auto err_it = std::ranges::find_if(
        events, [](const Event& e) { return e.kind == EventKind::Error; });
    CHECK(err_it != events.end());
    if (err_it != events.end()) {
      events.insert(err_it + 1, Event{EventKind::Exit, static_cast<std::uint16_t>(N::ProcItem),
                                      nullptr, err_it->range});
    }
    script.replay(s.translator);
    CHECK(!s.translator.finish().executable);
    CHECK_EQ(s.diags.items.size(), 3U);
    if (s.diags.items.size() == 3) {
      CHECK_EQ(s.diags.items[0].code, diag_code::kExpectedExpression);
      CHECK_EQ(s.diags.items[1].code, diag_code::kUndeclaredName);
      CHECK_EQ(s.diags.items[2].code, diag_code::kKnownZeroDivisor);
    }
  }

  // 场景 2：过程内缺失 -Body 和 -Block，直接收到 -ProcItem 时向下匹配并正常关闭过程作用域。
  {
    const auto base = R"(
+Prog program demo @program_begin ; +Block +ConstOpt -ConstOpt +VarOpt -VarOpt +ProcOpt +ProcItem
procedure p @proc_begin ( +FormalOpt -FormalOpt ) ; +Block +ConstOpt -ConstOpt +VarOpt var +VarItem
local @declare_var -VarItem +VarTail -VarTail -VarOpt +ProcOpt -ProcOpt @block_ready +Body begin
+Statement !2010 -Statement +StatementTail -StatementTail end -Body -Block -ProcItem +ProcTail
-ProcTail -ProcOpt @block_ready +Body begin +Statement call p +ActualOpt -ActualOpt @call
-Statement +StatementTail ; +Statement write ( +WriteItem +Exp +SignOpt -SignOpt +Term +Factor
missing @load_name -Factor +MulTail -MulTail -Term @apply_sign +AddTail -AddTail -Exp @write
-WriteItem +WriteTail -WriteTail ) -Statement +StatementTail -StatementTail -StatementTail end
-Body -Block EOF @program_end -Prog
)";
    Scenario s;
    EventScript script(
        s.names, "program demo; procedure p(); var local begin end begin call p; write(missing) end",
        base);
    auto& events = script.raw_events();
    // 删掉过程 p 退出前的 -Body 与 -Block（只留 -ProcItem）。
    const auto proc_exit = std::ranges::find_if(events, [](const Event& e) {
      return e.kind == EventKind::Exit && e.id == static_cast<std::uint16_t>(N::ProcItem);
    });
    CHECK(proc_exit != events.end());
    if (proc_exit != events.end() && proc_exit - events.begin() >= 2) {
      events.erase(proc_exit - 2, proc_exit);
    }
    script.replay(s.translator);
    CHECK(!s.translator.finish().executable);
    // 过程作用域被正确关闭（报 local 未使用 E3008），主程序恢复正常（call p 成功且 missing 报 E3001）。
    CHECK_EQ(s.diags.items.size(), 3U);
    if (s.diags.items.size() == 3) {
      CHECK_EQ(s.diags.items[0].code, diag_code::kExpectedStatement);
      CHECK_EQ(s.diags.items[1].code, diag_code::kUnusedDeclaration);
      CHECK_EQ(s.diags.items[2].code, diag_code::kUndeclaredName);
    }
    CHECK_EQ(s.translator.symbols().symbol(1).use.calls, 1U);
  }
}

TEST_CASE("翻译溯源：外部编号阶段或区间不匹配时不误复用而是重新登记") {
  NameTable names;
  CollectedDiags diags;
  explain::ProvRegistry registry;
  EventScript script(names, fixture("arithmetic", "prog.pl0"), k_arithmetic);

  // 1) Token 携带非 Token 阶段编号 -> 不复用，重新登记。
  const auto bad_stage_prov = registry.add(Stage::Parse, script.token_at(0).range);
  script.token_at(0).prov = bad_stage_prov;

  // 2) Token 携带 Token 阶段但区间不一致的编号 -> 不复用，重新登记。
  SourceRange wrong_range = script.token_at(1).range;
  ++wrong_range.end.offset;
  const auto bad_range_prov = registry.add(Stage::Token, wrong_range);
  script.token_at(1).prov = bad_range_prov;

  // 3) Action 携带非 Parse 阶段编号 -> 不作为 Parse 动作的父节点复用。
  const auto non_parse_prov = registry.add(Stage::Token, script.token_at(2).range);
  script.seed_first_action(non_parse_prov);

  Translator translator(names, diags, registry);
  script.replay(translator);
  const auto result = translator.finish();
  CHECK(result.executable && result.module);
  if (!result.module) return;

  // 预置了 2 条 Token（1 条错区间 + 1 条供非 Parse 动作测试）全部未被复用，
  // 因此总 Token 记录数 = 预置 2 条 + 全量重新登记的 token_count()。
  CHECK_EQ(std::ranges::count(registry.records(), Stage::Token, &explain::ProvRecord::stage),
           static_cast<std::ptrdiff_t>(script.token_count() + 2));
  const auto& decl = registry.at(result.module->symbols.front().prov);
  const auto& begin_action = registry.at(decl.parents.front());
  CHECK(begin_action.stage == Stage::Parse);
  // 首条动作的父节点中不应混入非 Parse 阶段的 non_parse_prov，也不应混入错区间的 bad_range_prov。
  CHECK(std::ranges::find(begin_action.parents, non_parse_prov) == begin_action.parents.end());
  CHECK(std::ranges::find(begin_action.parents, bad_range_prov) == begin_action.parents.end());
  CHECK_EQ(begin_action.parents.size(), 1U);
  if (!begin_action.parents.empty()) {
    const auto& ident_tok = registry.at(begin_action.parents.front());
    CHECK(ident_tok.stage == Stage::Token);
    CHECK(ident_tok.range.has_value());
    if (ident_tok.range) CHECK_EQ(ident_tok.range->begin.offset, script.token_at(1).range.begin.offset);
  }
}

TEST_CASE("翻译溯源：中毒后仍登记单词与声明动作，停止登记四元式") {
  Scenario s;
  Diag error;
  error.code = diag_code::kInvalidCharacter;
  s.translator.diagnostics().report(std::move(error));
  const auto source = fixture("arithmetic", "prog.pl0");
  EventScript script(s.names, source, k_arithmetic);
  script.replay(s.translator);
  CHECK(!s.translator.finish().executable);
  const auto records = s.translator.registry().records();
  CHECK(std::ranges::any_of(records, [](const auto& r) { return r.stage == Stage::Token; }));
  CHECK(std::ranges::any_of(records, [](const auto& r) { return r.stage == Stage::Parse; }));
  CHECK(std::ranges::any_of(records, [](const auto& r) { return r.stage == Stage::Symbol; }));
  CHECK(std::ranges::none_of(records, [](const auto& r) { return r.stage == Stage::Quad; }));
}

}  // namespace
