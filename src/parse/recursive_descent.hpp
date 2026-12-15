#pragma once

#include <vector>

#include "pl0/parser_engine.hpp"
#include "pl0/token.hpp"

namespace pl0::parse {

/// 递归下降分析器（引擎①）。
///
/// 【为什么手写而不查表】
///   四个引擎（递归下降 / 表驱动 LL(1) / SLR(1) / 算符优先）必须发出
///   **完全相同**的事件序列 —— 这是对拍（独创点①）的精确定义。
///   如果递归下降也照着产生式表走，它就退化成了表驱动引擎的复制品，
///   对拍就失去了意义。所以这里每个非终结符都是一个手写函数，
///   直接 match 终结符；与表驱动引擎之间是**两份独立实现**。
///
/// 【事件锚点（契约 §4）】
///   Enter   锚在**超前词起点**（零宽）
///   Exit    锚在本规则**最后一个真实单词的终点**；
///           本规则没消费任何单词时，锚在 Enter 的锚点
///   Action  锚在**上一真实单词的终点**（零宽）
///   Token   区间就是单词自己的区间
///
/// 【错误处理】
///   与主线现有的严格解析器保持一致：一旦报错就停止展开新的规则，
///   把已经进入的规则依次退出。出错后继续分析（合规 C09）由
///   「代价最小错误修复」那一步接上，届时会先与主审确认事件流契约。
class RecursiveDescentParser final : public ParserEngine {
 public:
  explicit RecursiveDescentParser(std::vector<Token>* scanned = nullptr) : scanned_(scanned) {}

  void parse(TokenStream& stream, EventSink& sink, DiagSink& diags) override;

  /// 只重跑单个 Statement / Body / Block 规则（增量语法分析入口）。
  /// 只接受这三种非终结符，其它值抛出 std::invalid_argument；不改变 parse() 的行为。
  void parse_rule(NontermId rule, TokenStream& stream, EventSink& sink, DiagSink& diags);

 private:
  std::vector<Token>* scanned_;
};

}  // namespace pl0::parse
