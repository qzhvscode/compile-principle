// 解析事件流（方案 §3.2）。负责人 A（发出）、B（消费：语法制导翻译）。
// 四个分析引擎（递归下降 / LL(1) / SLR(1) / 算符优先）必须发出**完全相同**的事件序列，
// 这是对拍（独创点①）的精确定义。
// 契约状态：草案（docs/contracts.md §4）
#pragma once

#include <cstdint>
#include <string_view>

#include "pl0/diag.hpp"
#include "pl0/token.hpp"

namespace pl0 {

enum class EventKind : std::uint8_t {
  Token,   ///< 读入一个单词
  Enter,   ///< 开始识别非终结符 nonterminal
  Exit,    ///< 识别完非终结符 nonterminal
  Action,  ///< 语义动作 action（动作清单在 M0 定稿）
  Error,   ///< 语法错误（已上报 DiagSink，这里只是位置标记）
};

struct Event {
  EventKind kind = EventKind::Token;
  std::uint16_t id = 0;      ///< Enter/Exit：非终结符编号；Action：动作编号；Error：错误编号
  const Token* token = nullptr;  ///< Token 事件对应的单词，其余为 nullptr
};

/// 事件接收器：翻译器、无损语法树构建器、轨迹记录器、对拍器都实现它。
class EventSink {
 public:
  virtual ~EventSink() = default;
  virtual void on_event(const Event& e) = 0;
};

}  // namespace pl0
