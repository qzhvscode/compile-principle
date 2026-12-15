// C− 事件驱动翻译器：消费 C-1 规范事件流，完成延迟取值、语义检查与四元式生成。负责人 B。
// 依赖方向：依赖 src/ir（QuadBuilder/PatchList）、src/explain（ProvRegistry）与 include/pl0，
// 严禁依赖 src/sema 与 src/pipeline。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <vector>

#include "../explain/prov_registry.hpp"
#include "../ir/quad_builder.hpp"
#include "pl0/cminus_event.hpp"
#include "pl0/quad.hpp"
#include "sema.hpp"

namespace pl0::cminus {

/// C− 翻译产物：无 Error/Fatal 诊断时 executable 为 true 且返回共享 Module。
struct CMinusTranslation {
  bool executable = false;
  std::optional<Module> module;
};

/// 消费 C− 规范解析事件，产出兼容 C-2 契约的共享 Module。每个实例处理一个程序。
class CMinusTranslator final : public EventSink {
 public:
  CMinusTranslator(const NameTable& names, DiagSink& sink);
  CMinusTranslator(const NameTable& names, DiagSink& sink, explain::ProvRegistry& registry);
  CMinusTranslator(const CMinusTranslator&) = delete;
  CMinusTranslator& operator=(const CMinusTranslator&) = delete;

  void on_event(const Event& event) override;
  CMinusTranslation finish() const;

  /// 词法、语法与语义诊断经此接收器转发（Error/Fatal 会触发中毒停发四元式）。
  DiagSink& diagnostics() noexcept { return diagnostics_; }
  const CMinusSema& sema() const noexcept { return sema_; }
  const explain::ProvRegistry& registry() const noexcept { return registry_; }
  const std::vector<ir::PatchEntry>& ledger() const noexcept { return builder_.ledger(); }
  const std::map<ProvId, SourceRange>& sources() const noexcept { return sources_; }

 private:
  class Diagnostics final : public DiagSink {
   public:
    Diagnostics(CMinusTranslator& owner, DiagSink& sink) : owner_(owner), sink_(sink) {}
    void report(Diag diag) override;

   private:
    CMinusTranslator& owner_;
    DiagSink& sink_;
  };

  struct Leaf {
    TokenKind kind = TokenKind::Eof;
    std::int64_t value = 0;
    SourceRange range{};
    ProvId prov = kNoProv;
  };

  /// 延迟取值的位置描述（用于 Expression -> SimpleExpression AssignTail 零回溯）。
  enum class PlaceKind : std::uint8_t {
    RValue,        ///< 已求值标量 Operand（Const / Temp）
    ScalarSym,     ///< 标量符号（Var / Param），尚未强制加载
    ArrayElem,     ///< 全局/局部数组元素：(Array SymId, idx Operand)
    RefParamElem,  ///< 数组形参元素：(RefParam SymId, idx Operand)
    ArrayBase,     ///< 数组名本身（Array 或 RefParam）
    FuncRef,       ///< 函数或内置函数名（仅作报错区分）
    VoidVal,       ///< void 函数调用结果
    ErrorVal,      ///< 错误占位，抑制级联报错
  };

  struct PendingCompare {
    QOp jump_op = QOp::JEq;
    Operand lhs{};
    Operand rhs{};
    std::array<ProvId, 2> lhs_origins{kNoProv, kNoProv};
    std::array<ProvId, 2> rhs_origins{kNoProv, kNoProv};
    SourceRange range{};
    ProvId action_prov = kNoProv;
  };

  struct ExprVal {
    PlaceKind kind = PlaceKind::ErrorVal;
    TypeKind type = TypeKind::Error;
    SymId sym = kNoSym;
    BuiltinKind builtin = BuiltinKind::None;
    Operand operand{};
    std::optional<std::int64_t> const_val;
    std::array<ProvId, 2> origins{kNoProv, kNoProv};
    SourceRange range{};
    std::optional<PendingCompare> pending_compare;
  };

  struct Frame {
    CmNontermId rule = CmNontermId::Program;
    std::size_t value_base = 0;
    std::optional<Leaf> ident;
    std::optional<Leaf> integer;
    std::optional<Leaf> type_tok;
    std::optional<Leaf> op_tok;
    std::vector<ExprVal> arguments;
    bool damaged = false;
    bool opened_function = false;
    bool pushed_block = false;
    bool guaranteed_return = false;
    bool then_returns = false;
    bool has_else = false;
    bool else_returns = false;
    bool body_returns = false;
    bool damaged_args = false;
  };

  struct Control {
    std::size_t frame_index = 0;
    std::optional<std::uint32_t> loop_head;
    ir::PatchList on_true;
    ir::PatchList on_false;
    std::optional<ir::PatchList> skip_else;
  };

  struct ActiveIrFunction {
    SymId symbol = kNoSym;
    SourceRange decl_range{};
    ir::PatchList return_exits;
    bool ir_open = false;
  };

  void poison();
  void enter(CmNontermId rule, SourceRange range);
  void leave(CmNontermId rule, SourceRange range);
  void pop_frame(SourceRange range);
  void accept_token(const Token& token);
  void act(CmActionId id, SourceRange anchor, ProvId event_prov);

  // 声明与作用域动作
  void act_program_begin(SourceRange anchor, ProvId action_prov);
  void act_program_end(SourceRange anchor, ProvId action_prov);
  void act_var_decl(bool is_array, SourceRange anchor, ProvId action_prov);
  void act_fun_begin(SourceRange anchor, ProvId action_prov);
  void act_param(bool is_array, SourceRange anchor, ProvId action_prov);
  void act_fun_body(SourceRange anchor, ProvId action_prov);
  void act_fun_end(SourceRange anchor, ProvId action_prov);
  void act_block_begin();
  void act_block_end();

  // 表达式与延迟取值动作
  void act_load_num(SourceRange anchor);
  void act_load_var(SourceRange anchor);
  void act_load_elem(SourceRange anchor, ProvId action_prov);
  void act_argument(SourceRange anchor, ProvId action_prov);
  void act_call(SourceRange anchor, ProvId action_prov);
  void act_binary(bool multiplicative, SourceRange anchor, ProvId action_prov);
  void act_compare(SourceRange anchor, ProvId action_prov);
  void act_assign(SourceRange anchor, ProvId action_prov);
  void act_expr_stmt();

  // 控制流与返回动作
  void act_if_then(SourceRange anchor, ProvId action_prov);
  void act_if_else(SourceRange anchor, ProvId action_prov);
  void act_if_end(SourceRange anchor, ProvId action_prov);
  void act_while_head();
  void act_while_do(SourceRange anchor, ProvId action_prov);
  void act_while_end(SourceRange anchor, ProvId action_prov);
  void act_return(bool with_value, SourceRange anchor, ProvId action_prov);

  // 辅助工具
  const Frame* find_ancestor(std::initializer_list<CmNontermId> rules) const;
  std::optional<Leaf> find_ident_in(std::initializer_list<CmNontermId> rules) const;
  std::optional<Leaf> find_type_in(std::initializer_list<CmNontermId> rules) const;
  bool is_direct_branch_condition() const;
  ExprVal pop_value();
  ExprVal materialize_int(ExprVal val, SourceRange anchor, ProvId action_prov);
  void materialize_top_if_needed(SourceRange anchor);
  void emit_condition_jumps(ExprVal cond, Control& ctrl, SourceRange anchor, ProvId action_prov);
  Control* find_control(std::size_t frame_index);
  void remove_control(std::size_t frame_index);

  ProvId record(Stage stage, SourceRange range, std::initializer_list<ProvId> parents);
  ProvId record_action(SourceRange anchor, ProvId event_prov);
  ProvId emit(SourceRange range, QOp op, Operand a1, Operand a2, Operand res,
              std::initializer_list<ProvId> parents);
  ir::PatchList emit_pending_jump(SourceRange range, QOp op, Operand a1, Operand a2,
                                  std::initializer_list<ProvId> parents, ProvId action_prov);
  void backpatch_here(const ir::PatchList& list, SourceRange anchor, ProvId action_prov);
  void append_return_exit(ir::PatchList jump, ProvId action_prov);

  std::optional<explain::ProvRegistry> owned_registry_;
  explain::ProvRegistry& registry_;
  Diagnostics diagnostics_;
  CMinusSema sema_;
  ir::QuadBuilder builder_;
  std::vector<Frame> frames_;
  std::vector<ExprVal> values_;
  std::vector<Control> controls_;
  std::optional<ActiveIrFunction> active_fn_;
  std::map<ProvId, SourceRange> sources_;
  std::vector<ProvId> token_provs_;
  bool poisoned_ = false;
  bool program_started_ = false;
  bool program_finished_ = false;
  bool root_ir_open_ = false;
  std::optional<Module> finished_module_;
};

}  // namespace pl0::cminus
