#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "pl0/diag.hpp"
#include "pl0/instr.hpp"
#include "pl0/symbol.hpp"

namespace pl0 {

class NameTable;

enum class RefUse { Read, Write, Call };

struct Resolution {
  SymId symbol = kNoSym;
  std::int32_t level_diff = 0;

  explicit operator bool() const noexcept { return symbol != kNoSym; }
};

struct Reference {
  SourceRange range{};
  RefUse use = RefUse::Read;
  std::int32_t level_diff = 0;
  ProvId prov = kNoProv;
};

struct FailedBinding {
  SymId sym;
  SourceRange range;
  RefUse use;
  DiagCode code;
};

struct XrefEntry {
  SymId symbol;
  NameId name_id;
  std::string name;
  SymKind kind;
  std::int32_t level;
  std::optional<std::int32_t> offset;
  SourceRange decl;
  ProvId prov;
  std::vector<Reference> references;
};

/// 一次编译的语义 API。调用方持有本次编译的词法名字表和诊断接收器。
class SymbolTable {
 public:
  SymbolTable(const NameTable& names, DiagSink& diagnostics);

  SymId begin_program(NameId name, SourceRange range, ProvId prov = kNoProv);
  SymId declare_const(NameId name, std::int64_t value, SourceRange range, ProvId prov = kNoProv);
  SymId declare_var(NameId name, SourceRange range, ProvId prov = kNoProv);
  SymId begin_proc(NameId name, SourceRange range, ProvId prov = kNoProv);
  SymId declare_param(NameId name, SourceRange range, ProvId prov = kNoProv);
  std::int32_t block_ready();
  void end_proc();
  void end_program();

  Resolution resolve(NameId name, RefUse use, SourceRange range, ProvId prov = kNoProv);
  Resolution resolve_call(NameId name, std::size_t argc, SourceRange range, ProvId prov = kNoProv);

  /// 取单项时按 SymId 索引，引用可能在后续声明时失效。
  const Symbol& symbol(SymId id) const;
  /// 与 symbol() 一样，未知 SymId 抛出 std::out_of_range。
  bool hidden(SymId id) const;
  std::vector<Symbol> symbols() const;
  std::vector<XrefEntry> xref() const;
  std::span<const FailedBinding> failed_bindings() const noexcept { return failed_bindings_; }

 private:
  struct Record {
    Symbol symbol;
    std::vector<Reference> references;
    // 重复或受损过程头的隐藏恢复符号：作为恢复过程体所有者，不进父查找表、不进 xref、不做 S08 检查。
    bool hidden = false;
    // 记录该过程是否收到过来自过程体外部（含其内层过程外部）的调用尝试（包括 S06 实参错），用于抑制多余 S08。
    bool external_call_attempted = false;
  };

  struct Scope {
    // 自身过程符号的编号标识作用域；失败时用 kNoSym 保持恢复栈成对。
    SymId owner;
    std::int32_t next_offset = kFirstLocal;
    std::unordered_map<NameId, SymId> names;
    std::vector<SymId> declarations;
  };

  SymId declare(NameId name, SymKind kind, SourceRange range, ProvId prov);
  SymId append(Symbol symbol, bool hidden = false);
  SymId find(NameId name, std::size_t depth) const;
  bool inside_procedure(SymId proc) const noexcept;
  std::string_view spelling(NameId name) const;
  std::string_view suggest(std::string_view name) const;
  Resolution bind(NameId name, RefUse use, SourceRange range, ProvId prov,
                  std::optional<std::size_t> argc);
  void end_scope();
  void report(DiagCode code, Severity severity, SourceRange range, std::string message,
              std::string note = {});

  const NameTable& names_;
  DiagSink& diagnostics_;
  std::vector<Record> archive_;
  std::vector<Scope> scopes_;
  std::vector<FailedBinding> failed_bindings_;
};

}  // namespace pl0
