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
  Token = 0,   ///< 消费真实单词（含 EOF），超前看不产生事件
  Enter = 1,   ///< 在产生式右部事件之前进入非终结符
  Exit = 2,    ///< 在产生式右部事件之后退出同一非终结符
  Action = 3,  ///< 到达产生式中的动作符号
  Error = 4,   ///< 已上报语法诊断，恢复之前标记
};

/// 名称与 grammar/pl0.grammar 中的符号对应，0 保留。
enum class ActionId : std::uint16_t {
  ProgramBegin = 1,
  ProgramEnd = 2,
  DeclareConst = 3,
  DeclareVar = 4,
  ProcBegin = 5,
  DeclareParam = 6,
  BlockReady = 7,
  ProcEnd = 8,
  Assign = 9,
  IfThen = 10,
  IfElse = 11,
  IfEnd = 12,
  WhileHead = 13,
  WhileDo = 14,
  WhileEnd = 15,
  Argument = 16,
  Call = 17,
  Read = 18,
  Write = 19,
  Compare = 20,
  TestOdd = 21,
  ApplySign = 22,
  Additive = 23,
  Multiplicative = 24,
  LoadName = 25,
  LoadInteger = 26,
  Count_ = 27,
};

/// 返回含 @ 前缀的动作名；保留值及越界返回 "?"。
std::string_view action_name(ActionId id) noexcept;

struct Event {
  EventKind kind = EventKind::Token;
  std::uint16_t id = 0;      ///< Enter/Exit：非终结符编号；Action：动作编号；Error：错误编号
  const Token* token = nullptr;  ///< 仅 Token 事件有值，指针在回调期间有效
  SourceRange range{};          ///< 事件锚点，见 docs/contracts.md §4
  ProvId prov = kNoProv;
};

/// 事件接收器：翻译器、无损语法树构建器、轨迹记录器、对拍器都实现它。
class EventSink {
 public:
  virtual ~EventSink() = default;
  virtual void on_event(const Event& e) = 0;
};

}  // namespace pl0
