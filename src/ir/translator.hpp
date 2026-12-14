#pragma once

#include <array>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <optional>
#include <vector>

#include "../explain/prov_registry.hpp"
#include "../sema/symbol_table.hpp"
#include "pl0/event.hpp"
#include "quad_builder.hpp"

namespace pl0::ir {

struct Translation {
  bool executable = false;
  std::optional<Module> module;
};

/// 将规范解析事件翻译为未优化的 Module。每个实例接收一个程序。
class Translator final : public EventSink {
 public:
  Translator(const NameTable& names, DiagSink& sink);
  /// 使用外部 ProvRegistry；外部注册表的生命周期须长于本 Translator，同一次编译共用同一注册表。
  Translator(const NameTable& names, DiagSink& sink, explain::ProvRegistry& registry);
  Translator(const Translator&) = delete;
  Translator& operator=(const Translator&) = delete;

  void on_event(const Event& event) override;
  Translation finish() const;

  /// 词法、语法和语义诊断经此接收器转发。Error 事件本身只标记恢复位置。
  DiagSink& diagnostics() noexcept { return diagnostics_; }
  const SymbolTable& symbols() const noexcept { return symbols_; }
  const explain::ProvRegistry& registry() const noexcept { return registry_; }
  const std::vector<PatchEntry>& ledger() const noexcept { return builder_.ledger(); }
  const std::map<ProvId, SourceRange>& sources() const noexcept { return sources_; }

 private:
  class Diagnostics final : public DiagSink {
   public:
    Diagnostics(Translator& translator, DiagSink& sink) : translator_(translator), sink_(sink) {}
    void report(Diag diag) override;

   private:
    Translator& translator_;
    DiagSink& sink_;
  };

  struct Leaf {
    TokenKind kind;
    std::int64_t value;
    SourceRange range;
    ProvId prov;
  };

  struct Value {
    Operand operand;
    std::array<ProvId, 2> origins;
    /// 允许从裸 Operand 隐式构造，仅用于无来源的回边 QuadIndex 等无独立溯源操作数。
    Value(Operand value = {}, ProvId first = kNoProv, ProvId second = kNoProv)
        : operand(value), origins{first, second} {}
  };

  struct Procedure {
    SymId symbol;
    std::vector<ProvId> quads;
  };

  struct Frame {
    NontermId rule;
    std::size_t base;
    std::optional<Leaf> ident;
    std::optional<Leaf> integer;
    std::optional<Leaf> op;
    std::vector<Value> arguments;
    bool damaged = false;
    bool opened_scope = false;
    bool damaged_arguments = false;
  };

  struct Control {
    std::size_t statement;
    std::optional<std::uint32_t> loop_head;
    PatchList on_true;
    PatchList on_false;
    std::optional<PatchList> skip_else;
  };

  void poison();
  void enter(NontermId rule, SourceRange range);
  void leave(NontermId rule, SourceRange range);
  void pop_frame(SourceRange range);
  void accept_token(const Token& token);
  void act(ActionId id, SourceRange anchor, ProvId event_prov);

  void begin_scope(Frame& frame, SourceRange anchor, ProvId action);
  void end_scope(Frame& frame, SourceRange anchor);
  void declare(ActionId action, const Frame& frame);
  void load_name(const Frame& frame);
  void call(const Frame& frame, SourceRange anchor);
  void binary(Frame& frame, SourceRange anchor);
  Value take(const Frame& frame);
  Value compute(QOp op, Value left, Value right, SourceRange anchor,
                std::optional<SourceRange> diag_range = std::nullopt);

  void condition(bool odd, Frame& frame, SourceRange anchor);
  void control_action(ActionId id, SourceRange anchor);
  Control& control(std::size_t statement);
  PatchList pending_jump(QOp op, Value left, Value right, SourceRange anchor);
  void patch(const PatchList& list, SourceRange anchor);
  ProvId record(Stage stage, SourceRange range, std::initializer_list<ProvId> parents);
  ProvId record_action(SourceRange anchor, ProvId event_prov, const Frame* frame);
  ProvId emit(SourceRange anchor, QOp op, Value a1 = {}, Value a2 = {}, Value res = {});

  std::optional<explain::ProvRegistry> owned_registry_;
  explain::ProvRegistry& registry_;
  Diagnostics diagnostics_;
  SymbolTable symbols_;
  QuadBuilder builder_;
  std::map<ProvId, SourceRange> sources_;
  std::vector<Frame> frames_;
  std::vector<Value> operands_;
  std::vector<ProvId> token_provenance_;
  std::vector<Control> controls_;
  std::vector<Procedure> procedures_;
  ProvId action_prov_ = kNoProv;
  bool poisoned_ = false;
  bool closed_ = false;
};

}  // namespace pl0::ir
