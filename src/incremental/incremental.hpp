#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../explain/event_tools.hpp"
#include "pl0/diag.hpp"
#include "pl0/profile.hpp"
#include "pl0/token.hpp"

namespace pl0::incremental {

/// 一次文本编辑：[begin_offset, end_offset) 替换为 text。
struct TextEdit {
  std::uint32_t begin_offset = 0;
  std::uint32_t end_offset = 0;
  std::string text;
};

/// 一次 apply 的增量统计。
struct EditStats {
  std::size_t rescan_lines = 0;      ///< 实际重新词法扫描的行数
  std::size_t rescan_tokens = 0;     ///< 重新扫描得到的非 EOF 单词数
  std::size_t reused_tokens = 0;     ///< 从旧缓存平移复用的非 EOF 单词数
  std::uint32_t reparse_begin_offset = 0;  ///< 局部语法重分析源码起止偏移
  std::uint32_t reparse_end_offset = 0;
  std::size_t reparsed_tokens = 0;   ///< 局部语法重分析覆盖的单词数
  bool fallback = false;             ///< 是否退回全量词法 + 语法分析
};

/// 增量词法缓存 + 语句级增量语法分析文档。
///
/// 与全量 `Lexer + RecursiveDescentParser` 的 tokens / events / 诊断逐项等价；
/// 遇到子分析语法错误、边界单词变化、跨 procedure 首部或原文档已有错误时，
/// 安全退回全量分析并累计 fallback。
class IncrementalDocument {
 public:
  explicit IncrementalDocument(std::string source, Profile profile = Profile::Basic);
  ~IncrementalDocument();
  IncrementalDocument(IncrementalDocument&&) noexcept;
  IncrementalDocument& operator=(IncrementalDocument&&) noexcept;
  IncrementalDocument(const IncrementalDocument&) = delete;
  IncrementalDocument& operator=(const IncrementalDocument&) = delete;

  EditStats apply(const TextEdit& edit);
  const std::vector<Token>& tokens() const { return tokens_; }
  const std::vector<explain::RecordedEvent>& events() const { return events_; }
  const std::vector<Diag>& syntax_diags() const { return diags_; }
  const std::string& text() const { return text_; }

 private:
  static constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);

  struct CachedToken {
    Token token;
    std::size_t index = 0;       ///< 在当前 tokens_ 中的下标
    std::size_t origin = kNoIndex;  ///< 仅本次 lex 输出使用：旧 tokens_ 下标
  };

  struct LineCache {
    std::vector<CachedToken> tokens;
    std::vector<Diag> diags;
  };

  struct LexOutcome {
    std::vector<Token> tokens;            ///< 含 EOF
    std::vector<Diag> diags;              ///< 纯词法诊断（按行序）
    std::vector<LineCache> lines;
    std::vector<std::size_t> origins;     ///< 与 tokens 等长；新扫单词为 kNoIndex
    std::map<std::size_t, std::size_t> old_to_new;  ///< 旧 token 下标（含 EOF）→ 新下标
    EditStats stats;
  };

  struct GoodNode {
    NontermId rule = NontermId::Prog;
    std::size_t event_begin = 0;
    std::size_t event_end = 0;
    std::size_t first_token = 0;
    std::size_t last_token = 0;
  };

  LexOutcome lex_incremental(const std::string& new_text, const TextEdit& edit) const;
  bool try_incremental_syntax(const LexOutcome& outcome, const std::string& new_text,
                              EditStats& stats);
  void rebuild_full(EditStats* stats);
  void full_lex(std::vector<Token>& tokens, std::vector<Diag>& lex_diags,
                std::vector<LineCache>& lines) const;
  void full_parse(const std::vector<Token>& tokens, std::vector<Diag>& parser_diags,
                  std::vector<explain::RecordedEvent>& events) const;

  std::string text_;
  std::vector<Token> tokens_;
  std::vector<explain::RecordedEvent> events_;
  std::vector<Diag> diags_;
  std::vector<LineCache> lines_;
  bool clean_ = true;
};

}  // namespace pl0::incremental
