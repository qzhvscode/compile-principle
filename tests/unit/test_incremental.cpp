// tests/unit/test_incremental.cpp —— 增量词法与语句级语法分析的性质测试。
//
// 种子 1..5 各 500 轮（共 2500 轮）：随机选 tests/cases 下合法源码并施加
// 插删字符、替换单词、复制行、删整句、追加合法语句、插入中文/emoji 等编辑，
// 每轮断言增量结果与全量 Lexer + RecursiveDescentParser 100% 逐项等价。

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/core/random.hpp"
#include "../../src/explain/event_tools.hpp"
#include "../../src/incremental/incremental.hpp"
#include "../../src/lex/lexer.hpp"
#include "../../src/lex/name_table.hpp"
#include "../../src/parse/recursive_descent.hpp"
#include "check.hpp"

namespace {

using namespace pl0;

std::filesystem::path repo_root() {
  const auto relative = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  std::error_code ec;
  const auto absolute = std::filesystem::absolute(relative, ec);
  if (ec) {
    CHECK(false);
    return relative;
  }
  return absolute;
}

std::string read_text(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::ostringstream out;
  out << input.rdbuf();
  return out.str();
}

class DiagCollector final : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

class VectorStream final : public TokenStream {
 public:
  explicit VectorStream(const std::vector<Token>& tokens) : tokens_(tokens) {}
  Token next() override {
    if (index_ < tokens_.size()) return tokens_[index_++];
    return eof_;
  }

 private:
  const std::vector<Token>& tokens_;
  std::size_t index_ = 0;
  Token eof_{};
};

struct FullResult {
  std::vector<Token> tokens;
  std::vector<Diag> diags;
  std::vector<explain::RecordedEvent> events;
};

FullResult full_analyze(const std::string& source) {
  FullResult result;
  NameTable names;
  DiagCollector lex_diags;
  Lexer lexer(source, names, lex_diags, 0);
  for (;;) {
    Token token = lexer.next();
    result.tokens.push_back(std::move(token));
    if (result.tokens.back().kind == TokenKind::Eof) break;
  }
  result.diags = std::move(lex_diags.items);

  std::map<std::uint32_t, std::size_t> offset_to_index;
  for (std::size_t i = 0; i < result.tokens.size(); ++i) {
    offset_to_index.emplace(result.tokens[i].range.begin.offset, i);
  }
  DiagCollector parse_diags;
  explain::EventRecorder recorder(nullptr, [&](const Token& token) -> std::optional<std::size_t> {
    const auto it = offset_to_index.find(token.range.begin.offset);
    if (it == offset_to_index.end()) return std::nullopt;
    return it->second;
  });
  VectorStream stream(result.tokens);
  parse::RecursiveDescentParser parser;
  parser.parse(stream, recorder, parse_diags);
  result.events = recorder.events();
  result.diags.insert(result.diags.end(), parse_diags.items.begin(), parse_diags.items.end());
  return result;
}

bool same_token(const Token& left, const Token& right) {
  return left.kind == right.kind && left.lexeme == right.lexeme && left.value == right.value &&
         left.prov == right.prov && left.range.file == right.range.file &&
         left.range.begin.line == right.range.begin.line &&
         left.range.begin.col == right.range.begin.col &&
         left.range.begin.offset == right.range.begin.offset &&
         left.range.end.line == right.range.end.line &&
         left.range.end.col == right.range.end.col &&
         left.range.end.offset == right.range.end.offset;
}

std::string serialize_events(const std::vector<explain::RecordedEvent>& events) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  for (const explain::RecordedEvent& event : events) {
    out << static_cast<unsigned>(event.kind) << '|' << event.id << '|' << event.range.file << '|'
        << event.range.begin.line << '|' << event.range.begin.col << '|'
        << event.range.begin.offset << '|' << event.range.end.line << '|'
        << event.range.end.col << '|' << event.range.end.offset << '|' << event.prov << '|';
    if (event.token) out << *event.token;
    else out << '-';
    out << '\n';
  }
  return out.str();
}

std::string serialize_diags(const std::vector<Diag>& diags) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  for (const Diag& diag : diags) {
    out << diag.code << '|' << static_cast<unsigned>(diag.severity) << '|' << diag.message << '|'
        << diag.range.file << '|' << diag.range.begin.line << '|' << diag.range.begin.col << '|'
        << diag.range.begin.offset << '|' << diag.range.end.line << '|' << diag.range.end.col
        << '|' << diag.range.end.offset << '|';
    for (const std::string& note : diag.notes) out << note << '\x1f';
    out << '\n';
  }
  return out.str();
}

bool same_tokens(const std::vector<Token>& left, const std::vector<Token>& right) {
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    if (!same_token(left[i], right[i])) return false;
  }
  return true;
}

struct EditKindCounts {
  std::size_t insert_char = 0;
  std::size_t delete_char = 0;
  std::size_t replace_word = 0;
  std::size_t duplicate_line = 0;
  std::size_t delete_line = 0;
  std::size_t append_statement = 0;
  std::size_t invalid_utf8 = 0;
};

incremental::TextEdit make_edit(const std::string& text, SplitMix64& rng, EditKindCounts& counts) {
  const std::size_t size = text.size();
  const std::uint64_t kind = rng.next_bounded(7);
  incremental::TextEdit edit;
  if (kind == 0) {
    ++counts.insert_char;
    edit.begin_offset = static_cast<std::uint32_t>(size == 0 ? 0 : rng.next_bounded(size + 1));
    edit.end_offset = edit.begin_offset;
    static constexpr std::string_view chars = " ;()x1\n\t";
    const auto index = static_cast<std::size_t>(rng.next_bounded(chars.size()));
    edit.text = std::string(1, chars[index]);
    return edit;
  }
  if (kind == 1) {
    ++counts.delete_char;
    if (size == 0) {
      edit.begin_offset = 0;
      edit.end_offset = 0;
      edit.text = "x";
      return edit;
    }
    const std::size_t begin = static_cast<std::size_t>(rng.next_bounded(size));
    const std::size_t max_len = std::min<std::size_t>(3, size - begin);
    const std::size_t length = 1 + static_cast<std::size_t>(rng.next_bounded(max_len));
    edit.begin_offset = static_cast<std::uint32_t>(begin);
    edit.end_offset = static_cast<std::uint32_t>(begin + length);
    edit.text.clear();
    return edit;
  }
  if (kind == 2) {
    ++counts.replace_word;
    std::vector<std::pair<std::size_t, std::size_t>> words;
    std::size_t i = 0;
    const auto is_word = [](char ch) {
      return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
             ch == '_';
    };
    while (i < size) {
      if (!is_word(text[i])) {
        ++i;
        continue;
      }
      const std::size_t begin = i;
      while (i < size && is_word(text[i])) ++i;
      words.emplace_back(begin, i);
    }
    if (words.empty()) {
      edit.begin_offset = 0;
      edit.end_offset = 0;
      edit.text = "x";
      return edit;
    }
    const auto& [begin, end] = words[static_cast<std::size_t>(rng.next_bounded(words.size()))];
    edit.begin_offset = static_cast<std::uint32_t>(begin);
    edit.end_offset = static_cast<std::uint32_t>(end);
    static constexpr std::string_view replacements[] = {"x", "y", "begin", "write",
                                                        "123", "foo", "procedure", ""};
    edit.text = std::string(replacements[rng.next_bounded(std::size(replacements))]);
    return edit;
  }
  if (kind == 3) {
    ++counts.duplicate_line;
    std::vector<std::pair<std::size_t, std::size_t>> lines;
    std::size_t pos = 0;
    while (pos <= size) {
      const std::size_t newline = text.find('\n', pos);
      const std::size_t end = newline == std::string::npos ? size : newline + 1;
      lines.emplace_back(pos, end);
      if (newline == std::string::npos) break;
      pos = newline + 1;
    }
    const auto& [begin, end] = lines[static_cast<std::size_t>(rng.next_bounded(lines.size()))];
    edit.begin_offset = static_cast<std::uint32_t>(end);
    edit.end_offset = static_cast<std::uint32_t>(end);
    edit.text = text.substr(begin, end - begin);
    return edit;
  }
  if (kind == 4) {
    ++counts.delete_line;
    std::vector<std::pair<std::size_t, std::size_t>> lines;
    std::size_t pos = 0;
    while (pos < size) {
      const std::size_t newline = text.find('\n', pos);
      const std::size_t end = newline == std::string::npos ? size : newline + 1;
      const std::string_view line(text.data() + pos, end - pos);
      if (line.find_first_not_of(" \t\r\n") != std::string_view::npos) lines.emplace_back(pos, end);
      if (newline == std::string::npos) break;
      pos = newline + 1;
    }
    if (lines.empty()) {
      edit.begin_offset = 0;
      edit.end_offset = 0;
      edit.text = " ";
      return edit;
    }
    const auto& [begin, end] = lines[static_cast<std::size_t>(rng.next_bounded(lines.size()))];
    edit.begin_offset = static_cast<std::uint32_t>(begin);
    edit.end_offset = static_cast<std::uint32_t>(end);
    edit.text.clear();
    return edit;
  }
  if (kind == 5) {
    ++counts.append_statement;
    const std::size_t end_pos = text.rfind("end");
    edit.begin_offset = static_cast<std::uint32_t>(end_pos);
    edit.end_offset = static_cast<std::uint32_t>(end_pos);
    edit.text = ";\n  zz := 1\n";
    return edit;
  }
  ++counts.invalid_utf8;
  edit.begin_offset = static_cast<std::uint32_t>(size == 0 ? 0 : rng.next_bounded(size + 1));
  edit.end_offset = edit.begin_offset;
  static constexpr std::string_view illegal[] = {"中", "🙂", "é"};
  edit.text = std::string(illegal[rng.next_bounded(std::size(illegal))]);
  return edit;
}

class NullEventSink final : public EventSink {
 public:
  void on_event(const Event&) override {}
};

}  // namespace

TEST_CASE("增量：parse_rule 只接受 Statement、Body、Block") {
  const std::vector<Token> empty_tokens;
  VectorStream stream(empty_tokens);
  NullEventSink sink;
  DiagCollector diags;
  parse::RecursiveDescentParser parser;
  bool rejected = false;
  try {
    parser.parse_rule(NontermId::Exp, stream, sink, diags);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  CHECK(rejected);
}

TEST_CASE("增量：2500 轮随机编辑与全量 Lexer+RD 逐项等价") {
  std::vector<std::string> sources;
  const auto cases = repo_root() / "tests" / "cases";
  for (const auto& entry : std::filesystem::recursive_directory_iterator(cases)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".pl0") continue;
    std::string text = read_text(entry.path());
    if (text.empty()) continue;
    if (full_analyze(text).diags.empty()) sources.push_back(std::move(text));
  }
  std::ranges::sort(sources);
  CHECK(sources.size() >= 100);

  std::size_t rounds = 0;
  std::size_t fallback_rounds = 0;
  std::size_t incremental_successes = 0;
  std::size_t total_rescan_tokens = 0;
  std::size_t total_reused_tokens = 0;
  std::size_t total_rescan_lines = 0;
  std::size_t total_reparsed_tokens = 0;
  EditKindCounts counts;

  for (std::uint64_t seed = 1; seed <= 5; ++seed) {
    SplitMix64 rng(seed * 0x9e3779b97f4a7c15ULL + 0x1234567ULL);
    for (int round = 0; round < 500; ++round) {
      const std::string& source =
          sources[static_cast<std::size_t>(rng.next_bounded(sources.size()))];
      incremental::IncrementalDocument document(source);
      const incremental::TextEdit edit = make_edit(document.text(), rng, counts);
      const incremental::EditStats stats = document.apply(edit);
      ++rounds;
      total_rescan_tokens += stats.rescan_tokens;
      total_reused_tokens += stats.reused_tokens;
      total_rescan_lines += stats.rescan_lines;
      total_reparsed_tokens += stats.reparsed_tokens;
      if (stats.fallback) ++fallback_rounds;
      else ++incremental_successes;

      const FullResult reference = full_analyze(document.text());
      CHECK(same_tokens(document.tokens(), reference.tokens));
      const std::string inc_events = serialize_events(document.events());
      const std::string ref_events = serialize_events(reference.events);
      CHECK_EQ(inc_events, ref_events);
      const std::string inc_diags = serialize_diags(document.syntax_diags());
      const std::string ref_diags = serialize_diags(reference.diags);
      CHECK_EQ(inc_diags, ref_diags);
    }
  }

  CHECK_EQ(rounds, std::size_t{2500});
  CHECK(incremental_successes > 0);
  CHECK_EQ(counts.insert_char + counts.delete_char + counts.replace_word + counts.duplicate_line +
               counts.delete_line + counts.append_statement + counts.invalid_utf8,
           rounds);
  for (const std::size_t value :
       {counts.insert_char, counts.delete_char, counts.replace_word, counts.duplicate_line,
        counts.delete_line, counts.append_statement, counts.invalid_utf8}) {
    CHECK(value > 0);
  }
  const double denominator = static_cast<double>(total_rescan_tokens + total_reused_tokens);
  const double rescan_ratio = denominator > 0 ? static_cast<double>(total_rescan_tokens) / denominator : 0.0;
  const double fallback_ratio = static_cast<double>(fallback_rounds) / static_cast<double>(rounds);
  std::cout.imbue(std::locale::classic());
  std::cout << "[incremental] rounds=" << rounds << " incremental_ok=" << incremental_successes
            << " fallback=" << fallback_rounds << " fallback_ratio=" << fallback_ratio
            << " avg_rescan_token_ratio=" << rescan_ratio
            << " avg_rescan_lines="
            << static_cast<double>(total_rescan_lines) / static_cast<double>(rounds)
            << " avg_reparsed_tokens="
            << static_cast<double>(total_reparsed_tokens) / static_cast<double>(rounds) << "\n";
}
