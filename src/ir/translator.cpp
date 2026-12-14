#include "translator.hpp"

#include <stdexcept>
#include <utility>

namespace pl0::ir {
namespace {

using N = NontermId;
using A = ActionId;
using K = TokenKind;
using O = Operand;

bool produces_value(N rule) {
  return rule == N::Exp || rule == N::Term || rule == N::Factor;
}

bool operator_rule(N rule) {
  return rule == N::SignOpt || rule == N::RelOp || rule == N::AddOp || rule == N::MulOp;
}

std::optional<QOp> operation(K kind) noexcept {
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

bool same_pos(SourcePos a, SourcePos b) noexcept {
  return a.line == b.line && a.col == b.col && a.offset == b.offset;
}

bool same_range(SourceRange a, SourceRange b) noexcept {
  return a.file == b.file && same_pos(a.begin, b.begin) && same_pos(a.end, b.end);
}

NameId identifier(std::int64_t value, bool poisoned) {
  if (value < 0 || value >= kNoName) {
    if (poisoned) return kNoName;
    throw std::logic_error("标识符属性不是有效名字编号");
  }
  return static_cast<NameId>(value);
}

}  // namespace

Translator::Translator(const NameTable& names, DiagSink& sink)
    : owned_registry_(std::in_place),
      registry_(*owned_registry_),
      diagnostics_(*this, sink),
      symbols_(names, diagnostics_) {}

Translator::Translator(const NameTable& names, DiagSink& sink, explain::ProvRegistry& registry)
    : registry_(registry), diagnostics_(*this, sink), symbols_(names, diagnostics_) {}

void Translator::Diagnostics::report(Diag diag) {
  if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) translator_.poison();
  sink_.report(std::move(diag));
}

void Translator::poison() {
  if (!poisoned_) {
    poisoned_ = true;
    controls_.clear();
  }
}

// 方案 §3.2、契约 §4。输入规范事件，保存当前产生式的必要属性并依次执行动作。
// 只复制单词的种别、属性、区间，避免依赖事件回调之后的 Token 生命周期。
void Translator::on_event(const Event& event) {
  switch (event.kind) {
    case EventKind::Enter: enter(static_cast<N>(event.id), event.range); break;
    case EventKind::Exit: leave(static_cast<N>(event.id), event.range); break;
    case EventKind::Token:
      if (event.token)
        accept_token(*event.token);
      else if (!poisoned_)
        throw std::logic_error("Token 事件缺少单词");
      break;
    case EventKind::Action: act(static_cast<A>(event.id), event.range, event.prov); break;
    case EventKind::Error:
      poison();
      if (!frames_.empty()) frames_.back().damaged = true;
      break;
  }
}

void Translator::enter(N rule, SourceRange range) {
  if (poisoned_ && !frames_.empty()) {
    auto& parent = frames_.back();
    if (!parent.opened_scope && (parent.rule == N::Prog || parent.rule == N::ProcItem)) {
      // 恢复时若头部动作被跳过，仍在块或形参进入前隔离它的语义作用域。
      if (rule == N::Block || rule == N::FormalOpt) {
        begin_scope(parent, range, record_action(range, kNoProv, &parent));
      }
    }
  }
  frames_.push_back(Frame{rule, operands_.size(), {}, {}, {}, {}});
}

// 契约 §4。输入退出事件，将子产生式的运算符或值交还父产生式。
// 中毒状态下若 Exit 与栈顶不匹配，向下查找最近匹配规则并依次弹出（途中关闭作用域）；全栈无匹配则忽略。
void Translator::leave(N rule, SourceRange range) {
  if (!frames_.empty() && frames_.back().rule == rule) {
    pop_frame(range);
    return;
  }
  if (!poisoned_) throw std::logic_error("解析产生式进出事件不匹配");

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

// 弹出栈顶产生式帧：兜底关闭作用域、平衡操作数栈，并将运算符及受损状态传给父帧。
void Translator::pop_frame(SourceRange range) {
  auto& frame = frames_.back();
  if (frame.opened_scope) {
    if (!poisoned_) throw std::logic_error("缺少程序或过程结束动作");
    end_scope(frame, range);
  }

  const auto count = frame.base + (produces_value(frame.rule) ? 1U : 0U);
  if (!poisoned_) {
    if (operands_.size() != count) throw std::logic_error("产生式退出时操作数栈未平衡");
  } else {
    if (frame.damaged && produces_value(frame.rule) && operands_.size() > frame.base) {
      operands_.resize(frame.base);
    }
    operands_.resize(count);
  }

  const auto rule = frame.rule;
  const auto op = frame.op;
  const bool damaged = frame.damaged;
  frames_.pop_back();
  if (frames_.empty()) return;
  auto& parent = frames_.back();
  if (operator_rule(rule)) parent.op = op;
  if (damaged) {
    parent.damaged = true;
    if (rule == N::ActualOpt) parent.damaged_arguments = true;
  }
}

void Translator::accept_token(const Token& token) {
  // 一次 Token 回调对应一个词法来源；仅当外部编号存在且阶段为 Token、区间完全一致时复用。
  bool reusable = false;
  if (registry_.contains(token.prov)) {
    const auto& existing = registry_.at(token.prov);
    reusable = existing.stage == Stage::Token && existing.range &&
               same_range(*existing.range, token.range);
  }
  const auto prov = reusable ? token.prov : registry_.add(Stage::Token, token.range);
  token_provenance_.push_back(prov);
  if (frames_.empty()) {
    if (poisoned_) return;
    throw std::logic_error("单词事件不在产生式内");
  }
  auto& frame = frames_.back();
  const Leaf leaf{token.kind, token.value, token.range, prov};
  if (token.kind == K::Ident)
    frame.ident = leaf;
  else if (token.kind == K::Integer)
    frame.integer = leaf;
  else if (operator_rule(frame.rule))
    frame.op = leaf;
}

// 方案 §6.1 与 §7.1。输入程序或过程头属性；先建立语义作用域，再开启 IR 函数。
void Translator::begin_scope(Frame& frame, SourceRange anchor, ProvId action) {
  const auto name = frame.ident ? identifier(frame.ident->value, poisoned_) : kNoName;
  const auto range = frame.ident ? frame.ident->range : anchor;
  if (name == kNoName) {
    if (!poisoned_) throw std::logic_error("程序或过程头缺少标识符");
  }
  const bool is_program = frame.rule == N::Prog;
  if (is_program && (frame.opened_scope || !procedures_.empty() || closed_)) {
    if (poisoned_) return;
    throw std::logic_error("重复进入主程序作用域");
  }
  if (!is_program && procedures_.empty()) {
    if (poisoned_) return;
    throw std::logic_error("过程缺少父作用域");
  }
  const auto prov = record(Stage::Symbol, range, {action});
  const auto proc = is_program ? symbols_.begin_program(name, range, prov)
                               : symbols_.begin_proc(name, range, prov);
  if (proc == kNoSym) poison();
  frame.opened_scope = true;
  procedures_.push_back({proc, {}});
  if (!poisoned_) builder_.begin_function(proc, symbols_.symbol(proc).level + 1);
}

// 方案 §7.2。语句结束时已回填到 nextquad；若没有后续语句，这个目标就是 Ret。
// 输入作用域结束动作，验证控制与值栈并依次归档函数与语义作用域。
void Translator::end_scope(Frame& frame, SourceRange anchor) {
  if (!frame.opened_scope || procedures_.empty()) {
    if (poisoned_) return;
    throw std::logic_error("结束动作没有对应的作用域");
  }
  if (!poisoned_) {
    if (!operands_.empty() || !controls_.empty()) throw std::logic_error("函数结束时翻译栈未平衡");
    emit(anchor, QOp::Ret, Value{{}, symbols_.symbol(procedures_.back().symbol).prov});
    builder_.end_function();
  }
  if (frame.rule == N::Prog) {
    if (poisoned_ && procedures_.size() != 1) {
      while (procedures_.size() > 1) {
        symbols_.end_proc();
        procedures_.pop_back();
      }
    }
    symbols_.end_program();
    closed_ = true;
  } else {
    if (poisoned_ && procedures_.size() <= 1) {
      frame.opened_scope = false;
      return;
    }
    symbols_.end_proc();
  }
  procedures_.pop_back();
  frame.opened_scope = false;
}

void Translator::declare(A action, const Frame& frame) {
  if (procedures_.empty() || !frame.ident || (action == A::DeclareConst && !frame.integer)) {
    if (poisoned_) return;
    throw std::logic_error("声明动作缺少作用域或属性");
  }
  const auto name = identifier(frame.ident->value, poisoned_);
  if (name == kNoName) return;
  const auto range = frame.ident->range;
  const auto prov = record(Stage::Symbol, range, {action_prov_});
  SymId id;
  switch (action) {
    case A::DeclareConst:
      id = symbols_.declare_const(name, frame.integer->value, range, prov);
      break;
    case A::DeclareVar: id = symbols_.declare_var(name, range, prov); break;
    default: id = symbols_.declare_param(name, range, prov); break;
  }
  if (id == kNoSym) poison();
}

void Translator::load_name(const Frame& frame) {
  if (!frame.ident || procedures_.empty()) {
    if (poisoned_) return;
    throw std::logic_error("读取动作缺少标识符或作用域");
  }
  const auto ref = symbols_.resolve(identifier(frame.ident->value, poisoned_), RefUse::Read,
                                    frame.ident->range, action_prov_);
  if (!ref) {
    poison();
    operands_.push_back({});
    return;
  }
  const auto& decl = symbols_.symbol(ref.symbol);
  const auto operand = decl.kind == SymKind::Const ? O::constant(decl.value) : O::sym(ref.symbol);
  operands_.emplace_back(operand, frame.ident->prov, decl.prov);
}

// 方案 §6.2、§7.3。输入调用产生式的名称和已按源序求值的实参。
// 完整调用先检查类型与数量，再连续发出 Param 和 Call。
void Translator::call(const Frame& frame, SourceRange anchor) {
  if (!frame.ident || procedures_.empty()) {
    if (poisoned_) return;
    throw std::logic_error("调用动作缺少标识符或作用域");
  }
  const auto name = identifier(frame.ident->value, poisoned_);
  if (name == kNoName) return;
  const auto range = frame.ident->range;
  const auto ref = frame.damaged_arguments
                       ? symbols_.resolve(name, RefUse::Call, range, action_prov_)
                       : symbols_.resolve_call(name, frame.arguments.size(), range, action_prov_);
  if (!ref) poison();
  if (poisoned_) return;
  for (const auto& argument : frame.arguments) emit(anchor, QOp::Param, argument);
  emit(anchor, QOp::Call,
       Value{O::sym(ref.symbol), frame.ident->prov, symbols_.symbol(ref.symbol).prov},
       O::constant(static_cast<std::int64_t>(frame.arguments.size())));
}

Translator::Value Translator::take(const Frame& frame) {
  if (operands_.size() <= frame.base) {
    if (poisoned_) return {};
    throw std::logic_error("表达式动作缺少操作数");
  }
  const auto value = operands_.back();
  operands_.pop_back();
  return value;
}

// 方案 §6.2 S07 与 §7.1。输入算术操作数，输出新临时量。
// 直接常量零触发警告（区间从除号起点到除数末词终点）；保留除法或取余，以便运行期仍能报告除零。
Translator::Value Translator::compute(QOp op, Value left, Value right, SourceRange anchor,
                                      std::optional<SourceRange> diag_range) {
  if ((op == QOp::Div || op == QOp::Mod) && left.operand.kind != O::Kind::None &&
      right.operand.kind == O::Kind::Const && right.operand.value == 0) {
    Diag diag;
    diag.code = diag_code::kKnownZeroDivisor;
    diag.severity = Severity::Warning;
    diag.range = diag_range.value_or(anchor);
    diag.message = "编译期已知除数为零";
    diagnostics_.report(std::move(diag));
  }
  if (poisoned_) return {};
  const auto dest = builder_.newtemp();
  return {dest, emit(anchor, op, left, right, dest)};
}

void Translator::binary(Frame& frame, SourceRange anchor) {
  const auto op = frame.op ? operation(frame.op->kind) : std::nullopt;
  if (frame.base == 0 || operands_.size() <= frame.base || !op) {
    if (!poisoned_) {
      throw std::logic_error(!op ? "语义动作缺少合法运算符" : "二元动作缺少左值、右值或运算符");
    }
    if (operands_.size() > frame.base) operands_.resize(frame.base);
    if (frame.base > 0 && operands_.size() >= frame.base) operands_[frame.base - 1] = {};
    return;
  }
  const auto right = take(frame);
  const auto left = operands_.back();
  SourceRange diag_range = anchor;
  if (frame.op->range.file == anchor.file && frame.op->range.begin.offset <= anchor.end.offset) {
    diag_range = SourceRange{frame.op->range.file, frame.op->range.begin, anchor.end};
  }
  operands_.back() = compute(*op, left, right, anchor, diag_range);
}

// 方案 §7.2，课件第 7 章拉链回填。输入条件产生式，建立其所属语句的真、假链。
// 关系式先登记真跳转，odd 先登记 Jz 假跳转，保持规范账本顺序。
void Translator::condition(bool odd, Frame& frame, SourceRange anchor) {
  if (poisoned_) return;
  if (frames_.size() < 2 || frames_[frames_.size() - 2].rule != N::Statement) {
    throw std::logic_error("条件动作缺少所属语句");
  }
  const auto statement = frames_.size() - 2;
  if (controls_.empty() || controls_.back().statement != statement) {
    controls_.push_back(Control{statement, {}, {}, {}, {}});
  }
  auto& item = control(statement);
  if (odd) {
    const auto value = compute(QOp::Odd, take(frame), {}, anchor);
    item.on_false = pending_jump(QOp::Jz, value, {}, anchor);
    item.on_true = pending_jump(QOp::Jmp, {}, {}, anchor);
  } else {
    const auto op = frame.op ? operation(frame.op->kind) : std::nullopt;
    if (!op) throw std::logic_error("比较动作缺少合法关系运算符");
    const auto right = take(frame);
    const auto left = take(frame);
    item.on_true = pending_jump(*op, left, right, anchor);
    item.on_false = pending_jump(QOp::Jmp, {}, {}, anchor);
  }
}

Translator::Control& Translator::control(std::size_t statement) {
  if (controls_.empty() || controls_.back().statement != statement) {
    throw std::logic_error("控制动作缺少对应的条件或循环");
  }
  return controls_.back();
}

// 方案 §7.2。输入 if/while 的边界动作，将链填到随后的指令。
// 循环回边的目标已知，直接发射；嵌套语句各自关闭自己的链。
void Translator::control_action(A id, SourceRange anchor) {
  if (poisoned_) return;
  if (id == A::IfElse && frames_.size() < 2) throw std::logic_error("else 缺少所属语句");
  const auto statement = frames_.size() - (id == A::IfElse ? 2U : 1U);
  if (id == A::WhileHead) {
    controls_.push_back(Control{statement, builder_.nextquad(), {}, {}, {}});
    return;
  }
  auto& item = control(statement);
  switch (id) {
    case A::IfThen:
    case A::WhileDo: patch(item.on_true, anchor); break;
    case A::IfElse:
      item.skip_else = pending_jump(QOp::Jmp, {}, {}, anchor);
      patch(item.on_false, anchor);
      break;
    case A::IfEnd:
      patch(item.skip_else ? *item.skip_else : item.on_false, anchor);
      controls_.pop_back();
      break;
    case A::WhileEnd:
      if (!item.loop_head) throw std::logic_error("循环结束动作缺少循环头");
      emit(anchor, QOp::Jmp, {}, {}, O::quad_index(*item.loop_head));
      patch(item.on_false, anchor);
      controls_.pop_back();
      break;
    default: throw std::logic_error("未知控制动作");
  }
}

void Translator::act(A id, SourceRange anchor, ProvId event_prov) {
  action_prov_ = record_action(anchor, event_prov, frames_.empty() ? nullptr : &frames_.back());
  if (frames_.empty()) {
    if (poisoned_) return;
    throw std::logic_error("语义动作不在产生式内");
  }
  auto& frame = frames_.back();
  switch (id) {
    case A::ProgramBegin:
    case A::ProcBegin: begin_scope(frame, anchor, action_prov_); break;
    case A::ProgramEnd:
    case A::ProcEnd: end_scope(frame, anchor); break;
    case A::DeclareConst:
    case A::DeclareVar:
    case A::DeclareParam: declare(id, frame); break;
    case A::BlockReady:
      if (procedures_.empty()) {
        if (!poisoned_) throw std::logic_error("块入口缺少作用域");
        break;
      }
      symbols_.block_ready();
      if (!poisoned_) {
        const auto proc = procedures_.back().symbol;
        emit(anchor, QOp::Enter, Value{O::sym(proc), symbols_.symbol(proc).prov});
      }
      break;
    case A::Assign:
    case A::Read: {
      const auto value = id == A::Assign ? take(frame) : Value{};
      if (!frame.ident || procedures_.empty()) {
        if (!poisoned_) throw std::logic_error("写入动作缺少目标或作用域");
        break;
      }
      const auto ref = symbols_.resolve(identifier(frame.ident->value, poisoned_), RefUse::Write,
                                        frame.ident->range, action_prov_);
      if (!ref) poison();
      if (!poisoned_) {
        const Value dest{O::sym(ref.symbol), frame.ident->prov, symbols_.symbol(ref.symbol).prov};
        emit(anchor, id == A::Assign ? QOp::Assign : QOp::Read, value, {}, dest);
      }
      break;
    }
    case A::Write: {
      const auto value = take(frame);
      if (!poisoned_) emit(anchor, QOp::Write, value);
      break;
    }
    case A::Argument: {
      const auto value = take(frame);
      for (std::size_t i = frames_.size() - 1; i > 0; --i) {
        auto& parent = frames_[i - 1];
        if (parent.rule == N::Statement) {
          parent.arguments.push_back(value);
          return;
        }
      }
      if (!poisoned_) throw std::logic_error("实参动作缺少调用语句");
      break;
    }
    case A::Call: call(frame, anchor); break;
    case A::LoadName: load_name(frame); break;
    case A::LoadInteger:
      if (frame.integer)
        operands_.emplace_back(O::constant(frame.integer->value), frame.integer->prov);
      else if (!poisoned_)
        throw std::logic_error("整数字面量动作缺少单词");
      break;
    case A::ApplySign:
      if (frame.op && frame.op->kind == K::Minus) {
        const auto value = take(frame);
        operands_.push_back(compute(QOp::Neg, value, {}, anchor));
      }
      break;
    case A::Additive:
    case A::Multiplicative: binary(frame, anchor); break;
    case A::Compare:
    case A::TestOdd: condition(id == A::TestOdd, frame, anchor); break;
    case A::IfThen:
    case A::IfElse:
    case A::IfEnd:
    case A::WhileHead:
    case A::WhileDo:
    case A::WhileEnd: control_action(id, anchor); break;
    default:
      if (!poisoned_) throw std::logic_error("未知语义动作");
      break;
  }
}

ProvId Translator::record(Stage stage, SourceRange range, std::initializer_list<ProvId> parents) {
  std::vector<ProvId> known;
  known.reserve(parents.size());
  for (auto id : parents) {
    if (id != kNoProv) known.push_back(id);
  }
  return registry_.add(stage, range, known);
}

// 契约 §7：先记已有事件编号（须为已登记的 Parse 记录），再记产生式的属性词。无直接属性的动作沿用最近单词。
ProvId Translator::record_action(SourceRange anchor, ProvId event_prov, const Frame* frame) {
  const auto ident = frame && frame->ident ? frame->ident->prov : kNoProv;
  const auto integer = frame && frame->integer ? frame->integer->prov : kNoProv;
  const auto op = frame && frame->op ? frame->op->prov : kNoProv;
  const auto fallback =
      ident == kNoProv && integer == kNoProv && op == kNoProv && !token_provenance_.empty()
          ? token_provenance_.back()
          : kNoProv;
  const auto upstream =
      registry_.contains(event_prov) && registry_.at(event_prov).stage == Stage::Parse
          ? event_prov
          : kNoProv;
  return record(Stage::Parse, anchor, {upstream, ident, integer, op, fallback});
}

// 契约 §7：每条四元式引用动作及操作数来源，并保留旧后端使用的锚点映射。
ProvId Translator::emit(SourceRange anchor, QOp op, Value a1, Value a2, Value res) {
  const auto prov = record(Stage::Quad, anchor,
                           {action_prov_, a1.origins[0], a1.origins[1], a2.origins[0],
                            a2.origins[1], res.origins[0], res.origins[1]});
  builder_.emit(op, a1.operand, a2.operand, res.operand, prov);
  procedures_.back().quads.push_back(prov);
  sources_.emplace(prov, anchor);
  return prov;
}

PatchList Translator::pending_jump(QOp op, Value left, Value right, SourceRange anchor) {
  const auto site = builder_.nextquad();
  return builder_.makelist(site, emit(anchor, op, left, right));
}

void Translator::patch(const PatchList& list, SourceRange anchor) {
  std::vector<ProvId> parents{action_prov_};
  for (auto site : list.sites()) parents.push_back(procedures_.back().quads.at(site));
  const auto prov = registry_.add(Stage::Parse, anchor, parents);
  builder_.backpatch(list, builder_.nextquad(), prov);
  sources_.emplace(prov, anchor);
}

Translation Translator::finish() const {
  if (poisoned_) return {};
  if (!closed_ || !frames_.empty() || !procedures_.empty()) {
    throw std::logic_error("翻译尚未收到完整程序");
  }
  return {true, builder_.finish_module(symbols_.symbols())};
}

}  // namespace pl0::ir
