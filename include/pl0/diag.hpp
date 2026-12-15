// 诊断（错误 / 警告）。负责人 A（结构）；各阶段各自登记自己的错误编号。
// 契约状态：草案（docs/contracts.md §3、docs/error-codes.md）
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pl0/source.hpp"

namespace pl0 {

enum class Severity : std::uint8_t { Note, Warning, Error, Fatal };

/// 错误编号分段：1xxx 词法、2xxx 语法、3xxx 语义、4xxx 优化、5xxx 运行时。
/// 编号一经发布不得复用，见 docs/error-codes.md。
using DiagCode = std::uint16_t;

/// 已登记的前中端诊断。Diag::code 继续使用各阶段共用的整数类型。
namespace diag_code {
inline constexpr DiagCode kInvalidCharacter = 1001;
inline constexpr DiagCode kIncompleteAssign = 1002;
inline constexpr DiagCode kIntegerOutOfRange = 1003;
inline constexpr DiagCode kUnterminatedComment = 1004;
inline constexpr DiagCode kUnexpectedToken = 2001;
inline constexpr DiagCode kExpectedIdentifier = 2002;
inline constexpr DiagCode kExpectedSemicolon = 2003;
inline constexpr DiagCode kExpectedRParen = 2004;
inline constexpr DiagCode kExpectedThen = 2005;
inline constexpr DiagCode kExpectedDo = 2006;
inline constexpr DiagCode kExpectedEnd = 2007;
inline constexpr DiagCode kExpectedAssign = 2008;
inline constexpr DiagCode kExpectedExpression = 2009;
inline constexpr DiagCode kExpectedStatement = 2010;
inline constexpr DiagCode kExpectedRelation = 2011;
inline constexpr DiagCode kTrailingToken = 2012;
inline constexpr DiagCode kExpectedLParen = 2013;
inline constexpr DiagCode kExpectedInteger = 2014;
inline constexpr DiagCode kUndeclaredName = 3001;
inline constexpr DiagCode kDuplicateDeclaration = 3002;
inline constexpr DiagCode kNotWritable = 3003;
inline constexpr DiagCode kNotCallable = 3004;
inline constexpr DiagCode kNotAValue = 3005;
inline constexpr DiagCode kArgumentMismatch = 3006;
inline constexpr DiagCode kKnownZeroDivisor = 3007;
inline constexpr DiagCode kUnusedDeclaration = 3008;
inline constexpr DiagCode kShadowedDeclaration = 3009;
inline constexpr DiagCode kInvalidArrayOrType = 3010;
inline constexpr DiagCode kInvalidReturn = 3011;
inline constexpr DiagCode kInvalidMainEntry = 3012;
}  // namespace diag_code

/// 修复建议（⑩ 代价最小错误修复使用）：把 range 替换为 replacement。
struct FixIt {
  SourceRange range{};
  std::string replacement;
};

struct Diag {
  DiagCode code = 0;
  Severity severity = Severity::Error;
  SourceRange range{};
  std::string message;           ///< 中文
  std::string message_en;        ///< 英文（可空）
  std::vector<std::string> notes;
  std::vector<FixIt> fixes;
};

/// 诊断接收器：各阶段只管 report，不关心输出格式（终端 / JSON / LSP）。
class DiagSink {
 public:
  virtual ~DiagSink() = default;
  virtual void report(Diag d) = 0;
};

}  // namespace pl0
