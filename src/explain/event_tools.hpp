#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/event.hpp"

namespace pl0::explain {

struct RecordedEvent {
  EventKind kind;
  std::uint16_t id;
  SourceRange range;
  ProvId prov;
  std::optional<std::size_t> token;
};

/// 契约 §4：回调内保存事件，文本使用经典 locale 与 LF。
class EventRecorder final : public EventSink {
 public:
  using TokenIndex = std::function<std::optional<std::size_t>(const Token&)>;

  explicit EventRecorder(EventSink* next = nullptr, TokenIndex token_index = {});
  void on_event(const Event& event) override;
  std::string text() const { return text_.str(); }
  const std::vector<RecordedEvent>& events() const noexcept { return events_; }

 private:
  EventSink* next_;
  TokenIndex token_index_;
  std::vector<RecordedEvent> events_;
  std::ostringstream text_;
};

/// 依次将同一事件交给两个互相独立的接收器。
class TeeEventSink final : public EventSink {
 public:
  TeeEventSink(EventSink& first, EventSink& second) : first_(first), second_(second) {}
  void on_event(const Event& event) override;

 private:
  EventSink& first_;
  EventSink& second_;
};

struct EventSlot {
  EventKind kind{};
  std::uint16_t id{};
  bool operator==(const EventSlot&) const = default;
};

struct EventProduction {
  NontermId lhs{};
  std::array<EventSlot, 9> rhs{};
  std::size_t size = 0;

  std::span<const EventSlot> slots() const { return {rhs.data(), size}; }
};

/// 严格文法的直接右部。非终结符用 Enter 表示，退出仍由事件栈验证。
std::span<const EventProduction> event_productions() noexcept;
NontermId action_host(ActionId action) noexcept;

struct EventViolation {
  std::size_t sequence;
  SourceRange range;
  std::string message;
};

struct EventValidationOptions {
  // Error 之后可省略被恢复过程跳过的词；其余词仍须和源码逐项对应。
  bool allow_skipped_tokens_after_error = false;
  std::uint32_t file = 0;
};

/// 按已经选定的产生式检查事件。每个实例验证一个事件流。
class EventValidator final : public EventSink {
 public:
  EventValidator() = default;
  explicit EventValidator(std::string_view source, EventValidationOptions options = {});
  void on_event(const Event& event) override;
  const std::vector<EventViolation>& finish();
  const std::vector<EventViolation>& violations() const noexcept { return violations_; }

 private:
  struct Candidate {
    const EventProduction* production;
    std::size_t next = 0;
  };

  struct Frame {
    NontermId rule;
    SourceRange entry;
    std::size_t tokens_before;
    std::vector<Candidate> candidates{};
    bool recovered = false;
  };

  void start(const Event& event);
  void end(const Event& event);
  void token(const Event& event);
  void action(const Event& event);
  void consume(EventSlot slot, SourceRange range);
  void compare_token(const Token& token, SourceRange event_range);
  void reject(SourceRange range, std::string message);

  EventValidationOptions options_{};
  std::optional<std::size_t> source_size_;
  std::vector<Token> reference_;
  std::size_t reference_cursor_ = 0;
  std::vector<Frame> stack_;
  std::vector<EventViolation> violations_;
  std::size_t sequence_ = 0;
  std::size_t approved_roots_ = 0;
  std::size_t tokens_seen_ = 0;
  SourceRange last_range_{};
  std::optional<SourceRange> last_token_;
  bool saw_error_ = false;
  bool saw_eof_ = false;
  bool finished_ = false;
};

}  // namespace pl0::explain
