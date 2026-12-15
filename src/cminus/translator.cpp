#include "translator.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace pl0::cminus {
namespace {

using N = CmNontermId;
using A = CmActionId;
using K = TokenKind;
using O = Operand;

bool produces_value(N rule) noexcept {
  return rule == N::Expression || rule == N::SimpleExpression || rule == N::AdditiveExpression ||
         rule == N::Term || rule == N::Factor || rule == N::FactorTail;
}

bool operator_rule(N rule) noexcept {
  return rule == N::RelOp || rule == N::AddOp || rule == N::MulOp;
}

bool same_pos(SourcePos a, SourcePos b) noexcept {
  return a.line == b.line && a.col == b.col && a.offset == b.offset;
}

bool same_range(SourceRange a, SourceRange b) noexcept {
  return a.file == b.file && same_pos(a.begin, b.begin) && same_pos(a.end, b.end);
}

NameId to_name_id(std::int64_t value, bool poisoned) {
  if (value < 0 || value >= static_cast<std::int64_t>(kNoName)) {
    if (poisoned) return kNoName;
    throw std::logic_error("标识符属性不是有效名字编号");
  }
  return static_cast<NameId>(value);
}

TypeKind token_to_type(TokenKind kind) noexcept {
  if (kind == K::KwInt) return TypeKind::Int;
  if (kind == K::KwVoid) return TypeKind::Void;
  return TypeKind::Error;
}

std::optional<QOp> token_to_qop(TokenKind kind) noexcept {
  switch (kind) {
    case K::Plus: return QOp::Add;
    case K::Minus: return QOp::Sub;
    case K::Star: return QOp::Mul;
    case K::Slash: return QOp::Div;
    case K::Eq: return QOp::JEq;
    case K::Ne: return QOp::JNe;
    case K::Lt: return QOp::JLt;
    case K::Le: return QOp::JLe;
    case K::Gt: return QOp::JGt;
    case K::Ge: return QOp::JGe;
    default: return std::nullopt;
  }
}

std::int32_t wrap32(std::int64_t v) noexcept {
  return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(v)));
}

std::optional<std::int64_t> fold_const(QOp op, std::int64_t lhs, std::int64_t rhs) noexcept {
  switch (op) {
    case QOp::Add: return wrap32(lhs + rhs);
    case QOp::Sub: return wrap32(lhs - rhs);
    case QOp::Mul: return wrap32(lhs * rhs);
    case QOp::Div:
      if (rhs == 0) return std::nullopt;
      return wrap32(lhs / rhs);
    default: return std::nullopt;
  }
}

std::optional<std::int64_t> fold_compare(QOp op, std::int64_t lhs, std::int64_t rhs) noexcept {
  switch (op) {
    case QOp::JEq: return lhs == rhs ? 1 : 0;
    case QOp::JNe: return lhs != rhs ? 1 : 0;
    case QOp::JLt: return lhs < rhs ? 1 : 0;
    case QOp::JLe: return lhs <= rhs ? 1 : 0;
    case QOp::JGt: return lhs > rhs ? 1 : 0;
    case QOp::JGe: return lhs >= rhs ? 1 : 0;
    default: return std::nullopt;
  }
}

}  // namespace

CMinusTranslator::CMinusTranslator(const NameTable& names, DiagSink& sink)
    : owned_registry_(std::in_place),
      registry_(*owned_registry_),
      diagnostics_(*this, sink),
      sema_(names, diagnostics_) {}

CMinusTranslator::CMinusTranslator(const NameTable& names, DiagSink& sink,
                                   explain::ProvRegistry& registry)
    : registry_(registry), diagnostics_(*this, sink), sema_(names, diagnostics_) {}

void CMinusTranslator::Diagnostics::report(Diag diag) {
  if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) {
    owner_.poison();
  }
  sink_.report(std::move(diag));
}

void CMinusTranslator::poison() {
  if (!poisoned_) {
    poisoned_ = true;
    controls_.clear();
  }
}

void CMinusTranslator::on_event(const Event& event) {
  switch (event.kind) {
    case EventKind::Enter: enter(static_cast<N>(event.id), event.range); break;
    case EventKind::Exit: leave(static_cast<N>(event.id), event.range); break;
    case EventKind::Token:
      if (event.token) {
        accept_token(*event.token);
      } else if (!poisoned_) {
        throw std::logic_error("Token 事件缺少单词");
      }
      break;
    case EventKind::Action: act(static_cast<A>(event.id), event.range, event.prov); break;
    case EventKind::Error:
      poison();
      if (!frames_.empty()) frames_.back().damaged = true;
      break;
  }
}

CMinusTranslation CMinusTranslator::finish() const {
  if (poisoned_ || !program_finished_ || !finished_module_) {
    return {false, std::nullopt};
  }
  return {true, finished_module_};
}

void CMinusTranslator::enter(N rule, SourceRange range) {
  (void)range;
  frames_.push_back(Frame{rule, values_.size(), {}, {}, {}, {}, {}});
}

void CMinusTranslator::leave(N rule, SourceRange range) {
  if (!frames_.empty() && frames_.back().rule == rule) {
    pop_frame(range);
    return;
  }
  if (!poisoned_) throw std::logic_error("C− 解析产生式进出事件不匹配");

  std::optional<std::size_t> match;
  for (std::size_t i = frames_.size(); i > 0; --i) {
    if (frames_[i - 1].rule == rule) {
      match = i - 1;
      break;
    }
  }
  if (!match) return;
  while (frames_.size() > *match) pop_frame(range);
}

void CMinusTranslator::pop_frame(SourceRange range) {
  auto frame = std::move(frames_.back());
  const std::size_t frame_idx = frames_.size() - 1;
  frames_.pop_back();

  if (frame.pushed_block) {
    sema_.leave_block(true);
  }
  if (frame.opened_function) {
    sema_.end_function();
    active_fn_.reset();
  }
  remove_control(frame_idx);

  const std::size_t expected = frame.value_base + (produces_value(frame.rule) ? 1U : 0U);
  if (!poisoned_) {
    if (values_.size() != expected) {
      throw std::logic_error("C− 翻译产生式退出时值栈未平衡");
    }
  } else {
    if (frame.damaged && produces_value(frame.rule) && values_.size() > frame.value_base) {
      values_.resize(frame.value_base);
    }
    while (values_.size() < expected) values_.push_back(ExprVal{});
    if (values_.size() > expected) values_.resize(expected);
  }

  if (frames_.empty()) return;
  auto& parent = frames_.back();

  // 将子产生式的类型词、运算符与结构化返回信息回传父帧。
  if (frame.rule == N::TypeSpec && frame.type_tok) {
    parent.type_tok = frame.type_tok;
  }
  if (operator_rule(frame.rule) && frame.op_tok) {
    parent.op_tok = frame.op_tok;
    // 刚读完二元运算符（+、-、*、/、RelOp），立即物化左侧操作数以保证从左到右求值顺序。
    if (!poisoned_ && !values_.empty()) {
      materialize_top_if_needed(range);
    }
  }

  // 结构化返回属性沿语句树向上归约（供 int 函数末尾缺少 return 的近似检查）。
  switch (frame.rule) {
    case N::ReturnStmt:
    case N::CompoundStmt:
      if (parent.rule == N::Statement) {
        parent.guaranteed_return = frame.guaranteed_return;
      } else if (parent.rule == N::DeclTail) {
        parent.body_returns = frame.guaranteed_return;
      }
      break;
    case N::SelectionStmt:
      if (parent.rule == N::Statement) {
        parent.guaranteed_return = frame.guaranteed_return;
      }
      break;
    case N::Statement:
      if (parent.rule == N::StatementList) {
        parent.guaranteed_return = parent.guaranteed_return || frame.guaranteed_return;
      } else if (parent.rule == N::SelectionStmt) {
        parent.then_returns = frame.guaranteed_return;
      } else if (parent.rule == N::ElseOpt) {
        parent.else_returns = frame.guaranteed_return;
      }
      break;
    case N::ElseOpt:
      if (parent.rule == N::SelectionStmt) {
        parent.guaranteed_return = parent.then_returns && frame.has_else && frame.else_returns;
      }
      break;
    case N::StatementList:
      if (parent.rule == N::StatementList) {
        parent.guaranteed_return = parent.guaranteed_return || frame.guaranteed_return;
      } else if (parent.rule == N::CompoundStmt) {
        parent.guaranteed_return = frame.guaranteed_return;
      }
      break;
    default: break;
  }

  if (frame.damaged) {
    parent.damaged = true;
    if (frame.rule == N::Args || frame.rule == N::ArgList || frame.rule == N::Arg) {
      parent.damaged_args = true;
    }
  }
}

void CMinusTranslator::accept_token(const Token& token) {
  bool reusable = false;
  if (registry_.contains(token.prov)) {
    const auto& existing = registry_.at(token.prov);
    reusable = existing.stage == Stage::Token && existing.range &&
               same_range(*existing.range, token.range);
  }
  const auto prov = reusable ? token.prov : registry_.add(Stage::Token, token.range);
  token_provs_.push_back(prov);

  if (frames_.empty()) {
    if (poisoned_) return;
    throw std::logic_error("Token 事件不在产生式内");
  }
  auto& frame = frames_.back();
  const Leaf leaf{token.kind, token.value, token.range, prov};
  if (token.kind == K::Ident) {
    frame.ident = leaf;
  } else if (token.kind == K::Integer) {
    frame.integer = leaf;
  } else if (token.kind == K::KwInt || token.kind == K::KwVoid) {
    frame.type_tok = leaf;
  } else if (operator_rule(frame.rule)) {
    frame.op_tok = leaf;
  } else if (token.kind == K::KwElse && frame.rule == N::ElseOpt) {
    frame.has_else = true;
  }
}

void CMinusTranslator::act(A id, SourceRange anchor, ProvId event_prov) {
  const auto action_prov = record_action(anchor, event_prov);
  switch (id) {
    case A::ProgramBegin: act_program_begin(anchor, action_prov); break;
    case A::ProgramEnd: act_program_end(anchor, action_prov); break;
    case A::FunBegin: act_fun_begin(anchor, action_prov); break;
    case A::Param: act_param(false, anchor, action_prov); break;
    case A::ParamArray: act_param(true, anchor, action_prov); break;
    case A::FunBody: act_fun_body(anchor, action_prov); break;
    case A::FunEnd: act_fun_end(anchor, action_prov); break;
    case A::VarDecl: act_var_decl(false, anchor, action_prov); break;
    case A::ArrayDecl: act_var_decl(true, anchor, action_prov); break;
    case A::BlockBegin: act_block_begin(); break;
    case A::BlockEnd: act_block_end(); break;
    case A::IfThen: act_if_then(anchor, action_prov); break;
    case A::IfElse: act_if_else(anchor, action_prov); break;
    case A::IfEnd: act_if_end(anchor, action_prov); break;
    case A::WhileHead: act_while_head(); break;
    case A::WhileDo: act_while_do(anchor, action_prov); break;
    case A::WhileEnd: act_while_end(anchor, action_prov); break;
    case A::ReturnVoid: act_return(false, anchor, action_prov); break;
    case A::ReturnValue: act_return(true, anchor, action_prov); break;
    case A::ExprStmt: act_expr_stmt(); break;
    case A::Assign: act_assign(anchor, action_prov); break;
    case A::LoadVar: act_load_var(anchor); break;
    case A::LoadElem: act_load_elem(anchor, action_prov); break;
    case A::Call: act_call(anchor, action_prov); break;
    case A::Argument: act_argument(anchor, action_prov); break;
    case A::LoadNum: act_load_num(anchor); break;
    case A::Additive: act_binary(false, anchor, action_prov); break;
    case A::Multiplicative: act_binary(true, anchor, action_prov); break;
    case A::Compare: act_compare(anchor, action_prov); break;
    case A::Count_:
      if (!poisoned_) throw std::logic_error("无效 C− 动作编号");
      break;
  }
}

void CMinusTranslator::act_program_begin(SourceRange anchor, ProvId action_prov) {
  if (program_started_) {
    if (poisoned_) return;
    throw std::logic_error("重复进入 C− 程序起点");
  }
  program_started_ = true;
  const auto prov = record(Stage::Symbol, anchor, {action_prov});
  const auto root = sema_.begin_program(anchor, prov);
  if (!poisoned_) {
    builder_.begin_function(root, 0);
    root_ir_open_ = true;
  }
}

void CMinusTranslator::act_program_end(SourceRange anchor, ProvId action_prov) {
  const auto main_sym = sema_.finish_program(anchor);
  program_finished_ = true;
  if (poisoned_ || main_sym == kNoSym || !root_ir_open_) return;

  // 合成主程序函数（proc 0, level 0）：Enter -> Call main 0 -> Ret。
  const auto root_prov = sema_.symbol(0).prov;
  const auto main_prov = sema_.symbol(main_sym).prov;
  emit(anchor, QOp::Enter, O::sym(0), O::none(), O::none(), {action_prov, root_prov});
  emit(anchor, QOp::Call, O::sym(main_sym), O::constant(0), O::none(), {action_prov, main_prov});
  emit(anchor, QOp::Ret, O::none(), O::none(), O::none(), {action_prov, root_prov});
  builder_.end_function();
  root_ir_open_ = false;
  finished_module_ = builder_.finish_module(sema_.symbols());
}

void CMinusTranslator::act_var_decl(bool is_array, SourceRange anchor, ProvId action_prov) {
  const auto ident = find_ident_in({N::LocalDeclaration, N::Declaration});
  const auto type_leaf = find_type_in({N::LocalDeclaration, N::Declaration});
  if (!ident || !type_leaf) {
    if (!poisoned_) throw std::logic_error("变量或数组声明缺少类型或标识符");
    return;
  }
  const auto name = to_name_id(ident->value, poisoned_);
  const auto type = token_to_type(type_leaf->kind);
  const auto prov = record(Stage::Symbol, ident->range, {action_prov, ident->prov});
  if (is_array) {
    const auto& frame = frames_.back();
    if (!frame.integer) {
      if (!poisoned_) throw std::logic_error("数组声明缺少长度字面量");
      return;
    }
    sema_.declare_array(name, type, frame.integer->value, ident->range, prov);
  } else {
    sema_.declare_var(name, type, ident->range, prov);
  }
  (void)anchor;
}

void CMinusTranslator::act_fun_begin(SourceRange anchor, ProvId action_prov) {
  const auto ident = find_ident_in({N::Declaration});
  const auto type_leaf = find_type_in({N::Declaration});
  if (!ident || !type_leaf) {
    if (!poisoned_) throw std::logic_error("函数声明缺少返回类型或函数名");
    return;
  }
  const auto name = to_name_id(ident->value, poisoned_);
  const auto ret_type = token_to_type(type_leaf->kind);
  const auto prov = record(Stage::Symbol, ident->range, {action_prov, ident->prov});
  const auto sym = sema_.begin_function(name, ret_type, ident->range, prov);
  frames_.back().opened_function = true;

  const auto owner = sema_.current_function();
  ActiveIrFunction fn{owner, ident->range, {}, false};
  if (!poisoned_ && sym != kNoSym) {
    builder_.begin_function(sym, 1);
    fn.ir_open = true;
  }
  active_fn_ = std::move(fn);
  (void)anchor;
}

void CMinusTranslator::act_param(bool is_array, SourceRange anchor, ProvId action_prov) {
  const auto ident = find_ident_in({N::Param, N::VoidTail, N::Params});
  const auto type_leaf = find_type_in({N::Param, N::Params});
  if (!ident || !type_leaf) {
    if (!poisoned_) throw std::logic_error("形参声明缺少类型或标识符");
    return;
  }
  const auto name = to_name_id(ident->value, poisoned_);
  const auto type = token_to_type(type_leaf->kind);
  const auto prov = record(Stage::Symbol, ident->range, {action_prov, ident->prov});
  sema_.declare_param(name, type, is_array, ident->range, prov);
  (void)anchor;
}

void CMinusTranslator::act_fun_body(SourceRange anchor, ProvId action_prov) {
  if (!active_fn_ || !active_fn_->ir_open || poisoned_) return;
  const auto sym = active_fn_->symbol;
  emit(anchor, QOp::Enter, O::sym(sym), O::none(), O::none(),
       {action_prov, sema_.symbol(sym).prov});
}

void CMinusTranslator::act_fun_end(SourceRange anchor, ProvId action_prov) {
  auto& decl_tail = frames_.back();
  if (active_fn_) {
    // 对 int 函数做结构化返回近似检查（精确数据流分析版本待后续替换）。
    if (sema_.current_return_type() == TypeKind::Int && !decl_tail.body_returns &&
        !decl_tail.damaged) {
      const auto& fn_sym = sema_.symbol(active_fn_->symbol);
      sema_.report(diag_code::kInvalidReturn, Severity::Warning, active_fn_->decl_range,
                   "int 函数“" + fn_sym.name + "”末尾可能缺少 return 语句（结构化近似检查）");
    }
    if (!poisoned_ && active_fn_->ir_open) {
      backpatch_here(active_fn_->return_exits, anchor, action_prov);
      emit(anchor, QOp::Ret, O::none(), O::none(), O::none(),
           {action_prov, sema_.symbol(active_fn_->symbol).prov});
      builder_.end_function();
    }
    active_fn_.reset();
  }
  if (decl_tail.opened_function) {
    sema_.end_function();
    decl_tail.opened_function = false;
  }
}

void CMinusTranslator::act_block_begin() {
  frames_.back().pushed_block = sema_.enter_block();
}

void CMinusTranslator::act_block_end() {
  auto& frame = frames_.back();
  sema_.leave_block(frame.pushed_block);
  frame.pushed_block = false;
}

void CMinusTranslator::act_load_num(SourceRange anchor) {
  const auto& frame = frames_.back();
  if (!frame.integer) {
    if (!poisoned_) throw std::logic_error("数字因子缺少整数字面量");
    values_.push_back(ExprVal{});
    return;
  }
  ExprVal val;
  val.kind = PlaceKind::RValue;
  val.type = TypeKind::Int;
  val.operand = O::constant(frame.integer->value);
  val.const_val = frame.integer->value;
  val.origins = {frame.integer->prov, kNoProv};
  val.range = frame.integer->range;
  values_.push_back(std::move(val));
  (void)anchor;
}

void CMinusTranslator::act_load_var(SourceRange anchor) {
  const auto ident = find_ident_in({N::Factor});
  if (!ident) {
    if (!poisoned_) throw std::logic_error("变量引用缺少标识符");
    values_.push_back(ExprVal{});
    return;
  }
  const auto name = to_name_id(ident->value, poisoned_);
  const auto found = sema_.lookup(name, ident->range);
  if (!found.found()) {
    values_.push_back(ExprVal{});
    return;
  }

  ExprVal val;
  val.range = ident->range;
  if (found.builtin != BuiltinKind::None) {
    val.kind = PlaceKind::FuncRef;
    val.type = TypeKind::Error;
    val.builtin = found.builtin;
    val.origins = {ident->prov, kNoProv};
    values_.push_back(std::move(val));
    return;
  }

  const auto& sym = sema_.symbol(found.sym);
  val.sym = found.sym;
  val.origins = {ident->prov, sym.prov};
  switch (sym.kind) {
    case SymKind::Var:
    case SymKind::Param:
      val.kind = PlaceKind::ScalarSym;
      val.type = TypeKind::Int;
      val.operand = O::sym(found.sym);
      break;
    case SymKind::Array:
    case SymKind::RefParam:
      val.kind = PlaceKind::ArrayBase;
      val.type = TypeKind::IntArray;
      val.operand = O::sym(found.sym);
      break;
    case SymKind::Func:
    case SymKind::Proc:
      val.kind = PlaceKind::FuncRef;
      val.type = TypeKind::Error;
      break;
    case SymKind::Const:
      val.kind = PlaceKind::RValue;
      val.type = TypeKind::Int;
      val.operand = O::constant(sym.value);
      val.const_val = sym.value;
      break;
  }
  values_.push_back(std::move(val));
  (void)anchor;
}

void CMinusTranslator::act_load_elem(SourceRange anchor, ProvId action_prov) {
  auto idx_raw = pop_value();
  auto idx = materialize_int(std::move(idx_raw), anchor, action_prov);

  const auto ident = find_ident_in({N::Factor});
  if (!ident) {
    if (!poisoned_) throw std::logic_error("数组元素访问缺少标识符");
    values_.push_back(ExprVal{});
    return;
  }
  const auto name = to_name_id(ident->value, poisoned_);
  const auto found = sema_.lookup(name, ident->range);
  if (!found.found()) {
    values_.push_back(ExprVal{});
    return;
  }
  if (found.builtin != BuiltinKind::None) {
    sema_.report(diag_code::kInvalidArrayOrType, Severity::Error, ident->range,
                 "不能对内置函数“" + std::string(sema_.spelling(name)) + "”进行数组下标访问");
    values_.push_back(ExprVal{});
    return;
  }

  const auto& sym = sema_.symbol(found.sym);
  if (sym.kind != SymKind::Array && sym.kind != SymKind::RefParam) {
    sema_.report(diag_code::kInvalidArrayOrType, Severity::Error, ident->range,
                 "符号“" + sym.name + "”不是数组，不能使用下标访问");
    values_.push_back(ExprVal{});
    return;
  }

  // 对已知长度的局部/全局数组执行编译期常量下标越界检查（E3010）；负数下标也直接拒绝。
  if (idx.const_val) {
    if (sym.kind == SymKind::Array && !sym.array.dimensions.empty()) {
      const auto& dim = sym.array.dimensions.front();
      if (*idx.const_val < dim.lower || *idx.const_val > dim.upper) {
        sema_.report(diag_code::kInvalidArrayOrType, Severity::Error, idx.range,
                     "数组“" + sym.name + "”的常量下标 " + std::to_string(*idx.const_val) +
                         " 越界（有效范围 " + std::to_string(dim.lower) + ".." +
                         std::to_string(dim.upper) + "）");
        values_.push_back(ExprVal{});
        return;
      }
    } else if (*idx.const_val < 0) {
      sema_.report(diag_code::kInvalidArrayOrType, Severity::Error, idx.range,
                   "数组形参“" + sym.name + "”的常量下标不能为负数 " +
                       std::to_string(*idx.const_val));
      values_.push_back(ExprVal{});
      return;
    }
  }

  if (idx.kind == PlaceKind::ErrorVal) {
    values_.push_back(ExprVal{});
    return;
  }

  ExprVal elem;
  elem.kind = sym.kind == SymKind::Array ? PlaceKind::ArrayElem : PlaceKind::RefParamElem;
  elem.type = TypeKind::Int;
  elem.sym = found.sym;
  elem.operand = idx.operand;
  elem.origins = {ident->prov, idx.origins[0]};
  elem.range = ident->range;
  values_.push_back(std::move(elem));
}

void CMinusTranslator::act_argument(SourceRange anchor, ProvId action_prov) {
  auto arg = pop_value();
  // 若实参是数组元素或延迟比较，在实参求值点立即加载，确保严格从左到右求值顺序。
  if (arg.kind == PlaceKind::ArrayElem || arg.kind == PlaceKind::RefParamElem ||
      arg.pending_compare) {
    arg = materialize_int(std::move(arg), anchor, action_prov);
  }
  for (std::size_t i = frames_.size(); i > 0; --i) {
    if (frames_[i - 1].rule == N::FactorTail) {
      frames_[i - 1].arguments.push_back(std::move(arg));
      return;
    }
  }
  if (!poisoned_) throw std::logic_error("@argument 缺少外层调用上下文");
}

void CMinusTranslator::act_call(SourceRange anchor, ProvId action_prov) {
  auto& tail = frames_.back();
  auto args = std::move(tail.arguments);
  const bool damaged_args = tail.damaged_args;

  const auto ident = find_ident_in({N::Factor});
  if (!ident) {
    if (!poisoned_) throw std::logic_error("函数调用缺少函数名");
    values_.push_back(ExprVal{});
    return;
  }
  const auto name = to_name_id(ident->value, poisoned_);
  const std::string callee_name{sema_.spelling(name)};
  const auto found = sema_.lookup(name, ident->range);
  if (!found.found()) {
    values_.push_back(ExprVal{});
    return;
  }

  // 1. 内置函数 input() 与 output(e)
  if (found.builtin == BuiltinKind::Input) {
    if (!damaged_args && !args.empty()) {
      sema_.report(diag_code::kArgumentMismatch, Severity::Error, ident->range,
                   "内置函数“input”不接受实参，实际传入 " + std::to_string(args.size()) + " 个");
      values_.push_back(ExprVal{});
      return;
    }
    ExprVal res;
    res.kind = PlaceKind::RValue;
    res.type = TypeKind::Int;
    res.range = ident->range;
    if (!poisoned_) {
      const auto tmp = builder_.newtemp();
      const auto qprov = emit(ident->range, QOp::Read, O::none(), O::none(), tmp,
                              {action_prov, ident->prov});
      res.operand = tmp;
      res.origins = {qprov, ident->prov};
    }
    values_.push_back(std::move(res));
    return;
  }

  if (found.builtin == BuiltinKind::Output) {
    if (!damaged_args && args.size() != 1) {
      sema_.report(diag_code::kArgumentMismatch, Severity::Error, ident->range,
                   "内置函数“output”需要 1 个整型实参，实际传入 " + std::to_string(args.size()) +
                       " 个");
      values_.push_back(ExprVal{});
      return;
    }
    if (args.size() == 1) {
      if (args[0].kind == PlaceKind::ArrayBase) {
        sema_.report(diag_code::kArgumentMismatch, Severity::Error, args[0].range,
                     "内置函数“output”期望整型实参，不能直接传入数组");
      } else {
        const auto val = materialize_int(std::move(args[0]), anchor, action_prov);
        if (!poisoned_ && val.kind != PlaceKind::ErrorVal) {
          emit(ident->range, QOp::Write, val.operand, O::none(), O::none(),
               {action_prov, ident->prov, val.origins[0]});
        }
      }
    }
    ExprVal res;
    res.kind = PlaceKind::VoidVal;
    res.type = TypeKind::Void;
    res.range = ident->range;
    res.origins = {action_prov, ident->prov};
    values_.push_back(std::move(res));
    return;
  }

  // 2. 普通用户函数调用
  const auto& callee = sema_.symbol(found.sym);
  if (callee.kind != SymKind::Func && callee.kind != SymKind::Proc) {
    sema_.report(diag_code::kNotCallable, Severity::Error, ident->range,
                 "“" + callee.name + "”不是函数，不能调用");
    values_.push_back(ExprVal{});
    return;
  }

  bool arg_error = damaged_args;
  if (!damaged_args && args.size() != callee.params.size()) {
    sema_.report(diag_code::kArgumentMismatch, Severity::Error, ident->range,
                 "函数“" + callee.name + "”需要 " + std::to_string(callee.params.size()) +
                     " 个实参，实际传入 " + std::to_string(args.size()) + " 个");
    arg_error = true;
  }

  // 先完成全部实参校验与 AddrOf 发射，再连续发射 Param 序列紧邻 Call（满足后端约束）。
  struct PreparedArg {
    Operand operand{};
    ProvId prov = kNoProv;
    SourceRange range{};
  };
  std::vector<PreparedArg> prepared;
  if (!arg_error) {
    prepared.reserve(args.size());
    for (std::size_t i = 0; i < args.size(); ++i) {
      const auto& param = sema_.symbol(callee.params[i]);
      auto& arg = args[i];
      if (arg.kind == PlaceKind::ErrorVal) {
        arg_error = true;
        continue;
      }
      if (param.kind == SymKind::RefParam) {
        if (arg.kind != PlaceKind::ArrayBase) {
          sema_.report(diag_code::kArgumentMismatch, Severity::Error, arg.range,
                       "函数“" + callee.name + "”第 " + std::to_string(i + 1) +
                           " 个形参为数组，不能传入标量");
          arg_error = true;
          continue;
        }
        const auto& arr_sym = sema_.symbol(arg.sym);
        if (arr_sym.kind == SymKind::Array) {
          if (!poisoned_) {
            const auto ptr = builder_.newtemp();
            const auto pprov = emit(arg.range, QOp::AddrOf, O::sym(arg.sym), O::none(), ptr,
                                    {action_prov, arg.origins[0], arr_sym.prov});
            prepared.push_back({ptr, pprov, arg.range});
          }
        } else {
          // 实参本身已是 RefParam（指针槽），直接传递其地址值。
          prepared.push_back({O::sym(arg.sym), arg.origins[0], arg.range});
        }
      } else {
        if (arg.kind == PlaceKind::ArrayBase) {
          sema_.report(diag_code::kArgumentMismatch, Severity::Error, arg.range,
                       "函数“" + callee.name + "”第 " + std::to_string(i + 1) +
                           " 个形参为整型标量，不能传入数组");
          arg_error = true;
          continue;
        }
        const auto val = materialize_int(std::move(arg), anchor, action_prov);
        if (val.kind == PlaceKind::ErrorVal) {
          arg_error = true;
          continue;
        }
        prepared.push_back({val.operand, val.origins[0], val.range});
      }
    }
  }

  if (arg_error) {
    values_.push_back(ExprVal{});
    return;
  }

  if (!poisoned_) {
    for (const auto& item : prepared) {
      emit(item.range, QOp::Param, item.operand, O::none(), O::none(), {action_prov, item.prov});
    }
  }

  ExprVal result;
  result.range = ident->range;
  if (callee.kind == SymKind::Func) {
    result.kind = PlaceKind::RValue;
    result.type = TypeKind::Int;
    if (!poisoned_) {
      const auto tmp = builder_.newtemp();
      const auto qprov =
          emit(ident->range, QOp::Call, O::sym(callee.id),
               O::constant(static_cast<std::int64_t>(prepared.size())), tmp,
               {action_prov, ident->prov, callee.prov});
      result.operand = tmp;
      result.origins = {qprov, callee.prov};
    }
  } else {
    result.kind = PlaceKind::VoidVal;
    result.type = TypeKind::Void;
    if (!poisoned_) {
      const auto qprov =
          emit(ident->range, QOp::Call, O::sym(callee.id),
               O::constant(static_cast<std::int64_t>(prepared.size())), O::none(),
               {action_prov, ident->prov, callee.prov});
      result.origins = {qprov, callee.prov};
    }
  }
  values_.push_back(std::move(result));
}

void CMinusTranslator::act_binary(bool multiplicative, SourceRange anchor, ProvId action_prov) {
  auto rhs = materialize_int(pop_value(), anchor, action_prov);
  auto lhs = materialize_int(pop_value(), anchor, action_prov);

  const auto& frame = frames_.back();
  if (!frame.op_tok) {
    if (!poisoned_) throw std::logic_error("二元运算缺少运算符");
    values_.push_back(ExprVal{});
    return;
  }
  const auto qop = token_to_qop(frame.op_tok->kind);
  if (!qop) {
    if (!poisoned_) throw std::logic_error("二元运算符无效");
    values_.push_back(ExprVal{});
    return;
  }
  (void)multiplicative;

  if (lhs.kind == PlaceKind::ErrorVal || rhs.kind == PlaceKind::ErrorVal) {
    values_.push_back(ExprVal{});
    return;
  }

  if (*qop == QOp::Div && rhs.const_val && *rhs.const_val == 0) {
    sema_.report(diag_code::kKnownZeroDivisor, Severity::Warning, frame.op_tok->range,
                 "编译期已知除数为 0，运行时将触发除零错误");
  }

  ExprVal out;
  out.kind = PlaceKind::RValue;
  out.type = TypeKind::Int;
  out.range = frame.op_tok->range;
  if (lhs.const_val && rhs.const_val) {
    out.const_val = fold_const(*qop, *lhs.const_val, *rhs.const_val);
  }
  if (!poisoned_) {
    const auto tmp = builder_.newtemp();
    const auto qprov = emit(frame.op_tok->range, *qop, lhs.operand, rhs.operand, tmp,
                            {action_prov, frame.op_tok->prov, lhs.origins[0], rhs.origins[0]});
    out.operand = tmp;
    out.origins = {qprov, frame.op_tok->prov};
  }
  values_.push_back(std::move(out));
}

void CMinusTranslator::act_compare(SourceRange anchor, ProvId action_prov) {
  auto rhs = materialize_int(pop_value(), anchor, action_prov);
  auto lhs = materialize_int(pop_value(), anchor, action_prov);

  const auto& frame = frames_.back();
  if (!frame.op_tok) {
    if (!poisoned_) throw std::logic_error("比较运算缺少关系运算符");
    values_.push_back(ExprVal{});
    return;
  }
  const auto qop = token_to_qop(frame.op_tok->kind);
  if (!qop) {
    if (!poisoned_) throw std::logic_error("关系运算符无效");
    values_.push_back(ExprVal{});
    return;
  }
  if (lhs.kind == PlaceKind::ErrorVal || rhs.kind == PlaceKind::ErrorVal) {
    values_.push_back(ExprVal{});
    return;
  }

  ExprVal out;
  out.kind = PlaceKind::RValue;
  out.type = TypeKind::Int;
  out.range = frame.op_tok->range;
  if (lhs.const_val && rhs.const_val) {
    out.const_val = fold_compare(*qop, *lhs.const_val, *rhs.const_val);
  }
  out.pending_compare = PendingCompare{*qop,
                                       lhs.operand,
                                       rhs.operand,
                                       lhs.origins,
                                       rhs.origins,
                                       frame.op_tok->range,
                                       action_prov};

  // 若不是 if/while 的顶层条件，当场用两次回填物化为 0/1 临时量以严格保持求值顺序。
  if (!is_direct_branch_condition()) {
    out = materialize_int(std::move(out), anchor, action_prov);
  }
  values_.push_back(std::move(out));
}

void CMinusTranslator::act_assign(SourceRange anchor, ProvId action_prov) {
  auto rhs_raw = pop_value();
  auto lhs = pop_value();
  auto rhs = materialize_int(std::move(rhs_raw), anchor, action_prov);

  if (lhs.kind == PlaceKind::ErrorVal) {
    values_.push_back(ExprVal{});
    return;
  }

  if (lhs.kind != PlaceKind::ScalarSym && lhs.kind != PlaceKind::ArrayElem &&
      lhs.kind != PlaceKind::RefParamElem) {
    std::string msg = "赋值左侧必须是标量变量或数组元素";
    if (lhs.kind == PlaceKind::ArrayBase) {
      msg = "不能对数组名“" + sema_.symbol(lhs.sym).name + "”进行整体赋值";
    }
    sema_.report(diag_code::kNotWritable, Severity::Error, lhs.range, std::move(msg));
    values_.push_back(ExprVal{});
    return;
  }

  if (rhs.kind == PlaceKind::ErrorVal) {
    values_.push_back(ExprVal{});
    return;
  }

  if (!poisoned_) {
    const auto loc = lhs.range.begin.line > 0 ? lhs.range : anchor;
    if (lhs.kind == PlaceKind::ScalarSym) {
      emit(loc, QOp::Assign, rhs.operand, O::none(), O::sym(lhs.sym),
           {action_prov, lhs.origins[0], rhs.origins[0]});
    } else if (lhs.kind == PlaceKind::ArrayElem) {
      emit(loc, QOp::StoreIdx, O::sym(lhs.sym), lhs.operand, rhs.operand,
           {action_prov, lhs.origins[0], lhs.origins[1], rhs.origins[0]});
    } else {
      // C-2 N2 契约：RefParam 数组形参先按 Add(ptr, idx) 算绝对栈地址，再 StoreInd。
      const auto addr = builder_.newtemp();
      const auto addr_prov = emit(loc, QOp::Add, O::sym(lhs.sym), lhs.operand, addr,
                                  {action_prov, lhs.origins[0], lhs.origins[1]});
      emit(loc, QOp::StoreInd, addr, rhs.operand, O::none(), {action_prov, addr_prov, rhs.origins[0]});
    }
  }

  // 赋值右结合并返回右值（支持 a = b = 3）。
  ExprVal result;
  result.kind = PlaceKind::RValue;
  result.type = TypeKind::Int;
  result.operand = rhs.operand;
  result.const_val = rhs.const_val;
  result.origins = rhs.origins;
  result.range = anchor;
  values_.push_back(std::move(result));
}

void CMinusTranslator::act_expr_stmt() {
  (void)pop_value();
}

void CMinusTranslator::act_if_then(SourceRange anchor, ProvId action_prov) {
  auto cond = pop_value();
  Control ctrl;
  ctrl.frame_index = frames_.size() - 1;
  emit_condition_jumps(std::move(cond), ctrl, anchor, action_prov);
  if (!poisoned_) {
    backpatch_here(ctrl.on_true, anchor, action_prov);
    controls_.push_back(std::move(ctrl));
  }
}

void CMinusTranslator::act_if_else(SourceRange anchor, ProvId action_prov) {
  if (poisoned_ || frames_.size() < 2) return;
  auto* ctrl = find_control(frames_.size() - 2);
  if (!ctrl) throw std::logic_error("@if_else 找不到对应的 if 控制状态");
  ctrl->skip_else = emit_pending_jump(anchor, QOp::Jmp, O::none(), O::none(), {action_prov},
                                      action_prov);
  backpatch_here(ctrl->on_false, anchor, action_prov);
}

void CMinusTranslator::act_if_end(SourceRange anchor, ProvId action_prov) {
  if (poisoned_) return;
  const std::size_t idx = frames_.size() - 1;
  auto* ctrl = find_control(idx);
  if (!ctrl) throw std::logic_error("@if_end 找不到对应的 if 控制状态");
  if (ctrl->skip_else) {
    backpatch_here(*ctrl->skip_else, anchor, action_prov);
  } else {
    backpatch_here(ctrl->on_false, anchor, action_prov);
  }
  remove_control(idx);
}

void CMinusTranslator::act_while_head() {
  if (poisoned_) return;
  Control ctrl;
  ctrl.frame_index = frames_.size() - 1;
  ctrl.loop_head = builder_.nextquad();
  controls_.push_back(std::move(ctrl));
}

void CMinusTranslator::act_while_do(SourceRange anchor, ProvId action_prov) {
  auto cond = pop_value();
  if (poisoned_) {
    // 仍对条件做语义检查，避免隐藏错误。
    if (!cond.pending_compare) (void)materialize_int(std::move(cond), anchor, action_prov);
    return;
  }
  auto* ctrl = find_control(frames_.size() - 1);
  if (!ctrl) throw std::logic_error("@while_do 找不到对应的 while 控制状态");
  emit_condition_jumps(std::move(cond), *ctrl, anchor, action_prov);
  if (!poisoned_) {
    backpatch_here(ctrl->on_true, anchor, action_prov);
  }
}

void CMinusTranslator::act_while_end(SourceRange anchor, ProvId action_prov) {
  if (poisoned_) return;
  const std::size_t idx = frames_.size() - 1;
  auto* ctrl = find_control(idx);
  if (!ctrl || !ctrl->loop_head) throw std::logic_error("@while_end 找不到对应的 while 控制状态");
  emit(anchor, QOp::Jmp, O::none(), O::none(), O::quad_index(*ctrl->loop_head), {action_prov});
  backpatch_here(ctrl->on_false, anchor, action_prov);
  remove_control(idx);
}

void CMinusTranslator::act_return(bool with_value, SourceRange anchor, ProvId action_prov) {
  // 标记外层 ReturnStmt 保证返回。
  for (std::size_t i = frames_.size(); i > 0; --i) {
    if (frames_[i - 1].rule == N::ReturnStmt) {
      frames_[i - 1].guaranteed_return = true;
      break;
    }
  }

  const auto ret_type = sema_.current_return_type();
  if (!with_value) {
    if (ret_type == TypeKind::Int) {
      sema_.report(diag_code::kInvalidReturn, Severity::Error, anchor,
                   "int 函数不能使用无值 return; 语句");
      return;
    }
    if (!poisoned_) {
      auto jump =
          emit_pending_jump(anchor, QOp::Jmp, O::none(), O::none(), {action_prov}, action_prov);
      append_return_exit(std::move(jump), action_prov);
    }
    return;
  }

  auto val = pop_value();
  if (ret_type == TypeKind::Void) {
    sema_.report(diag_code::kInvalidReturn, Severity::Error, val.range.begin.line > 0 ? val.range : anchor,
                 "void 函数不能返回表达式值");
    return;
  }
  const auto mat = materialize_int(std::move(val), anchor, action_prov);
  if (poisoned_ || mat.kind == PlaceKind::ErrorVal) return;

  const auto loc = mat.range.begin.line > 0 ? mat.range : anchor;
  emit(loc, QOp::RetVal, mat.operand, O::none(), O::none(), {action_prov, mat.origins[0]});
  auto jump =
      emit_pending_jump(anchor, QOp::Jmp, O::none(), O::none(), {action_prov}, action_prov);
  append_return_exit(std::move(jump), action_prov);
}

const CMinusTranslator::Frame* CMinusTranslator::find_ancestor(
    std::initializer_list<CmNontermId> rules) const {
  for (std::size_t i = frames_.size(); i > 0; --i) {
    for (auto r : rules) {
      if (frames_[i - 1].rule == r) return &frames_[i - 1];
    }
  }
  return nullptr;
}

std::optional<CMinusTranslator::Leaf> CMinusTranslator::find_ident_in(
    std::initializer_list<CmNontermId> rules) const {
  const auto* frame = find_ancestor(rules);
  return frame ? frame->ident : std::nullopt;
}

std::optional<CMinusTranslator::Leaf> CMinusTranslator::find_type_in(
    std::initializer_list<CmNontermId> rules) const {
  const auto* frame = find_ancestor(rules);
  return frame ? frame->type_tok : std::nullopt;
}

bool CMinusTranslator::is_direct_branch_condition() const {
  const auto n = frames_.size();
  if (n < 4) return false;
  return frames_[n - 1].rule == N::CompareTail && frames_[n - 2].rule == N::SimpleExpression &&
         frames_[n - 3].rule == N::Expression &&
         (frames_[n - 4].rule == N::SelectionStmt || frames_[n - 4].rule == N::IterationStmt);
}

CMinusTranslator::ExprVal CMinusTranslator::pop_value() {
  if (values_.empty()) {
    if (poisoned_) return ExprVal{};
    throw std::logic_error("C− 翻译值栈下溢");
  }
  auto val = std::move(values_.back());
  values_.pop_back();
  return val;
}

CMinusTranslator::ExprVal CMinusTranslator::materialize_int(ExprVal val, SourceRange anchor,
                                                            ProvId action_prov) {
  if (val.kind == PlaceKind::ErrorVal) return val;

  if (val.kind == PlaceKind::VoidVal) {
    sema_.report(diag_code::kNotAValue, Severity::Error, val.range.begin.line > 0 ? val.range : anchor,
                 "void 函数调用没有返回值，不能用于值表达式");
    return ExprVal{};
  }
  if (val.kind == PlaceKind::FuncRef) {
    sema_.report(diag_code::kNotAValue, Severity::Error, val.range.begin.line > 0 ? val.range : anchor,
                 "函数名不能直接作为标量值使用");
    return ExprVal{};
  }
  if (val.kind == PlaceKind::ArrayBase) {
    sema_.report(diag_code::kInvalidArrayOrType, Severity::Error,
                 val.range.begin.line > 0 ? val.range : anchor,
                 "数组名“" + sema_.symbol(val.sym).name + "”不能直接作为标量值使用");
    return ExprVal{};
  }

  // 若是延迟比较，按两次回填物化为 0/1 临时量。
  if (val.pending_compare) {
    const auto cmp = *val.pending_compare;
    val.pending_compare.reset();
    if (!poisoned_) {
      const auto tmp = builder_.newtemp();
      const auto t_list = emit_pending_jump(
          cmp.range, cmp.jump_op, cmp.lhs, cmp.rhs,
          {cmp.action_prov, cmp.lhs_origins[0], cmp.rhs_origins[0]}, cmp.action_prov);
      const auto f_list =
          emit_pending_jump(cmp.range, QOp::Jmp, O::none(), O::none(), {cmp.action_prov}, cmp.action_prov);
      backpatch_here(t_list, cmp.range, cmp.action_prov);
      const auto p1 =
          emit(cmp.range, QOp::Assign, O::constant(1), O::none(), tmp, {cmp.action_prov});
      const auto end_list =
          emit_pending_jump(cmp.range, QOp::Jmp, O::none(), O::none(), {cmp.action_prov}, cmp.action_prov);
      backpatch_here(f_list, cmp.range, cmp.action_prov);
      emit(cmp.range, QOp::Assign, O::constant(0), O::none(), tmp, {cmp.action_prov});
      backpatch_here(end_list, cmp.range, cmp.action_prov);
      val.operand = tmp;
      val.origins = {p1, cmp.action_prov};
    }
    val.kind = PlaceKind::RValue;
    val.type = TypeKind::Int;
    return val;
  }

  if (val.kind == PlaceKind::RValue || val.kind == PlaceKind::ScalarSym) {
    return val;
  }

  const auto loc = val.range.begin.line > 0 ? val.range : anchor;
  if (val.kind == PlaceKind::ArrayElem) {
    ExprVal out;
    out.kind = PlaceKind::RValue;
    out.type = TypeKind::Int;
    out.range = loc;
    if (!poisoned_) {
      const auto tmp = builder_.newtemp();
      const auto qprov = emit(loc, QOp::LoadIdx, O::sym(val.sym), val.operand, tmp,
                              {action_prov, val.origins[0], val.origins[1]});
      out.operand = tmp;
      out.origins = {qprov, val.origins[0]};
    }
    return out;
  }

  // PlaceKind::RefParamElem：先 Add(ptr, idx) 算绝对栈地址，再 LoadInd。
  ExprVal out;
  out.kind = PlaceKind::RValue;
  out.type = TypeKind::Int;
  out.range = loc;
  if (!poisoned_) {
    const auto addr = builder_.newtemp();
    const auto addr_prov = emit(loc, QOp::Add, O::sym(val.sym), val.operand, addr,
                                {action_prov, val.origins[0], val.origins[1]});
    const auto tmp = builder_.newtemp();
    const auto qprov =
        emit(loc, QOp::LoadInd, addr, O::none(), tmp, {action_prov, addr_prov});
    out.operand = tmp;
    out.origins = {qprov, addr_prov};
  }
  return out;
}

void CMinusTranslator::materialize_top_if_needed(SourceRange anchor) {
  if (values_.empty()) return;
  auto& top = values_.back();
  if (top.kind == PlaceKind::ArrayElem || top.kind == PlaceKind::RefParamElem ||
      top.pending_compare) {
    const auto prov = record_action(anchor, kNoProv);
    top = materialize_int(std::move(top), anchor, prov);
  }
}

void CMinusTranslator::emit_condition_jumps(ExprVal cond, Control& ctrl, SourceRange anchor,
                                            ProvId action_prov) {
  if (cond.pending_compare) {
    const auto cmp = *cond.pending_compare;
    if (poisoned_) return;
    ctrl.on_true = emit_pending_jump(cmp.range, cmp.jump_op, cmp.lhs, cmp.rhs,
                                     {action_prov, cmp.action_prov, cmp.lhs_origins[0],
                                      cmp.rhs_origins[0]},
                                     action_prov);
    ctrl.on_false =
        emit_pending_jump(cmp.range, QOp::Jmp, O::none(), O::none(), {action_prov}, action_prov);
    return;
  }

  const auto val = materialize_int(std::move(cond), anchor, action_prov);
  if (poisoned_ || val.kind == PlaceKind::ErrorVal) return;

  const auto loc = val.range.begin.line > 0 ? val.range : anchor;
  ctrl.on_true = emit_pending_jump(loc, QOp::JNe, val.operand, O::constant(0),
                                   {action_prov, val.origins[0]}, action_prov);
  ctrl.on_false =
      emit_pending_jump(loc, QOp::Jmp, O::none(), O::none(), {action_prov}, action_prov);
}

CMinusTranslator::Control* CMinusTranslator::find_control(std::size_t frame_index) {
  for (std::size_t i = controls_.size(); i > 0; --i) {
    if (controls_[i - 1].frame_index == frame_index) return &controls_[i - 1];
  }
  return nullptr;
}

void CMinusTranslator::remove_control(std::size_t frame_index) {
  for (std::size_t i = controls_.size(); i > 0; --i) {
    if (controls_[i - 1].frame_index == frame_index) {
      controls_.erase(controls_.begin() + static_cast<std::ptrdiff_t>(i - 1));
      return;
    }
  }
}

ProvId CMinusTranslator::record(Stage stage, SourceRange range,
                                std::initializer_list<ProvId> parents) {
  std::vector<ProvId> valid;
  valid.reserve(parents.size());
  for (ProvId p : parents) {
    if (p != kNoProv && registry_.contains(p)) valid.push_back(p);
  }
  return registry_.add(stage, range, valid);
}

ProvId CMinusTranslator::record_action(SourceRange anchor, ProvId event_prov) {
  if (event_prov != kNoProv && registry_.contains(event_prov)) return event_prov;
  const ProvId last_tok = token_provs_.empty() ? kNoProv : token_provs_.back();
  return record(Stage::Parse, anchor, {last_tok});
}

ProvId CMinusTranslator::emit(SourceRange range, QOp op, Operand a1, Operand a2, Operand res,
                              std::initializer_list<ProvId> parents) {
  const auto prov = record(Stage::Quad, range, parents);
  sources_[prov] = range;
  builder_.emit(op, a1, a2, res, prov);
  return prov;
}

ir::PatchList CMinusTranslator::emit_pending_jump(SourceRange range, QOp op, Operand a1, Operand a2,
                                                  std::initializer_list<ProvId> parents,
                                                  ProvId action_prov) {
  const auto prov = record(Stage::Quad, range, parents);
  sources_[prov] = range;
  const auto site = builder_.emit(op, a1, a2, O::none(), prov);
  return builder_.makelist(site, action_prov);
}

void CMinusTranslator::backpatch_here(const ir::PatchList& list, SourceRange anchor,
                                      ProvId action_prov) {
  if (list.sites().empty() || poisoned_) return;
  sources_.try_emplace(action_prov, anchor);
  builder_.backpatch(list, builder_.nextquad(), action_prov);
}

void CMinusTranslator::append_return_exit(ir::PatchList jump, ProvId action_prov) {
  if (!active_fn_ || jump.sites().empty() || poisoned_) return;
  if (active_fn_->return_exits.sites().empty()) {
    active_fn_->return_exits = std::move(jump);
  } else {
    active_fn_->return_exits = builder_.merge(active_fn_->return_exits, jump, action_prov);
  }
}

}  // namespace pl0::cminus
