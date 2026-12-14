#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <vector>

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
  Translator(const Translator&) = delete;
  Translator& operator=(const Translator&) = delete;

  void on_event(const Event& event) override;
  Translation finish() const;

  /// 词法、语法和语义诊断经此接收器转发。Error 事件本身只标记恢复位置。
  DiagSink& diagnostics() noexcept { return diagnostics_; }
  const SymbolTable& symbols() const noexcept { return symbols_; }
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
  };

  struct Frame {
    NontermId rule;
    std::size_t base;
    std::optional<Leaf> ident;
    std::optional<Leaf> integer;
    std::optional<Leaf> op;
    std::vector<Operand> arguments;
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
  void accept_token(const Token& token);
  void act(ActionId id, SourceRange anchor);

  void begin_scope(Frame& frame, SourceRange anchor);
  void end_scope(Frame& frame, SourceRange anchor);
  void declare(ActionId action, const Frame& frame);
  void load_name(const Frame& frame);
  void call(const Frame& frame, SourceRange anchor);
  void binary(Frame& frame, SourceRange anchor);
  Operand take(const Frame& frame);
  Operand compute(QOp op, Operand left, Operand right, SourceRange anchor);

  void condition(bool odd, Frame& frame, SourceRange anchor);
  void control_action(ActionId id, SourceRange anchor);
  Control& control(std::size_t statement);
  PatchList pending_jump(QOp op, Operand left, Operand right, SourceRange anchor);
  void patch(const PatchList& list, SourceRange anchor);
  ProvId remember(SourceRange anchor);
  void emit(SourceRange anchor, QOp op, Operand a1 = {}, Operand a2 = {}, Operand res = {});

  Diagnostics diagnostics_;
  SymbolTable symbols_;
  QuadBuilder builder_;
  std::map<ProvId, SourceRange> sources_;
  std::vector<Frame> frames_;
  std::vector<Operand> operands_;
  std::vector<Control> controls_;
  std::vector<SymId> procedures_;
  bool poisoned_ = false;
  bool closed_ = false;
};

}  // namespace pl0::ir
