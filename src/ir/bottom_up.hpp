#pragma once

#include <initializer_list>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "../explain/attribute_graph.hpp"
#include "../sema/symbol_table.hpp"
#include "quad_builder.hpp"

namespace pl0::ir {

struct Reduction {
  NontermId rule;
  std::size_t before;
  std::size_t after;
  SourceRange range;
  std::vector<ActionId> actions;
};

/// 读取规范事件的归约顺序。错误仅报告为对拍违规。
class BottomUpTranslator final : public EventSink, private DiagSink {
 public:
  explicit BottomUpTranslator(const NameTable& names, explain::AttributeGraph* graph = nullptr);
  void on_event(const Event& event) override;
  std::optional<Module> finish();
  const std::vector<PatchEntry>& ledger() const noexcept { return builder_.ledger(); }
  const std::vector<Reduction>& reductions() const noexcept { return reductions_; }
  const std::vector<explain::EventViolation>& violations() const noexcept { return violations_; }

 private:
  struct Attribute {
    Operand place;
    TokenKind op = TokenKind::Error;
    PatchList nextlist;
    PatchList truelist;
    PatchList falselist;
    PatchList skip_else;
    std::optional<std::uint32_t> first;
    std::vector<Operand> reversed_args;
  };

  struct Marker {
    ActionId action{};
    std::uint32_t quad = 0;
    PatchList nextlist;
    Operand place;
  };

  struct Shifted {
    Token token;
    std::optional<std::uint32_t> quad;
  };

  using Node = std::variant<Shifted, Marker, Attribute>;
  struct Frame {
    NontermId rule;
    std::size_t height;
    explain::SyntaxId syntax;
  };

  void report(Diag diag) override;
  void shift(const Token& token);
  void mark(ActionId action);
  void reduce(const Event& event);
  Attribute synthesize(NontermId rule);
  Attribute statement();
  void begin_scope(bool program, const Token& token);
  void end_scope(bool program, const Attribute& block);
  Operand compute(QOp op, Operand left, Operand right = {});
  PatchList pending(QOp op, Operand left = {}, Operand right = {});
  void patch(const PatchList& chain, std::uint32_t target, std::size_t chain_child,
             std::string_view name, std::optional<std::size_t> target_child = {},
             std::string_view target_name = "M.quad");
  Operand inherited_place() const;
  void trace_enter();
  void trace_shift(const Shifted& item);
  void trace_marker(const Marker& item);
  void trace_reduce(const Attribute& value);
  void trace_patch(const PatchEntry& entry, std::size_t chain_child, std::string_view name,
                   std::optional<std::size_t> target_child, std::string_view target_name);
  std::optional<explain::AttrId> child_attribute(std::size_t child, std::string_view name) const;
  explain::AttrId trace_value(explain::SyntaxId node, std::string_view name, std::string value,
                              std::string_view rule = {},
                              std::initializer_list<std::optional<explain::AttrId>> inputs = {});
  SymId bind(const Token& token, RefUse use);

  std::span<Node> rhs();
  const Shifted& shifted(std::size_t child);
  Attribute& attr(std::size_t child);
  const Marker& marker(std::size_t child);
  void reject(SourceRange range, std::string message);

  struct OffsetCursor {
    std::int32_t next = kFirstLocal;
    std::optional<explain::AttrId> previous;
  };

  explain::AttributeGraph* graph_;
  explain::SyntaxId next_syntax_ = 0;
  std::vector<explain::SyntaxId> trace_stack_;
  std::vector<OffsetCursor> offsets_;

  SymbolTable symbols_;
  QuadBuilder builder_;
  explain::EventValidator validator_;
  std::vector<SymId> procedures_;
  std::vector<Frame> frames_;
  std::vector<Node> stack_;
  std::vector<Reduction> reductions_;
  std::vector<explain::EventViolation> violations_;
  std::size_t sequence_ = 0;
  bool closed_ = false;
};

/// 比较四元式及符号表全部语义字段，忽略两条翻译路径各自的溯源号。
struct IrDifference {
  std::string message;
  SourceRange range{};
  ProvId prov = kNoProv;
};

std::optional<IrDifference> first_ir_difference(const Module& left, const Module& right);
bool same_ir(const Module& left, const Module& right);

}  // namespace pl0::ir
