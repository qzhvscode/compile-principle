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

}  // namespace

BottomUpTranslator::BottomUpTranslator(const NameTable& names) : symbols_(names, *this) {}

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
      case EventKind::Enter: frames_.push_back({static_cast<N>(event.id), stack_.size()}); break;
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
  stack_.push_back(Shifted{token, quad});
}

void BottomUpTranslator::begin_scope(bool program, const Token& token) {
  const auto id = program ? symbols_.begin_program(name_id(token), token.range)
                          : symbols_.begin_proc(name_id(token), token.range);
  if (id == kNoSym) throw std::logic_error("过程头未建立作用域");
  procedures_.push_back(id);
  builder_.begin_function(id, symbols_.symbol(id).level + 1);
}

void BottomUpTranslator::end_scope(bool program, const Attribute& block) {
  patch(block.nextlist, builder_.nextquad());
  builder_.emit(Q::Ret);
  builder_.end_function();
  procedures_.pop_back();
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

void BottomUpTranslator::patch(const PatchList& chain, std::uint32_t target) {
  if (!chain.sites().empty()) builder_.backpatch(chain, target);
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
      const auto& inherited = stack_.at(frames_.back().height - 1);
      const auto left = std::holds_alternative<Marker>(inherited)
                            ? std::get<Marker>(inherited).place
                            : std::get<Attribute>(inherited).place;
      mark.place = compute(operation(attr(0).op), left, attr(1).place);
      break;
    }
    default: break;
  }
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
      patch(condition.truelist, marker(3).quad);
      if (otherwise.first) {
        patch(condition.falselist, *otherwise.first);
        result.nextlist = builder_.merge(builder_.merge(then_branch.nextlist, otherwise.skip_else),
                                         otherwise.nextlist);
      } else {
        result.nextlist = builder_.merge(condition.falselist, then_branch.nextlist);
      }
      break;
    }
    case K::KwWhile: {
      const auto& condition = attr(2);
      patch(condition.truelist, marker(4).quad);
      // 先回填到回边，与自顶向下四元式一致。跳转串联交由后续优化。
      patch(attr(5).nextlist, builder_.nextquad());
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
      else if (rule == N::VarItem)
        symbols_.declare_var(name, token.range);
      else
        symbols_.declare_param(name, token.range);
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
        if (tail.first) patch(statement_result.nextlist, *tail.first);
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
        const auto odd = compute(Q::Odd, attr(1).place);
        result.falselist = pending(Q::Jz, odd);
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
      if (empty) {
        const auto& inherited = stack_.at(frames_.back().height - 1);
        result.place = std::holds_alternative<Marker>(inherited)
                           ? std::get<Marker>(inherited).place
                           : std::get<Attribute>(inherited).place;
      } else {
        result.place = attr(3).place;
      }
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
  stack_.resize(frame.height);
  stack_.push_back(std::move(value));
  frames_.pop_back();
  reductions_.push_back(std::move(step));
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
