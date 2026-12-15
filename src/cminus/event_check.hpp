#pragma once

#include <optional>
#include <string>
#include <vector>

#include "grammar.hpp"

namespace pl0::cminus {

struct EventViolation {
  SourceRange range;
  std::string message;
};

/// 按 C− 文法校验规范事件。Error 之后允许受损框架省略右部符号。
class EventCheck final : public EventSink {
 public:
  void on_event(const Event& event) override;
  const std::vector<EventViolation>& finish();

 private:
  struct Candidate {
    const grammar::Production* production;
    std::size_t cursor = 0;
  };

  struct Frame {
    std::uint16_t id;
    SourceRange entry;
    std::size_t tokens_before;
    std::vector<Candidate> candidates;
    bool recovered = false;
  };

  void consume(grammar::Symbol::Kind kind, std::uint16_t id, SourceRange range);
  void verify_pending_enters(SourceRange next);
  void reject(SourceRange range, std::string message);

  std::vector<Frame> stack_;
  std::vector<SourceRange> pending_enters_;
  std::vector<EventViolation> violations_;
  std::optional<SourceRange> last_token_;
  std::size_t tokens_ = 0;
  unsigned roots_ = 0;
  bool finished_ = false;
};

}  // namespace pl0::cminus
