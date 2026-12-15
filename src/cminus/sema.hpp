// C− 分层符号表、帧布局与语义检查。负责人 B。
// 依赖方向：仅依赖 include/pl0 与 src/lex/name_table，不依赖 src/sema 或 src/pipeline。
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../lex/name_table.hpp"
#include "pl0/diag.hpp"
#include "pl0/instr.hpp"
#include "pl0/symbol.hpp"

namespace pl0::cminus {

/// C− 静态类型分类。
enum class TypeKind : std::uint8_t { Int, Void, IntArray, Error };

/// C− 全局作用域预置的内置函数。
enum class BuiltinKind : std::uint8_t { None, Input, Output };

/// 名字查找结果：普通符号、内置函数或未找到。
struct LookupResult {
  SymId sym = kNoSym;
  BuiltinKind builtin = BuiltinKind::None;

  bool found() const noexcept { return sym != kNoSym || builtin != BuiltinKind::None; }
};

/// C− 符号表与语义检查器（课件第 7–8 章分层符号表与静态语义检查）。
class CMinusSema {
 public:
  CMinusSema(const NameTable& names, DiagSink& diagnostics);

  /// 创建合成主程序符号 s0 并开启全局第 0 层作用域（预置 input / output）。
  SymId begin_program(SourceRange range, ProvId prov = kNoProv);
  /// 结束程序并校验最后一个全局声明是否为 void main(void)，返回 main 的 SymId。
  SymId finish_program(SourceRange anchor);

  /// 在当前作用域声明标量变量；在全局时归属 s0，在函数内时分配在当前函数帧内。
  SymId declare_var(NameId name, TypeKind type, SourceRange range, ProvId prov = kNoProv);
  /// 在当前作用域声明一维定长数组（0 起，element_size = 1）。
  SymId declare_array(NameId name, TypeKind type, std::int64_t length, SourceRange range,
                      ProvId prov = kNoProv);

  /// 在全局第 0 层声明函数并开启函数体第 1 层作用域。
  SymId begin_function(NameId name, TypeKind return_type, SourceRange range, ProvId prov = kNoProv);
  /// 在当前函数形参区声明值参（Param）或数组形参（RefParam）。
  SymId declare_param(NameId name, TypeKind type, bool is_array, SourceRange range,
                      ProvId prov = kNoProv);
  /// 进入复合语句块；函数最外层块复用形参作用域返回 false，嵌套块压入新作用域返回 true。
  bool enter_block();
  /// 退出复合语句块；仅当 enter_block 返回 true 时弹出内层词法作用域。
  void leave_block(bool pushed_scope);
  /// 结算当前函数帧大小并弹出函数作用域。
  void end_function();

  /// 自内向外查找名字；未声明时报告 E3001 并给出拼写建议。
  LookupResult lookup(NameId name, SourceRange range);

  /// 统一通过共享 DiagSink 上报诊断。
  void report(DiagCode code, Severity severity, SourceRange range, std::string message,
              std::vector<std::string> notes = {});

  std::string_view spelling(NameId name) const;
  const Symbol& symbol(SymId id) const { return symbols_.at(id); }
  const std::vector<Symbol>& symbols() const noexcept { return symbols_; }

  bool in_function() const noexcept { return current_fn_.has_value(); }
  SymId current_function() const noexcept { return current_fn_ ? current_fn_->owner : kNoSym; }
  TypeKind current_return_type() const noexcept {
    return current_fn_ ? current_fn_->return_type : TypeKind::Void;
  }

 private:
  struct Entry {
    SymId sym = kNoSym;
    BuiltinKind builtin = BuiltinKind::None;
    SourceRange decl{};
    bool has_decl = false;
  };

  struct LexScope {
    std::unordered_map<std::string, Entry> bindings;
    std::vector<std::string> order;
  };

  struct ActiveFunction {
    SymId owner = kNoSym;
    TypeKind return_type = TypeKind::Void;
    std::int32_t next_offset = kFirstLocal;
    bool pending_top_block = false;
  };

  struct GlobalDecl {
    bool present = false;
    bool is_function = false;
    SymId sym = kNoSym;
    std::string name;
    TypeKind return_type = TypeKind::Void;
    std::size_t param_count = 0;
    SourceRange range{};
  };

  SymId append_symbol(Symbol sym);
  bool check_and_insert(const std::string& text, Entry entry, SourceRange range);
  std::optional<std::string> suggest_name(std::string_view target) const;

  const NameTable& names_;
  DiagSink& diagnostics_;
  std::vector<Symbol> symbols_;
  std::vector<LexScope> scopes_;
  std::optional<ActiveFunction> current_fn_;
  std::int32_t global_offset_ = kFirstLocal;
  GlobalDecl last_global_{};
};

}  // namespace pl0::cminus
