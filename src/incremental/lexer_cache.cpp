// src/incremental/lexer_cache.cpp —— 行级增量词法缓存与公开 API。

#include "incremental.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../lex/lexer.hpp"
#include "../lex/name_table.hpp"

namespace pl0::incremental {
namespace {

struct LineInfo {
  std::size_t start = 0;
  std::size_t end = 0;   ///< 行内容结束（不含 \r/\n）
  std::size_t next = 0;  ///< 下一行起始偏移
};

std::vector<LineInfo> split_lines(std::string_view text) {
  std::vector<LineInfo> lines;
  std::size_t pos = 0;
  const std::size_t size = text.size();
  while (true) {
    std::size_t i = pos;
    while (i < size && text[i] != '\n' && text[i] != '\r') ++i;
    LineInfo info;
    info.start = pos;
    info.end = i;
    if (i >= size) {
      info.next = size;
      lines.push_back(info);
      break;
    }
    if (text[i] == '\r' && i + 1 < size && text[i + 1] == '\n') {
      info.next = i + 2;
    } else {
      info.next = i + 1;
    }
    lines.push_back(info);
    pos = info.next;
  }
  return lines;
}

std::size_t line_of_offset(const std::vector<LineInfo>& lines, std::size_t offset) {
  if (lines.empty()) return 0;
  for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
    if (offset < lines[i].next) return i;
  }
  return lines.size() - 1;
}

class LineDiagSink final : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

struct LineLex {
  std::vector<Token> tokens;
  std::vector<Diag> diags;
};

LineLex lex_line(std::string_view text, const LineInfo& line, std::size_t line_index) {
  const std::string_view content = text.substr(line.start, line.end - line.start);
  NameTable names;
  LineDiagSink sink;
  Lexer lexer(content, names, sink, 0);
  LineLex result;
  for (;;) {
    Token token = lexer.next();
    if (token.kind == TokenKind::Eof) break;
    token.range.file = 0;
    token.range.begin.offset += static_cast<std::uint32_t>(line.start);
    token.range.end.offset += static_cast<std::uint32_t>(line.start);
    token.range.begin.line += static_cast<std::uint32_t>(line_index);
    token.range.end.line += static_cast<std::uint32_t>(line_index);
    result.tokens.push_back(std::move(token));
  }
  for (Diag& diag : sink.items) {
    diag.range.file = 0;
    diag.range.begin.offset += static_cast<std::uint32_t>(line.start);
    diag.range.end.offset += static_cast<std::uint32_t>(line.start);
    diag.range.begin.line += static_cast<std::uint32_t>(line_index);
    diag.range.end.line += static_cast<std::uint32_t>(line_index);
    result.diags.push_back(std::move(diag));
  }
  return result;
}

Token make_eof_token(std::string_view text, const std::vector<LineInfo>& lines) {
  Token eof;
  eof.kind = TokenKind::Eof;
  eof.lexeme.clear();
  eof.value = 0;
  eof.prov = kNoProv;
  const std::size_t line_index = lines.empty() ? 0 : lines.size() - 1;
  const std::size_t start = lines.empty() ? 0 : lines[line_index].start;
  SourcePos pos;
  pos.line = static_cast<std::uint32_t>(line_index + 1);
  pos.col = static_cast<std::uint32_t>(text.size() - start + 1);
  pos.offset = static_cast<std::uint32_t>(text.size());
  eof.range = SourceRange{0, pos, pos};
  return eof;
}

Token shifted_token(const Token& token, std::int64_t delta_bytes, std::int64_t delta_lines) {
  Token out = token;
  out.range.begin.offset = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.begin.offset) + delta_bytes);
  out.range.end.offset = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.end.offset) + delta_bytes);
  out.range.begin.line = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.begin.line) + delta_lines);
  out.range.end.line = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.end.line) + delta_lines);
  return out;
}

Diag shifted_diag(const Diag& diag, std::int64_t delta_bytes, std::int64_t delta_lines) {
  Diag out = diag;
  out.range.begin.offset = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.begin.offset) + delta_bytes);
  out.range.end.offset = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.end.offset) + delta_bytes);
  out.range.begin.line = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.begin.line) + delta_lines);
  out.range.end.line = static_cast<std::uint32_t>(
      static_cast<std::int64_t>(out.range.end.line) + delta_lines);
  return out;
}

bool same_token_shape(const Token& left, const Token& right) {
  if (left.kind != right.kind || left.lexeme != right.lexeme) return false;
  if (left.kind != TokenKind::Ident && left.value != right.value) return false;
  if (left.range.file != right.range.file) return false;
  if (left.range.begin.line != right.range.begin.line ||
      left.range.begin.col != right.range.begin.col ||
      left.range.begin.offset != right.range.begin.offset ||
      left.range.end.line != right.range.end.line || left.range.end.col != right.range.end.col ||
      left.range.end.offset != right.range.end.offset) {
    return false;
  }
  return true;
}

bool same_diag_shape(const Diag& left, const Diag& right) {
  return left.code == right.code && left.severity == right.severity &&
         left.message == right.message && left.range.file == right.range.file &&
         left.range.begin.line == right.range.begin.line &&
         left.range.begin.col == right.range.begin.col &&
         left.range.begin.offset == right.range.begin.offset &&
         left.range.end.line == right.range.end.line &&
         left.range.end.col == right.range.end.col &&
         left.range.end.offset == right.range.end.offset;
}

}  // namespace

IncrementalDocument::IncrementalDocument(std::string source, Profile /*profile*/)
    : text_(std::move(source)) {
  rebuild_full(nullptr);
}

IncrementalDocument::~IncrementalDocument() = default;
IncrementalDocument::IncrementalDocument(IncrementalDocument&&) noexcept = default;
IncrementalDocument& IncrementalDocument::operator=(IncrementalDocument&&) noexcept = default;

void IncrementalDocument::full_lex(std::vector<Token>& tokens, std::vector<Diag>& lex_diags,
                                   std::vector<LineCache>& lines) const {
  tokens.clear();
  lex_diags.clear();
  lines.clear();
  NameTable names;
  LineDiagSink sink;
  Lexer lexer(text_, names, sink, 0);
  for (;;) {
    Token token = lexer.next();
    tokens.push_back(std::move(token));
    if (tokens.back().kind == TokenKind::Eof) break;
  }
  lex_diags = std::move(sink.items);

  const auto infos = split_lines(text_);
  lines.resize(infos.size());
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    if (tokens[i].kind == TokenKind::Eof) continue;
    std::size_t line_index = tokens[i].range.begin.line > 0
                                 ? static_cast<std::size_t>(tokens[i].range.begin.line - 1)
                                 : 0;
    if (line_index >= lines.size()) line_index = lines.empty() ? 0 : lines.size() - 1;
    CachedToken cached;
    cached.token = tokens[i];
    cached.index = i;
    cached.origin = kNoIndex;
    lines[line_index].tokens.push_back(std::move(cached));
  }
  for (const Diag& diag : lex_diags) {
    std::size_t line_index =
        diag.range.begin.line > 0 ? static_cast<std::size_t>(diag.range.begin.line - 1) : 0;
    if (line_index >= lines.size()) line_index = lines.empty() ? 0 : lines.size() - 1;
    lines[line_index].diags.push_back(diag);
  }
}

IncrementalDocument::LexOutcome IncrementalDocument::lex_incremental(
    const std::string& new_text, const TextEdit& edit) const {
  LexOutcome outcome;
  const std::string_view old_view = text_;
  const std::string_view new_view = new_text;
  const auto old_infos = split_lines(old_view);
  const auto new_infos = split_lines(new_view);
  if (old_infos.size() != lines_.size()) {
    // 状态不一致时按全量重扫（不参与语法增量的快速路径）。
    std::vector<Token> tokens;
    std::vector<Diag> lex_diags;
    full_lex(tokens, lex_diags, outcome.lines);
    outcome.tokens = std::move(tokens);
    outcome.diags = std::move(lex_diags);
    outcome.origins.assign(outcome.tokens.size(), kNoIndex);
    outcome.stats.fallback = true;
    return outcome;
  }
  const std::size_t old_size = old_view.size();
  const std::size_t new_size = new_view.size();
  const std::size_t edit_begin = std::min<std::size_t>(edit.begin_offset, old_size);
  const std::size_t edit_end = std::min<std::size_t>(edit.end_offset, old_size);
  const auto old_start_line = line_of_offset(old_infos, edit_begin);
  const auto old_end_line = line_of_offset(old_infos, edit_end);
  const std::int64_t delta_bytes = static_cast<std::int64_t>(new_size) -
                                   static_cast<std::int64_t>(old_size);
  const std::int64_t delta_lines = static_cast<std::int64_t>(new_infos.size()) -
                                   static_cast<std::int64_t>(old_infos.size());
  outcome.lines.resize(new_infos.size());

  // 编辑点之前的整行原样复用。
  for (std::size_t i = 0; i < old_start_line && i < outcome.lines.size(); ++i) {
    for (const CachedToken& cached : lines_[i].tokens) {
      CachedToken copy;
      copy.token = cached.token;
      copy.index = 0;
      copy.origin = cached.index;
      outcome.lines[i].tokens.push_back(std::move(copy));
    }
    outcome.lines[i].diags = lines_[i].diags;
  }

  for (std::size_t line_index = old_start_line; line_index < new_infos.size(); ++line_index) {
    LineLex scanned = lex_line(new_view, new_infos[line_index], line_index);
    ++outcome.stats.rescan_lines;
    outcome.stats.rescan_tokens += scanned.tokens.size();
    for (Token& token : scanned.tokens) {
      CachedToken cached;
      cached.token = std::move(token);
      cached.index = 0;
      cached.origin = kNoIndex;
      outcome.lines[line_index].tokens.push_back(std::move(cached));
    }
    outcome.lines[line_index].diags = std::move(scanned.diags);

    const std::int64_t old_line_value =
        static_cast<std::int64_t>(line_index) - delta_lines;
    if (old_line_value <= static_cast<std::int64_t>(old_end_line) || old_line_value < 0 ||
        static_cast<std::size_t>(old_line_value) >= lines_.size()) {
      continue;
    }
    const std::size_t old_line = static_cast<std::size_t>(old_line_value);
    const LineCache& cached_line = lines_[old_line];
    bool equal = cached_line.tokens.size() == outcome.lines[line_index].tokens.size() &&
                 cached_line.diags.size() == outcome.lines[line_index].diags.size();
    if (equal) {
      for (std::size_t k = 0; k < cached_line.tokens.size(); ++k) {
        const Token translated = shifted_token(cached_line.tokens[k].token, delta_bytes, delta_lines);
        if (!same_token_shape(translated, outcome.lines[line_index].tokens[k].token)) {
          equal = false;
          break;
        }
      }
    }
    if (equal) {
      for (std::size_t k = 0; k < cached_line.diags.size(); ++k) {
        const Diag translated = shifted_diag(cached_line.diags[k], delta_bytes, delta_lines);
        if (!same_diag_shape(translated, outcome.lines[line_index].diags[k])) {
          equal = false;
          break;
        }
      }
    }
    if (!equal) continue;

    // 本行重扫结果与旧缓存平移后完全一致：改用旧缓存并建立旧→新下标映射。
    outcome.lines[line_index].tokens.clear();
    outcome.lines[line_index].diags.clear();
    for (const CachedToken& cached : cached_line.tokens) {
      CachedToken copy;
      copy.token = shifted_token(cached.token, delta_bytes, delta_lines);
      copy.index = 0;
      copy.origin = cached.index;
      outcome.lines[line_index].tokens.push_back(std::move(copy));
    }
    for (const Diag& diag : cached_line.diags) {
      outcome.lines[line_index].diags.push_back(shifted_diag(diag, delta_bytes, delta_lines));
    }

    // 下一行起与旧缓存按偏移/行号平移后完全一致：后续行只平移，不再重扫。
    for (std::size_t j = line_index + 1; j < new_infos.size(); ++j) {
      const std::int64_t old_value = static_cast<std::int64_t>(j) - delta_lines;
      if (old_value < 0 || static_cast<std::size_t>(old_value) >= lines_.size()) break;
      const std::size_t old_index = static_cast<std::size_t>(old_value);
      for (const CachedToken& cached : lines_[old_index].tokens) {
        CachedToken copy;
        copy.token = shifted_token(cached.token, delta_bytes, delta_lines);
        copy.index = 0;
        copy.origin = cached.index;
        outcome.lines[j].tokens.push_back(std::move(copy));
        ++outcome.stats.reused_tokens;
      }
      for (const Diag& diag : lines_[old_index].diags) {
        outcome.lines[j].diags.push_back(shifted_diag(diag, delta_bytes, delta_lines));
      }
    }
    break;
  }

  // 统计前缀复用行数，并顺序分配新下标、建立旧→新下标映射。
  for (std::size_t i = 0; i < old_start_line && i < outcome.lines.size(); ++i) {
    outcome.stats.reused_tokens += outcome.lines[i].tokens.size();
  }
  for (LineCache& line : outcome.lines) {
    for (CachedToken& cached : line.tokens) {
      cached.index = outcome.tokens.size();
      if (cached.origin != kNoIndex) outcome.old_to_new[cached.origin] = cached.index;
      outcome.origins.push_back(cached.origin);
      outcome.tokens.push_back(cached.token);
    }
    for (const Diag& diag : line.diags) outcome.diags.push_back(diag);
  }

  const std::size_t old_eof_index = tokens_.empty() ? kNoIndex : tokens_.size() - 1;
  const Token eof = make_eof_token(new_view, new_infos);
  const std::size_t new_eof_index = outcome.tokens.size();
  outcome.tokens.push_back(eof);
  outcome.origins.push_back(kNoIndex);
  if (old_eof_index != kNoIndex) outcome.old_to_new[old_eof_index] = new_eof_index;

  // 统一按新顺序重新驻留标识符名，使 NameId 与全量词法一致。
  NameTable names;
  for (Token& token : outcome.tokens) {
    if (token.kind == TokenKind::Ident) {
      token.value = static_cast<std::int64_t>(names.intern(token.lexeme));
    }
  }
  return outcome;
}

EditStats IncrementalDocument::apply(const TextEdit& edit) {
  if (edit.begin_offset > edit.end_offset || edit.end_offset > text_.size()) {
    throw std::invalid_argument("增量编辑范围越界");
  }
  std::string new_text;
  new_text.reserve(text_.size() - (edit.end_offset - edit.begin_offset) + edit.text.size());
  new_text.append(text_.data(), edit.begin_offset);
  new_text.append(edit.text);
  new_text.append(text_.data() + edit.end_offset, text_.size() - edit.end_offset);

  LexOutcome outcome = lex_incremental(new_text, edit);
  EditStats stats = outcome.stats;
  bool incremental_ok = false;
  if (clean_ && outcome.diags.empty() && !outcome.tokens.empty() && !events_.empty() &&
      !outcome.old_to_new.empty()) {
    incremental_ok = try_incremental_syntax(outcome, new_text, stats);
  }
  if (incremental_ok) {
    text_ = std::move(new_text);
    tokens_ = std::move(outcome.tokens);
    lines_ = std::move(outcome.lines);
    diags_.clear();
    clean_ = true;
    return stats;
  }
  text_ = std::move(new_text);
  rebuild_full(&stats);
  return stats;
}

}  // namespace pl0::incremental
