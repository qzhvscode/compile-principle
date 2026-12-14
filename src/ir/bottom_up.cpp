#include "bottom_up.hpp"

#include <algorithm>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace pl0::ir {
namespace {

using N = NontermId;
using A = ActionId;
using K = TokenKind;
using Q = QOp;
using O = Operand;

Q operation(K token) {
  switch (token) {
    case K::Plus: return Q::Add;
    case K::Minus: return Q::Sub;
    case K::Star: return Q::Mul;
    case K::Slash: return Q::Div;
    case K::Eq: return Q::JEq;
    case K::Ne: return Q::JNe;
    case K::Lt: return Q::JLt;
    case K::Le: return Q::JLe;
    case K::Gt: return Q::JGt;
    case K::Ge: return Q::JGe;
    default: throw std::logic_error("归约缺少运算符");
  }
}

NameId name_id(const Token& token) {
  if (token.kind != K::Ident || token.value < 0 || token.value >= kNoName) {
    throw std::logic_error("归约需要标识符属性");
  }
  return static_cast<NameId>(token.value);
}

auto symbol_fields(const Symbol& s) {
  return std::tie(s.id, s.name_id, s.name, s.kind, s.scope, s.level, s.offset, s.value, s.entry,
                  s.frame_size, s.params, s.use.references, s.use.reads, s.use.calls,
                  s.use.assigned, s.decl.file, s.decl.begin.line, s.decl.begin.col,
                  s.decl.begin.offset, s.decl.end.line, s.decl.end.col, s.decl.end.offset,
                  s.array.element_size);
}

bool same_symbol(const Symbol& a, const Symbol& b) {
  return symbol_fields(a) == symbol_fields(b) &&
         std::ranges::equal(a.array.dimensions, b.array.dimensions,
                            [](const ArrayDimension& x, const ArrayDimension& y) {
                              return x.lower == y.lower && x.upper == y.upper;
                            });
}

bool same_operand(O a, O b) { return a.kind == b.kind && a.value == b.value; }

std::string place_text(Operand place) {
  const auto value = std::to_string(place.value);
  switch (place.kind) {
    case O::Kind::None: return "-";
    case O::Kind::Const: return value;
    case O::Kind::Sym: return "s" + value;
    case O::Kind::Temp: return "t" + value;
    case O::Kind::Label: return "L" + value;
    case O::Kind::QuadIndex: return "@" + value;
  }
  throw std::logic_error("未知属性操作数");
}

std::string sites_text(std::span<const std::uint32_t> sites) {
  std::string text = "[";
  for (std::size_t i = 0; i < sites.size(); ++i) {
    if (i != 0) text += ',';
    text += std::to_string(sites[i]);
  }
  return text + "]";
}

}  // namespace

BottomUpTranslator::BottomUpTranslator(const NameTable& names, explain::AttributeGraph* graph)
    : graph_(graph), symbols_(names, *this) {}

void BottomUpTranslator::reject(SourceRange range, std::string message) {
  if (violations_.empty()) violations_.push_back({sequence_, range, std::move(message)});
}

void BottomUpTranslator::report(Diag diag) {
  if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) {
    reject(diag.range, std::move(diag.message));
  }
}

void BottomUpTranslator::on_event(const Event& event) {
  if (!violations_.empty()) return;
  validator_.on_event(event);
  if (!validator_.violations().empty()) {
    violations_.push_back(validator_.violations().front());
    return;
  }
  try {
    switch (event.kind) {
      case EventKind::Enter:
        frames_.push_back({static_cast<N>(event.id), stack_.size(), 0});
        if (graph_) trace_enter();
        break;
      case EventKind::Token: shift(*event.token); break;
      case EventKind::Action: mark(static_cast<A>(event.id)); break;
      case EventKind::Exit: reduce(event); break;
      case EventKind::Error: reject(event.range, "错误事件使归约对拍中止"); break;
    }
  } catch (const std::logic_error& error) {
    reject(event.range, error.what());
  } catch (const std::bad_variant_access&) {
    reject(event.range, "归约属性类型与产生式右部不一致");
  }
  ++sequence_;
}

std::optional<Module> BottomUpTranslator::finish() {
  if (!violations_.empty()) return std::nullopt;
  if (!validator_.finish().empty()) {
    violations_ = validator_.violations();
    return std::nullopt;
  }
  try {
    if (!closed_ || !frames_.empty() || stack_.size() != 1 || !procedures_.empty()) {
      throw std::logic_error("归约尚未生成完整程序");
    }
    return builder_.finish_module(symbols_.symbols());
  } catch (const std::logic_error& error) {
    reject({}, error.what());
    return std::nullopt;
  }
}

std::span<BottomUpTranslator::Node> BottomUpTranslator::rhs() {
  return std::span<Node>(stack_).subspan(frames_.back().height);
}

const BottomUpTranslator::Shifted& BottomUpTranslator::shifted(std::size_t child) {
  return std::get<Shifted>(rhs()[child]);
}

BottomUpTranslator::Attribute& BottomUpTranslator::attr(std::size_t child) {
  return std::get<Attribute>(rhs()[child]);
}

const BottomUpTranslator::Marker& BottomUpTranslator::marker(std::size_t child) {
  return std::get<Marker>(rhs()[child]);
}

void BottomUpTranslator::shift(const Token& token) {
  std::optional<std::uint32_t> quad;
  if (token.kind == K::Semicolon && frames_.back().rule == N::StatementTail) {
    quad = builder_.nextquad();
  }
  Shifted item{token, quad};
  if (graph_) trace_shift(item);
  stack_.push_back(std::move(item));
}

void BottomUpTranslator::begin_scope(bool program, const Token& token) {
  const auto id = program ? symbols_.begin_program(name_id(token), token.range)
                          : symbols_.begin_proc(name_id(token), token.range);
  if (id == kNoSym) throw std::logic_error("过程头未建立作用域");
  procedures_.push_back(id);
  if (graph_) offsets_.emplace_back();
  builder_.begin_function(id, symbols_.symbol(id).level + 1);
}

void BottomUpTranslator::end_scope(bool program, const Attribute& block) {
  patch(block.nextlist, builder_.nextquad(), program ? 4 : 7, "nextlist");
  builder_.emit(Q::Ret);
  builder_.end_function();
  procedures_.pop_back();
  if (graph_) offsets_.pop_back();
  if (program) {
    symbols_.end_program();
    closed_ = true;
  } else {
    symbols_.end_proc();
  }
}

Operand BottomUpTranslator::compute(QOp op, Operand left, Operand right) {
  const auto place = builder_.newtemp();
  builder_.emit(op, left, right, place);
  return place;
}

PatchList BottomUpTranslator::pending(QOp op, Operand left, Operand right) {
  return builder_.makelist(builder_.emit(op, left, right));
}

void BottomUpTranslator::patch(const PatchList& chain, std::uint32_t target, std::size_t chain_child,
                               std::string_view name, std::optional<std::size_t> target_child,
                               std::string_view target_name) {
  if (chain.sites().empty()) return;
  builder_.backpatch(chain, target);
  if (graph_) trace_patch(builder_.ledger().back(), chain_child, name, target_child, target_name);
}

SymId BottomUpTranslator::bind(const Token& token, RefUse use) {
  const auto ref = symbols_.resolve(name_id(token), use, token.range);
  if (!ref) throw std::logic_error("归约无法绑定标识符");
  return ref.symbol;
}

void BottomUpTranslator::mark(ActionId action) {
  Marker mark{};
  mark.action = action;
  switch (action) {
    case A::ProgramBegin: begin_scope(true, shifted(1).token); break;
    case A::ProcBegin: begin_scope(false, shifted(1).token); break;
    case A::BlockReady:
      symbols_.block_ready();
      builder_.emit(Q::Enter, O::sym(procedures_.back()));
      break;
    case A::WhileHead:
    case A::WhileDo:
    case A::IfThen: mark.quad = builder_.nextquad(); break;
    case A::IfElse:
      mark.nextlist = pending(Q::Jmp);
      mark.quad = builder_.nextquad();
      break;
    case A::ApplySign:
      mark.place = attr(1).place;
      if (attr(0).op == K::Minus) mark.place = compute(Q::Neg, mark.place);
      break;
    case A::Additive:
    case A::Multiplicative: {
      // SLR 的 ε 标记可用 yacc $0 方式读取 RHS 下方的继承属性。
      // 在右递归尾部入栈前发射，保持左结合和源码发射顺序。
      mark.place = compute(operation(attr(0).op), inherited_place(), attr(1).place);
      break;
    }
    default: break;
  }
  if (graph_) trace_marker(mark);
  stack_.push_back(std::move(mark));
}

BottomUpTranslator::Attribute BottomUpTranslator::statement() {
  Attribute result;
  if (std::holds_alternative<Attribute>(rhs().front())) return std::move(attr(0));
  const auto& token = shifted(0).token;
  switch (token.kind) {
    case K::Ident: builder_.emit(Q::Assign, attr(2).place, {}, O::sym(bind(token, RefUse::Write))); break;
    case K::KwCall: {
      const auto& callee = shifted(1).token;
      const auto& args = attr(2).reversed_args;
      const auto ref = symbols_.resolve_call(name_id(callee), args.size(), callee.range);
      if (!ref) throw std::logic_error("归约无法绑定过程调用");
      for (auto it = args.rbegin(); it != args.rend(); ++it) builder_.emit(Q::Param, *it);
      builder_.emit(Q::Call, O::sym(ref.symbol), O::constant(static_cast<std::int64_t>(args.size())));
      break;
    }
    case K::KwIf: {
      const auto& condition = attr(1);
      const auto& then_branch = attr(4);
      const auto& otherwise = attr(5);
      patch(condition.truelist, marker(3).quad, 1, "truelist", 3);
      if (otherwise.first) {
        patch(condition.falselist, *otherwise.first, 1, "falselist", 5);
        result.nextlist = builder_.merge(builder_.merge(then_branch.nextlist, otherwise.skip_else),
                                         otherwise.nextlist);
      } else {
        result.nextlist = builder_.merge(condition.falselist, then_branch.nextlist);
      }
      break;
    }
    case K::KwWhile: {
      const auto& condition = attr(2);
      patch(condition.truelist, marker(4).quad, 2, "truelist", 4);
      // 先回填到回边，与自顶向下四元式一致。跳转串联交由后续优化。
      patch(attr(5).nextlist, builder_.nextquad(), 5, "nextlist");
      builder_.emit(Q::Jmp, {}, {}, O::quad_index(marker(1).quad));
      result.nextlist = condition.falselist;
      break;
    }
    default: break;
  }
  return result;
}

BottomUpTranslator::Attribute BottomUpTranslator::synthesize(NontermId rule) {
  Attribute result;
  const bool empty = rhs().empty();
  switch (rule) {
    case N::Prog: end_scope(true, attr(4)); break;
    case N::ProcItem: end_scope(false, attr(7)); break;
    case N::Block: return std::move(attr(4));
    case N::ConstItem:
    case N::VarItem:
    case N::FormalItem: {
      const auto& token = shifted(0).token;
      const auto name = name_id(token);
      if (rule == N::ConstItem)
        symbols_.declare_const(name, shifted(2).token.value, token.range);
      else {
        const auto id = rule == N::VarItem ? symbols_.declare_var(name, token.range)
                                         : symbols_.declare_param(name, token.range);
        if (graph_ && id != kNoSym) {
          auto& offset = offsets_.back();
          offset.next = symbols_.symbol(id).offset + 1;
          offset.previous = graph_->find(frames_.back().syntax, "offset");
        }
      }
      break;
    }
    case N::ReadItem:
      builder_.emit(Q::Read, {}, {}, O::sym(bind(shifted(0).token, RefUse::Write)));
      break;
    case N::WriteItem: builder_.emit(Q::Write, attr(0).place); break;
    case N::Statement: return statement();
    case N::Body:
    case N::StatementTail:
      if (!empty) {
        auto& tail = attr(2);
        auto& statement_result = attr(1);
        if (tail.first) patch(statement_result.nextlist, *tail.first, 1, "nextlist", 2, "first");
        result.nextlist = tail.first ? std::move(tail.nextlist) : std::move(statement_result.nextlist);
        if (rule == N::StatementTail) result.first = shifted(0).quad;
      }
      break;
    case N::ElseOpt:
      if (!empty) {
        result.first = marker(1).quad;
        result.skip_else = marker(1).nextlist;
        result.nextlist = std::move(attr(2).nextlist);
      }
      break;
    case N::Condition:
      if (std::holds_alternative<Shifted>(rhs().front())) {
        result.place = compute(Q::Odd, attr(1).place);
        result.falselist = pending(Q::Jz, result.place);
        result.truelist = pending(Q::Jmp);
      } else {
        result.truelist = pending(operation(attr(1).op), attr(0).place, attr(2).place);
        result.falselist = pending(Q::Jmp);
      }
      break;
    case N::SignOpt:
    case N::RelOp:
    case N::AddOp:
    case N::MulOp:
      if (!empty) result.op = shifted(0).token.kind;
      break;
    case N::Exp:
    case N::Term: result.place = attr(rhs().size() - 1).place; break;
    case N::AddTail:
    case N::MulTail:
      result.place = empty ? inherited_place() : attr(3).place;
      break;
    case N::Factor: {
      const auto& token = shifted(0).token;
      if (token.kind == K::Ident) {
        const auto id = bind(token, RefUse::Read);
        const auto& symbol = symbols_.symbol(id);
        result.place = symbol.kind == SymKind::Const ? O::constant(symbol.value) : O::sym(id);
      } else if (token.kind == K::Integer) {
        result.place = O::constant(token.value);
      } else {
        result.place = attr(1).place;
      }
      break;
    }
    case N::ActualItem: result.place = attr(0).place; break;
    case N::ActualOpt:
    case N::ActualTail:
      if (!empty) {
        result.reversed_args = std::move(attr(2).reversed_args);
        result.reversed_args.push_back(attr(1).place);
      }
      break;
    default: break;
  }
  return result;
}

void BottomUpTranslator::reduce(const Event& event) {
  const auto frame = frames_.back();
  Reduction step{frame.rule, stack_.size(), frame.height + 1, event.range, {}};
  for (const auto& node : rhs()) {
    if (const auto* mark = std::get_if<Marker>(&node)) step.actions.push_back(mark->action);
  }
  auto value = synthesize(frame.rule);
  if (graph_) {
    trace_reduce(value);
    trace_stack_.resize(frame.height);
    trace_stack_.push_back(frame.syntax);
  }
  stack_.resize(frame.height);
  stack_.push_back(std::move(value));
  frames_.pop_back();
  reductions_.push_back(std::move(step));
}

Operand BottomUpTranslator::inherited_place() const {
  const auto& value = stack_.at(frames_.back().height - 1);
  return std::holds_alternative<Marker>(value) ? std::get<Marker>(value).place
                                                : std::get<Attribute>(value).place;
}

std::optional<explain::AttrId> BottomUpTranslator::child_attribute(std::size_t child,
                                                                std::string_view name) const {
  return graph_->find(trace_stack_.at(frames_.back().height + child), name);
}

explain::AttrId BottomUpTranslator::trace_value(
    explain::SyntaxId node, std::string_view name, std::string value, std::string_view rule,
    std::initializer_list<std::optional<explain::AttrId>> inputs) {
  const auto id = graph_->add(node, name, std::move(value));
  for (auto input : inputs) {
    if (input) graph_->connect(*input, id, rule);
  }
  return id;
}

void BottomUpTranslator::trace_enter() {
  auto& frame = frames_.back();
  frame.syntax = next_syntax_++;
  if (frame.rule == N::AddTail || frame.rule == N::MulTail) {
    trace_value(frame.syntax, "inh", place_text(inherited_place()), "inh := $0.place",
                {graph_->find(trace_stack_.back(), "place")});
  }
  if (frame.rule == N::VarItem || frame.rule == N::VarTail || frame.rule == N::FormalItem ||
      frame.rule == N::FormalTail) {
    const auto& cursor = offsets_.back();
    const bool item = frame.rule == N::VarItem || frame.rule == N::FormalItem;
    const auto parent = item ? graph_->find(frames_[frames_.size() - 2].syntax, "offset")
                             : std::nullopt;
    trace_value(frame.syntax, "offset", std::to_string(cursor.next),
                parent ? "offset := parent.offset" : "offset := previous.offset + 1",
                {parent ? parent : cursor.previous});
  }
}

void BottomUpTranslator::trace_shift(const Shifted& item) {
  const auto node = next_syntax_++;
  trace_stack_.push_back(node);
  const auto rule = frames_.back().rule;
  if (item.quad) {
    trace_value(node, "M.quad", std::to_string(*item.quad));
  } else if (rule == N::SignOpt || rule == N::RelOp || rule == N::AddOp || rule == N::MulOp) {
    trace_value(node, "op", item.token.lexeme);
  } else if (item.token.kind == K::Ident || item.token.kind == K::Integer) {
    trace_value(node, "lexeme", item.token.lexeme);
  }
}

void BottomUpTranslator::trace_marker(const Marker& item) {
  const auto node = next_syntax_++;
  switch (item.action) {
    case A::IfElse:
      trace_value(node, "N.nextlist", sites_text(item.nextlist.sites()));
      [[fallthrough]];
    case A::IfThen:
    case A::WhileHead:
    case A::WhileDo:
      trace_value(node, "M.quad", std::to_string(item.quad));
      break;
    case A::ApplySign:
      trace_value(node, "place", place_text(item.place), "ApplySign.place := sign(Term.place)",
                  {child_attribute(0, "op"), child_attribute(1, "place")});
      break;
    case A::Additive:
    case A::Multiplicative:
      trace_value(node, "place", place_text(item.place),
                  item.action == A::Additive ? "Additive.place := op(inh, Term.place)"
                                             : "Multiplicative.place := op(inh, Factor.place)",
                  {graph_->find(frames_.back().syntax, "inh"), child_attribute(0, "op"),
                   child_attribute(1, "place")});
      break;
    default: break;
  }
  trace_stack_.push_back(node);
}

void BottomUpTranslator::trace_reduce(const Attribute& value) {
  const auto frame = frames_.back();
  const auto node = frame.syntax;
  const bool empty = rhs().empty();
  const auto place = [&](std::string_view rule,
                         std::initializer_list<std::optional<explain::AttrId>> inputs) {
    return trace_value(node, "place", place_text(value.place), rule, inputs);
  };
  const auto nextlist = [&](std::string_view rule,
                            std::initializer_list<std::optional<explain::AttrId>> inputs) {
    trace_value(node, "nextlist", sites_text(value.nextlist.sites()), rule, inputs);
  };
  switch (frame.rule) {
    case N::Exp: place("Exp.place := AddTail.place", {child_attribute(3, "place")}); break;
    case N::Term: place("Term.place := MulTail.place", {child_attribute(1, "place")}); break;
    case N::Factor:
      if (shifted(0).token.kind == K::LParen)
        place("Factor.place := Exp.place", {child_attribute(1, "place")});
      else if (shifted(0).token.kind == K::Ident)
        place("Factor.place := resolve(token.lexeme)", {child_attribute(0, "lexeme")});
      else
        place("Factor.place := integer(token.lexeme)", {child_attribute(0, "lexeme")});
      break;
    case N::AddTail:
    case N::MulTail:
      if (empty)
        place("place := inh", {graph_->find(node, "inh")});
      else
        place("place := Tail1.place", {child_attribute(3, "place")});
      break;
    case N::ActualItem: place("ActualItem.place := Exp.place", {child_attribute(0, "place")}); break;
    case N::SignOpt:
    case N::RelOp:
    case N::AddOp:
    case N::MulOp:
      if (!empty) trace_value(node, "op", shifted(0).token.lexeme, "op := token.op",
                              {child_attribute(0, "op")});
      break;
    case N::Condition:
      if (value.place.kind != O::Kind::None) {
        const auto odd = place("Condition.place := odd(Exp.place)", {child_attribute(1, "place")});
        const auto on_false = trace_value(node, "falselist", sites_text(value.falselist.sites()),
                                          "Condition.falselist := makelist(jf place)", {odd});
        trace_value(node, "truelist", sites_text(value.truelist.sites()),
                    "Condition.truelist := makelist(j)", {on_false});
      } else {
        const auto on_true = trace_value(node, "truelist", sites_text(value.truelist.sites()),
                                         "Condition.truelist := makelist(Exp1 op Exp2)",
                                         {child_attribute(0, "place"), child_attribute(1, "op"),
                                          child_attribute(2, "place")});
        trace_value(node, "falselist", sites_text(value.falselist.sites()),
                    "Condition.falselist := makelist(j)", {on_true});
      }
      break;
    case N::ElseOpt:
      if (!empty) {
        trace_value(node, "N.nextlist", sites_text(value.skip_else.sites()),
                    "ElseOpt.N.nextlist := N.nextlist", {child_attribute(1, "N.nextlist")});
        trace_value(node, "M.quad", std::to_string(*value.first),
                    "ElseOpt.M.quad := M.quad", {child_attribute(1, "M.quad")});
        nextlist("ElseOpt.nextlist := S2.nextlist", {child_attribute(2, "nextlist")});
      }
      break;
    case N::Statement:
      if (std::holds_alternative<Attribute>(rhs().front())) {
        nextlist("S.nextlist := Body.nextlist", {child_attribute(0, "nextlist")});
      } else if (shifted(0).token.kind == K::KwIf) {
        if (attr(5).first)
          nextlist("S.nextlist := merge(S1.nextlist, N.nextlist, S2.nextlist)",
                   {child_attribute(4, "nextlist"), child_attribute(5, "N.nextlist"),
                    child_attribute(5, "nextlist")});
        else
          nextlist("S.nextlist := merge(C.falselist, S1.nextlist)",
                   {child_attribute(1, "falselist"), child_attribute(4, "nextlist")});
      } else if (shifted(0).token.kind == K::KwWhile) {
        nextlist("S.nextlist := C.falselist", {child_attribute(2, "falselist")});
      } else {
        nextlist({}, {});
      }
      break;
    case N::StatementTail:
      if (value.first)
        trace_value(node, "first", std::to_string(*value.first), "Tail.first := M.quad",
                    {child_attribute(0, "M.quad")});
      [[fallthrough]];
    case N::Body:
      if (empty)
        nextlist({}, {});
      else if (attr(2).first)
        nextlist("nextlist := Tail.nextlist", {child_attribute(2, "nextlist")});
      else
        nextlist("nextlist := S.nextlist", {child_attribute(1, "nextlist")});
      break;
    case N::Block: nextlist("Block.nextlist := Body.nextlist", {child_attribute(4, "nextlist")}); break;
    default: break;
  }
}

void BottomUpTranslator::trace_patch(const PatchEntry& entry, std::size_t chain_child,
                                     std::string_view name, std::optional<std::size_t> target_child,
                                     std::string_view target_name) {
  const auto node = frames_.back().syntax;
  const auto target = entry.target.value();
  const auto chain = child_attribute(chain_child, name);
  const auto marker_id = target_child ? child_attribute(*target_child, target_name) : std::nullopt;
  const auto from = marker_id ? *marker_id : trace_value(node, "M.quad", std::to_string(target));
  const auto to = trace_value(node, "patched." + std::string(name),
                              sites_text(entry.sites) + " -> @" + std::to_string(target),
                              "patched chain := previous chain", {chain});
  graph_->connect(from, to, "backpatch(" + std::string(name) + ", " +
                                std::string(target_name) + ")",
                  explain::BackpatchLink{entry.seq, entry.proc, target, entry.sites});
}

std::optional<IrDifference> first_ir_difference(const Module& left, const Module& right) {
  for (std::size_t i = 0; i < std::min(left.symbols.size(), right.symbols.size()); ++i) {
    const auto& a = left.symbols[i];
    if (!same_symbol(a, right.symbols[i])) {
      return IrDifference{"符号 s" + std::to_string(a.id) + " (" + a.name + ") 属性不同", a.decl};
    }
  }
  if (left.symbols.size() != right.symbols.size()) {
    return IrDifference{"符号表条数不同，首个缺失位置 " +
                        std::to_string(std::min(left.symbols.size(), right.symbols.size()))};
  }
  for (std::size_t i = 0; i < std::min(left.functions.size(), right.functions.size()); ++i) {
    const auto& a = left.functions[i];
    const auto& b = right.functions[i];
    const auto proc = "proc " + std::to_string(a.proc);
    if (a.proc != b.proc || a.level != b.level) return IrDifference{proc + " 的编号或层数不同"};
    for (std::size_t q = 0; q < std::min(a.code.size(), b.code.size()); ++q) {
      const auto& x = a.code[q];
      const auto& y = b.code[q];
      if (x.op != y.op || !same_operand(x.a1, y.a1) || !same_operand(x.a2, y.a2) ||
          !same_operand(x.res, y.res)) {
        return IrDifference{proc + " 四元式 " + std::to_string(q) + " 不同", {}, x.prov};
      }
    }
    if (a.code.size() != b.code.size()) {
      const auto q = std::min(a.code.size(), b.code.size());
      return IrDifference{proc + " 四元式 " + std::to_string(q) + " 缺失", {},
                          q < a.code.size() ? a.code[q].prov : kNoProv};
    }
  }
  if (left.functions.size() != right.functions.size()) {
    const auto i = std::min(left.functions.size(), right.functions.size());
    const auto& longer = left.functions.size() > i ? left.functions : right.functions;
    return IrDifference{"proc " + std::to_string(longer[i].proc) + " 缺失"};
  }
  return std::nullopt;
}

bool same_ir(const Module& left, const Module& right) {
  return !first_ir_difference(left, right);
}

}  // namespace pl0::ir
