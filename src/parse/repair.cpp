// src/parse/repair.cpp —— 代价最小错误修复（独创点⑩）。

#include "repair.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <utility>

#include "../lex/lexer.hpp"
#include "../lex/name_table.hpp"
#include "pl0/diag.hpp"
#include "pl0/parser_engine.hpp"
#include "recursive_descent.hpp"

namespace pl0::parse {
namespace {

using K = TokenKind;

/// 收集诊断的接收器。
class Collector final : public DiagSink {
 public:
  void report(Diag diag) override {
    if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) {
      ++errors;
      if (errors == 1) first = diag;
    }
  }
  int errors = 0;
  Diag first;
};

/// TokenStream 的最小适配器（词法器按需出词）。
class LexerStream final : public TokenStream {
 public:
  explicit LexerStream(Lexer& lexer) : lexer_(lexer) {}
  Token next() override { return lexer_.next(); }

 private:
  Lexer& lexer_;
};

/// 候选终结符表：插入/替换时用。带词面的都是能直接写进源码的终结符。
struct Vocab {
  TokenKind kind;
  const char* text;
};

constexpr std::array kVocabulary{
    Vocab{K::KwProgram, "program"}, Vocab{K::KwConst, "const"},
    Vocab{K::KwVar, "var"},         Vocab{K::KwProcedure, "procedure"},
    Vocab{K::KwBegin, "begin"},     Vocab{K::KwEnd, "end"},
    Vocab{K::KwIf, "if"},           Vocab{K::KwThen, "then"},
    Vocab{K::KwElse, "else"},       Vocab{K::KwWhile, "while"},
    Vocab{K::KwDo, "do"},           Vocab{K::KwCall, "call"},
    Vocab{K::KwRead, "read"},       Vocab{K::KwWrite, "write"},
    Vocab{K::KwOdd, "odd"},         Vocab{K::Semicolon, ";"},
    Vocab{K::Comma, ","},           Vocab{K::LParen, "("},
    Vocab{K::RParen, ")"},          Vocab{K::Assign, ":="},
    Vocab{K::Eq, "="},              Vocab{K::Ne, "<>"},
    Vocab{K::Lt, "<"},              Vocab{K::Le, "<="},
    Vocab{K::Gt, ">"},              Vocab{K::Ge, ">="},
    Vocab{K::Plus, "+"},            Vocab{K::Minus, "-"},
    Vocab{K::Star, "*"},            Vocab{K::Slash, "/"},
    Vocab{K::Integer, "0"},         Vocab{K::Ident, "x"},
};

/// 插入/替换时的空格保护：紧挨着非空白字符就补一个空格，
/// 免得把 `:` 和 `=` 粘成 `:=`、把 `a` 和 `b` 粘成 `ab`。
std::string padded(const std::string& source, std::uint32_t begin, std::uint32_t end,
                   bool insert_mode, const std::string& text) {
  std::string out;
  if (begin > 0 && !std::isspace(static_cast<unsigned char>(source[begin - 1]))) out += ' ';
  out += text;
  const std::size_t probe = insert_mode ? begin : end;
  if (probe < source.size() && !std::isspace(static_cast<unsigned char>(source[probe]))) out += ' ';
  return out;
}

std::string apply(const std::string& source, std::uint32_t begin, std::uint32_t end,
                  const std::string& text) {
  std::string out = source.substr(0, begin);
  out += text;
  out += source.substr(end);
  return out;
}

/// 字节偏移 → 行列（1 起），用于打印和报告。
void line_col_of(const std::string& source, std::uint32_t offset, std::uint32_t& line,
                 std::uint32_t& col) {
  line = 1;
  col = 1;
  const std::uint32_t limit = std::min<std::uint32_t>(offset, static_cast<std::uint32_t>(source.size()));
  for (std::uint32_t i = 0; i < limit; ++i) {
    if (source[i] == '\n') {
      ++line;
      col = 1;
    } else {
      ++col;
    }
  }
}

/// 一个待打分的候选编辑。
struct Candidate {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::string text;
  bool insert = false;
  int cost = 0;
  std::string description;
};

std::vector<Candidate> candidates_near(const std::string& source, std::uint32_t error_offset,
                                       std::size_t window) {
  // 1. 切词（只要偏移，不要属性值）。
  struct Span {
    std::uint32_t begin;
    std::uint32_t end;
  };
  std::vector<Span> spans;
  {
    NameTable names;
    Collector diags;
    Lexer lexer(source, names, diags);
    for (;;) {
      const Token token = lexer.next();
      if (token.kind == K::Eof) break;
      spans.push_back(Span{token.range.begin.offset, token.range.end.offset});
    }
  }

  // 2. 定位错误落在哪个单词附近。
  std::size_t anchor = spans.size();
  for (std::size_t i = 0; i < spans.size(); ++i) {
    if (spans[i].end > error_offset) {
      anchor = i;
      break;
    }
  }
  const std::size_t low = anchor > window ? anchor - window : 0;
  const std::size_t high = std::min(spans.size(), anchor + window + 1);

  std::vector<Candidate> out;
  for (std::size_t i = low; i <= high; ++i) {
    const std::uint32_t insert_at = i < spans.size() ? spans[i].begin
                                                     : static_cast<std::uint32_t>(source.size());
    for (const Vocab& item : kVocabulary) {
      // 插入
      Candidate insert;
      insert.begin = insert_at;
      insert.end = insert_at;
      insert.insert = true;
      insert.cost = 1;
      insert.text = padded(source, insert_at, insert_at, true, item.text);
      insert.description = std::string("插入 '") + item.text + "'";
      out.push_back(std::move(insert));

      if (i >= spans.size()) continue;
      // 替换
      Candidate replace;
      replace.begin = spans[i].begin;
      replace.end = spans[i].end;
      replace.cost = 2;
      replace.text = padded(source, spans[i].begin, spans[i].end, false, item.text);
      replace.description = std::string("把第 ") + std::to_string(i + 1) + " 个单词换成 '" +
                            item.text + "'";
      out.push_back(std::move(replace));
    }
    if (i < spans.size()) {
      // 删除
      Candidate erase;
      erase.begin = spans[i].begin;
      erase.end = spans[i].end;
      erase.cost = 3;
      erase.text.clear();
      erase.description = std::string("删除第 ") + std::to_string(i + 1) + " 个单词";
      out.push_back(std::move(erase));
    }
  }
  return out;
}

/// 打分并生成建议（单步）。
std::vector<RepairSuggestion> one_step(const std::string& source, const SyntaxCheck& base,
                                       const RepairOptions& options) {
  std::vector<RepairSuggestion> out;
  std::set<std::string> seen;
  for (const Candidate& candidate : candidates_near(source, base.first_error, options.window)) {
    const std::string repaired = apply(source, candidate.begin, candidate.end, candidate.text);
    if (repaired == source || !seen.insert(repaired).second) continue;
    const SyntaxCheck check = syntax_check(repaired);
    // 只保留「确实变好」的候选：错误更少，或者错误同样多但走得更远。
    const bool better = check.errors < base.errors ||
                        (check.errors == base.errors && check.tokens > base.tokens);
    if (!better) continue;

    RepairSuggestion suggestion;
    suggestion.cost = candidate.cost;
    suggestion.remaining_errors = check.errors;
    suggestion.tokens_advanced = check.tokens;
    suggestion.source = repaired;

    RepairEdit edit;
    edit.kind = candidate.insert ? RepairEdit::Kind::Insert
                                 : (candidate.text.empty() ? RepairEdit::Kind::Delete
                                                           : RepairEdit::Kind::Replace);
    edit.begin = candidate.begin;
    edit.end = candidate.end;
    edit.text = candidate.text;
    edit.description = candidate.description;
    line_col_of(source, candidate.begin, edit.line, edit.col);
    suggestion.edits.push_back(std::move(edit));

    suggestion.summary = "第 " + std::to_string(suggestion.edits.front().line) + " 行第 " +
                         std::to_string(suggestion.edits.front().col) + " 列" +
                         suggestion.edits.front().description;
    if (check.errors == 0) suggestion.summary += "，改完即无错误";
    out.push_back(std::move(suggestion));
  }

  std::sort(out.begin(), out.end(), [](const RepairSuggestion& left, const RepairSuggestion& right) {
    if (left.remaining_errors != right.remaining_errors) {
      return left.remaining_errors < right.remaining_errors;
    }
    if (left.cost != right.cost) return left.cost < right.cost;
    return left.tokens_advanced > right.tokens_advanced;
  });
  return out;
}

}  // namespace

SyntaxCheck syntax_check(std::string_view source) {
  NameTable names;
  Collector diags;
  Lexer lexer(source, names, diags);
  LexerStream stream(lexer);
  RecursiveDescentParser parser;
  struct Ignore final : EventSink {
    void on_event(const Event&) override {}
  } sink;
  parser.parse(stream, sink, diags);

  SyntaxCheck check;
  check.errors = diags.errors;
  if (diags.errors > 0) {
    check.first_error = diags.first.range.begin.offset;
    check.code = diags.first.code;
    check.message = diags.first.message;
    // 「走多远」用第一条错误之前的单词数衡量（与位置单调对应）。
    NameTable names2;
    Collector diags2;
    Lexer counter(source, names2, diags2);
    for (;;) {
      const Token token = counter.next();
      if (token.kind == K::Eof) break;
      if (token.range.begin.offset >= check.first_error) break;
      ++check.tokens;
    }
  } else {
    check.tokens = source.size();  // 无错：视为走到最后
  }
  return check;
}

std::vector<RepairSuggestion> suggest_repairs(std::string_view source,
                                              const RepairOptions& options) {
  const std::string text(source);
  const SyntaxCheck base = syntax_check(text);
  if (base.errors == 0) return {};

  std::vector<RepairSuggestion> best = one_step(text, base, options);
  if (best.empty()) return best;

  // 一步修不好就叠加第二步：拿最好的前两条继续，代价相加、编辑合并。
  const bool need_second = options.max_cost >= 2 && best.front().remaining_errors > 0;
  if (need_second) {
    const std::size_t tries = std::min<std::size_t>(2, best.size());
    for (std::size_t i = 0; i < tries; ++i) {
      const RepairSuggestion first = best[i];
      RepairOptions next = options;
      next.limit = 1;
      next.max_cost = 1;  // 只再叠一步，避免无限递归
      const auto second = suggest_repairs(first.source, next);
      if (second.empty()) continue;
      RepairSuggestion merged = second.front();
      merged.cost += first.cost;
      std::vector<RepairEdit> edits = first.edits;
      edits.insert(edits.end(), merged.edits.begin(), merged.edits.end());
      merged.edits = std::move(edits);
      merged.summary = first.summary + "；" + merged.summary;
      if (merged.cost <= options.max_cost) best.push_back(std::move(merged));
    }
    std::sort(best.begin(), best.end(),
              [](const RepairSuggestion& left, const RepairSuggestion& right) {
                if (left.remaining_errors != right.remaining_errors) {
                  return left.remaining_errors < right.remaining_errors;
                }
                if (left.cost != right.cost) return left.cost < right.cost;
                return left.tokens_advanced > right.tokens_advanced;
              });
  }

  if (best.size() > options.limit) best.resize(options.limit);
  return best;
}

}  // namespace pl0::parse
