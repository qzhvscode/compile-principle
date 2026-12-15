// src/incremental/reparse.cpp —— 语句级增量语法分析（parse_rule 拼接）与全量回退。

#include "incremental.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../parse/recursive_descent.hpp"
#include "pl0/event.hpp"
#include "pl0/parser_engine.hpp"
#include "pl0/token.hpp"

namespace pl0::incremental {
namespace {

class Collector final : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

class ReplayStream final : public TokenStream {
 public:
  explicit ReplayStream(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

  Token next() override {
    if (index_ < tokens_.size()) {
      Token token = tokens_[index_++];
      if (token.kind != TokenKind::Eof) ++fetched_non_eof_;
      return token;
    }
    return fallback_eof_;
  }

  std::size_t fetched_non_eof() const { return fetched_non_eof_; }

 private:
  std::vector<Token> tokens_;
  std::size_t index_ = 0;
  std::size_t fetched_non_eof_ = 0;
  Token fallback_eof_{};
};

bool same_source_pos(SourcePos left, SourcePos right) {
  return left.line == right.line && left.col == right.col && left.offset == right.offset;
}

}  // namespace

void IncrementalDocument::full_parse(const std::vector<Token>& tokens, std::vector<Diag>& parser_diags,
                                     std::vector<explain::RecordedEvent>& events) const {
  parser_diags.clear();
  events.clear();
  if (tokens.empty()) return;
  std::map<std::uint32_t, std::size_t> offset_to_index;
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    offset_to_index.emplace(tokens[i].range.begin.offset, i);
  }
  Collector collector;
  explain::EventRecorder recorder(nullptr, [&](const Token& token) -> std::optional<std::size_t> {
    const auto it = offset_to_index.find(token.range.begin.offset);
    if (it == offset_to_index.end()) return std::nullopt;
    return it->second;
  });
  ReplayStream stream(tokens);
  parse::RecursiveDescentParser parser;
  parser.parse(stream, recorder, collector);
  events = recorder.events();
  parser_diags = std::move(collector.items);
}

void IncrementalDocument::rebuild_full(EditStats* stats) {
  std::vector<Token> tokens;
  std::vector<Diag> lex_diags;
  std::vector<LineCache> lines;
  full_lex(tokens, lex_diags, lines);
  std::vector<Diag> parser_diags;
  std::vector<explain::RecordedEvent> events;
  full_parse(tokens, parser_diags, events);
  tokens_ = std::move(tokens);
  lines_ = std::move(lines);
  events_ = std::move(events);
  diags_ = std::move(lex_diags);
  diags_.insert(diags_.end(), parser_diags.begin(), parser_diags.end());
  clean_ = diags_.empty();
  if (stats != nullptr) {
    stats->fallback = true;
    stats->rescan_lines = lines_.size();
    stats->rescan_tokens = tokens_.empty() ? 0 : tokens_.size() - 1;
    stats->reused_tokens = 0;
    stats->reparse_begin_offset = 0;
    stats->reparse_end_offset = static_cast<std::uint32_t>(text_.size());
    stats->reparsed_tokens = stats->rescan_tokens;
  }
}

bool IncrementalDocument::try_incremental_syntax(const LexOutcome& outcome,
                                                 const std::string& new_text,
                                                 EditStats& stats) {
  if (tokens_.size() < 2 || outcome.tokens.size() < 2 || events_.empty()) return false;
  const std::size_t old_non_eof = tokens_.size() - 1;
  const std::size_t new_non_eof = outcome.tokens.size() - 1;

  // 本次编辑实际改动的旧/新单词区间（含重扫后未复用单词的行）。
  std::vector<bool> old_changed(old_non_eof, false);
  std::size_t min_old = kNoIndex;
  std::size_t max_old = 0;
  for (std::size_t i = 0; i < old_non_eof; ++i) {
    if (outcome.old_to_new.contains(i)) continue;
    old_changed[i] = true;
    if (min_old == kNoIndex) min_old = i;
    max_old = i;
  }
  std::size_t min_new = kNoIndex;
  std::size_t max_new = 0;
  for (std::size_t i = 0; i < new_non_eof; ++i) {
    if (outcome.origins[i] != kNoIndex) continue;
    if (min_new == kNoIndex) min_new = i;
    max_new = i;
  }
  if (min_old == kNoIndex || min_new == kNoIndex) return false;

  // 从旧事件流重建 Enter/Exit 嵌套树，记录 Statement/Body/Block 的单词区间。
  struct Frame {
    NontermId rule = NontermId::Prog;
    std::size_t event_begin = 0;
    std::size_t first_token = kNoIndex;
    std::size_t last_token = kNoIndex;
  };
  std::vector<Frame> stack;
  std::vector<GoodNode> nodes;
  std::vector<std::pair<std::size_t, std::size_t>> proc_headers;
  for (std::size_t e = 0; e < events_.size(); ++e) {
    const explain::RecordedEvent& event = events_[e];
    if (event.kind == EventKind::Enter) {
      Frame frame;
      frame.rule = static_cast<NontermId>(event.id);
      frame.event_begin = e;
      stack.push_back(frame);
    } else if (event.kind == EventKind::Token) {
      if (!event.token) return false;
      const std::size_t token_index = *event.token;
      for (Frame& frame : stack) {
        if (frame.first_token == kNoIndex) frame.first_token = token_index;
        frame.last_token = token_index;
      }
    } else if (event.kind == EventKind::Exit) {
      if (stack.empty()) return false;
      const Frame frame = stack.back();
      stack.pop_back();
      const auto rule = static_cast<NontermId>(event.id);
      if (frame.first_token != kNoIndex && frame.last_token != kNoIndex) {
        if (rule == NontermId::Statement || rule == NontermId::Body ||
            rule == NontermId::Block) {
          nodes.push_back({rule, frame.event_begin, e, frame.first_token, frame.last_token});
        }
        if (rule == NontermId::Block && !stack.empty() &&
            stack.back().rule == NontermId::ProcItem && stack.back().first_token != kNoIndex &&
            stack.back().first_token < frame.first_token) {
          proc_headers.emplace_back(stack.back().first_token, frame.first_token);
        }
      }
    }
  }
  if (stack.empty() == false) return false;

  // 跨 procedure 首部（关键字/名字/形参/右括号/分号）一律退回全量。
  for (const auto& header : proc_headers) {
    for (std::size_t token_index = header.first; token_index < header.second; ++token_index) {
      if (token_index < old_changed.size() && old_changed[token_index]) return false;
    }
  }

  // 找覆盖改动区间的最小 Statement/Body/Block 节点；首尾单词必须原样复用。
  const GoodNode* best = nullptr;
  std::size_t best_first_new = kNoIndex;
  std::size_t best_last_new = kNoIndex;
  for (const GoodNode& node : nodes) {
    if (node.first_token >= old_non_eof || node.last_token >= old_non_eof) continue;
    if (node.first_token > min_old || node.last_token < max_old) continue;
    if (old_changed[node.first_token] || old_changed[node.last_token]) continue;
    const auto first_it = outcome.old_to_new.find(node.first_token);
    const auto last_it = outcome.old_to_new.find(node.last_token);
    if (first_it == outcome.old_to_new.end() || last_it == outcome.old_to_new.end()) continue;
    const std::size_t new_first = first_it->second;
    const std::size_t new_last = last_it->second;
    if (new_first >= new_non_eof || new_last >= new_non_eof || new_first > new_last) continue;
    if (new_first > min_new || new_last < max_new) continue;
    if (outcome.tokens[new_first].kind != tokens_[node.first_token].kind ||
        outcome.tokens[new_first].lexeme != tokens_[node.first_token].lexeme ||
        outcome.tokens[new_last].kind != tokens_[node.last_token].kind ||
        outcome.tokens[new_last].lexeme != tokens_[node.last_token].lexeme) {
      continue;
    }
    if (best == nullptr || (node.last_token - node.first_token) <
                               (best->last_token - best->first_token)) {
      best = &node;
      best_first_new = new_first;
      best_last_new = new_last;
    }
  }
  if (best == nullptr) return false;

  // 在截取的单词区间上只重跑这一条规则。
  std::map<std::uint32_t, std::size_t> new_offset_to_index;
  for (std::size_t i = 0; i < outcome.tokens.size(); ++i) {
    new_offset_to_index.emplace(outcome.tokens[i].range.begin.offset, i);
  }
  std::vector<Token> slice(outcome.tokens.begin() + static_cast<std::ptrdiff_t>(best_first_new),
                           outcome.tokens.begin() + static_cast<std::ptrdiff_t>(best_last_new + 1));
  // 递归下降有一词超前：把紧跟子树的下一个单词作为 lookahead 一起提供，
  // 这样 Enter 锚在超前词起点的空规则事件（如 MulTail）与全量分析完全一致。
  const std::size_t span_tokens = slice.size();
  slice.push_back(outcome.tokens[best_last_new + 1]);  // 下一个单词（可能已是 EOF）
  Collector collector;
  explain::EventRecorder recorder(nullptr, [&](const Token& token) -> std::optional<std::size_t> {
    const auto it = new_offset_to_index.find(token.range.begin.offset);
    if (it == new_offset_to_index.end()) return std::nullopt;
    return it->second;
  });
  ReplayStream local_stream(slice);
  parse::RecursiveDescentParser parser;
  parser.parse_rule(best->rule, local_stream, recorder, collector);
  if (!collector.items.empty()) return false;
  const std::vector<explain::RecordedEvent>& local_events = recorder.events();
  if (local_events.empty()) return false;
  if (local_events.front().kind != EventKind::Enter ||
      local_events.front().id != static_cast<std::uint16_t>(best->rule) ||
      local_events.back().kind != EventKind::Exit ||
      local_events.back().id != static_cast<std::uint16_t>(best->rule)) {
    return false;
  }
  std::size_t token_events = 0;
  for (const explain::RecordedEvent& event : local_events) {
    if (event.kind == EventKind::Token) {
      if (!event.token) return false;
      ++token_events;
    }
  }
  if (token_events != span_tokens) return false;

  // 拼接事件：前缀原样、局部事件替换旧子树、后缀按旧→新单词映射平移。
  const std::uint32_t old_sub_begin = tokens_[best->first_token].range.begin.offset;
  const std::uint32_t old_sub_end = tokens_[best->last_token].range.end.offset;
  const SourcePos new_sub_begin = outcome.tokens[best_first_new].range.begin;
  const SourcePos new_sub_end = outcome.tokens[best_last_new].range.end;

  std::map<std::uint32_t, std::pair<SourcePos, SourcePos>> begin_map;
  std::map<std::uint32_t, std::pair<SourcePos, SourcePos>> end_map;
  for (const auto& [old_index, new_index] : outcome.old_to_new) {
    if (old_index >= tokens_.size() || new_index >= outcome.tokens.size()) return false;
    begin_map.emplace(tokens_[old_index].range.begin.offset,
                      std::pair{tokens_[old_index].range.begin,
                                outcome.tokens[new_index].range.begin});
    end_map.emplace(tokens_[old_index].range.end.offset,
                    std::pair{tokens_[old_index].range.end,
                              outcome.tokens[new_index].range.end});
  }
  const auto map_anchor = [&](SourcePos position, SourcePos& mapped) -> bool {
    if (position.offset < old_sub_begin) {
      mapped = position;
      return true;
    }
    if (position.offset == old_sub_begin) {
      mapped = new_sub_begin;
      return true;
    }
    if (position.offset == old_sub_end) {
      mapped = new_sub_end;
      return true;
    }
    if (position.offset < old_sub_end) return false;
    if (const auto it = end_map.find(position.offset);
        it != end_map.end() && same_source_pos(it->second.first, position)) {
      mapped = it->second.second;
      return true;
    }
    if (const auto it = begin_map.find(position.offset);
        it != begin_map.end() && same_source_pos(it->second.first, position)) {
      mapped = it->second.second;
      return true;
    }
    return false;
  };

  std::vector<explain::RecordedEvent> spliced;
  spliced.reserve(events_.size() + local_events.size());
  for (std::size_t e = 0; e < best->event_begin; ++e) spliced.push_back(events_[e]);
  for (const explain::RecordedEvent& event : local_events) spliced.push_back(event);
  for (std::size_t e = best->event_end + 1; e < events_.size(); ++e) {
    const explain::RecordedEvent& old_event = events_[e];
    explain::RecordedEvent updated = old_event;
    if (old_event.kind == EventKind::Token) {
      if (!old_event.token) return false;
      const auto it = outcome.old_to_new.find(*old_event.token);
      if (it == outcome.old_to_new.end() || it->second >= outcome.tokens.size()) return false;
      updated.token = it->second;
      updated.range = outcome.tokens[it->second].range;
    } else {
      SourcePos mapped_begin;
      SourcePos mapped_end;
      if (!map_anchor(old_event.range.begin, mapped_begin) ||
          !map_anchor(old_event.range.end, mapped_end)) {
        return false;
      }
      updated.range.begin = mapped_begin;
      updated.range.end = mapped_end;
    }
    spliced.push_back(std::move(updated));
  }

  (void)new_text;
  events_ = std::move(spliced);
  diags_.clear();
  stats.fallback = false;
  stats.reparse_begin_offset = new_sub_begin.offset;
  stats.reparse_end_offset = new_sub_end.offset;
  stats.reparsed_tokens = best_last_new - best_first_new + 1;
  return true;
}

}  // namespace pl0::incremental
