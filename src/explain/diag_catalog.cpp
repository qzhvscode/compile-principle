#include "diag_catalog.hpp"

#include <algorithm>

namespace pl0::explain {
namespace {

constexpr DiagCatalogEntry kEntries[] = {
    {diag_code::kInvalidCharacter, Severity::Error, "L01",
     R"doc(非法字符，连续非法字符合并)doc", R"doc(`write(1@)`)doc",
     "删除非法字符，确认使用源语言允许的标识符、运算符及界符。"},
    {diag_code::kIncompleteAssign, Severity::Error, "L02",
     R"doc(孤立的 `:`，需要 `:=`)doc", R"doc(`x : 1`)doc",
     "赋值和常量定义均使用 :=，关系等号仅用于条件。"},
    {diag_code::kIntegerOutOfRange, Severity::Error, "L03",
     R"doc(十进制字面量超过 2147483647)doc", R"doc(`write(2147483648)`)doc",
     "将字面量限制在 0 到 2147483647，或使用合法的较小表达式。"},
    {diag_code::kUnterminatedComment, Severity::Error, "L04",
     R"doc(启用注释扩展时注释未闭合，定位到开始定界符)doc", R"doc(`{ 未闭合`（`--ext=comment`）)doc",
     "补齐注释结束定界符，或移除未闭合的注释。"},
    {diag_code::kUnexpectedToken, Severity::Error, "P01",
     R"doc(遇到当前产生式不接受的单词)doc", R"doc(`program demo; begin var x end`)doc",
     "检查当前位置的文法与前一个界符，按具体语句补齐所需单词。"},
    {diag_code::kExpectedIdentifier, Severity::Error, "P02",
     R"doc(缺少标识符)doc", R"doc(`program ; begin write(1) end`)doc",
     "在缺失位置填写有效标识符。"},
    {diag_code::kExpectedSemicolon, Severity::Error, "P03",
     R"doc(缺少程序头、过程头或连续语句间的 `;`)doc", R"doc(`program demo begin write(1) end`)doc",
     "在程序头、过程头或两条连续语句之间补上分号。"},
    {diag_code::kExpectedRParen, Severity::Error, "P04",
     R"doc(缺少右括号)doc", R"doc(`write(1 end`)doc",
     "为表达式、形参或实参列表补齐配对的右括号。"},
    {diag_code::kExpectedThen, Severity::Error, "P05",
     R"doc(条件后缺少 `then`)doc", R"doc(`if x = 1 write(x)`)doc",
     "在 if 条件后补上 then，再写真分支语句。"},
    {diag_code::kExpectedDo, Severity::Error, "P06",
     R"doc(循环条件后缺少 `do`)doc", R"doc(`while odd x write(x)`)doc",
     "在 while 条件后补上 do，再写循环体。"},
    {diag_code::kExpectedEnd, Severity::Error, "P07",
     R"doc(语句体缺少 `end`)doc", R"doc(`program demo; begin write(1)`)doc",
     "为 begin 引入的语句体补上对应的 end。"},
    {diag_code::kExpectedAssign, Severity::Error, "P08",
     R"doc(赋值或常量定义处缺少 `:=`)doc", R"doc(`x = 1`（语句）)doc",
     "在目标名称与表达式之间写 :=。"},
    {diag_code::kExpectedExpression, Severity::Error, "P09",
     R"doc(需要表达式)doc", R"doc(`write(,)`)doc",
     "在需要值的位置填写一个合法表达式。"},
    {diag_code::kExpectedStatement, Severity::Error, "P10",
     R"doc(需要语句)doc", R"doc(`begin end`)doc",
     "在块或分支中填写一条合法语句。"},
    {diag_code::kExpectedRelation, Severity::Error, "P11",
     R"doc(普通条件缺少关系运算符)doc", R"doc(`if x then write(x)`)doc",
     "补上关系运算符及右操作数，或使用 odd 表达式。"},
    {diag_code::kTrailingToken, Severity::Error, "P12",
     R"doc(程序结束后仍有单词)doc", R"doc(`program demo; begin write(1) end junk`)doc",
     "移除程序主体结束后的多余单词。"},
    {diag_code::kExpectedLParen, Severity::Error, "P13",
     R"doc(过程头或 read/write 缺少左括号)doc", R"doc(`procedure p); begin write(1) end`)doc",
     "在过程形参或 read/write 列表前补上左括号。"},
    {diag_code::kExpectedInteger, Severity::Error, "P14",
     R"doc(常量声明的 `:=` 后缺少整数)doc", R"doc(`const max := begin write(1) end`)doc",
     "在常量声明的 := 后填写整数，例如 const max := 10。"},
    {diag_code::kUndeclaredName, Severity::Error, "S01",
     R"doc(S01 未声明的名字，可附拼写建议)doc", R"doc(`write(y)`，作用域中无 `y`)doc",
     "先在可见作用域声明该名字，或改为实际声明的拼写，例如先声明 var y。"},
    {diag_code::kDuplicateDeclaration, Severity::Error, "S02",
     R"doc(S02 同一作用域内重复声明，可附前次位置)doc", R"doc(`var x, x`)doc",
     "删除重复声明或为其中一项换一个名字，附注给出前次声明的位置。"},
    {diag_code::kNotWritable, Severity::Error, "S03",
     R"doc(S03 赋值或输入目标不可写)doc", R"doc(`const k := 1` 后执行 `read(k)`)doc",
     "把输入或赋值目标换成变量或可写形参，例如 var x 后使用 read(x)。"},
    {diag_code::kNotCallable, Severity::Error, "S04",
     R"doc(S04 调用目标不是过程)doc", R"doc(`var x` 后执行 `call x`)doc",
     "把 call 的目标换成可见过程名。"},
    {diag_code::kNotAValue, Severity::Error, "S05",
     R"doc(S05 过程用于值表达式)doc", R"doc(声明过程 `p` 后执行 `write(p)`)doc",
     "用变量或常量作为值，调用过程时使用 call。"},
    {diag_code::kArgumentMismatch, Severity::Error, "S06",
     R"doc(S06 实参数量或传递方式不匹配)doc", R"doc(声明 `procedure p(x)` 后执行 `call p`)doc",
     "按过程声明的实参数量与传递方式填写参数。"},
    {diag_code::kKnownZeroDivisor, Severity::Warning, "S07",
     R"doc(S07 编译期已知除数为零)doc", R"doc(`write(1 / 0)`)doc",
     "修正除数，确保它在运行时可能到达的路径上不为零。"},
    {diag_code::kUnusedDeclaration, Severity::Warning, "S08",
     R"doc(S08 声明无引用、只写不读或过程未调用)doc", R"doc(`var x` 后只执行 `x := 1`)doc",
     "核对是否遗漏读取或调用；如确无用途，可移除对应声明。"},
    {diag_code::kShadowedDeclaration, Severity::Note, "S02",
     R"doc(S02 内层声明遮蔽外层声明，可附外层位置)doc", R"doc(主程序声明 `x`，在过程内再声明 `x`)doc",
     "核对是否有意使用局部声明，必要时改名以区分内外两项。"},
    {diag_code::kInvalidArrayOrType, Severity::Error, "S10",
     R"doc(S10 数组或类型声明与访问错误)doc", R"doc(`void x;` 或 `a[10]`（常量下标越界）)doc",
     "变量和数组类型必须为 int 且数组长度须大于 0；仅对数组做下标访问，并保证常量下标落在合法范围内。"},
    {diag_code::kInvalidReturn, Severity::Error, "S11",
     R"doc(S11 函数返回值与控制流返回错误)doc", R"doc(`void f(void){ return 1; }` 或 `int f(void){ return; }`)doc",
     "void 函数仅能使用无值 return;，int 函数必须返回整数表达式且各控制流路径应有返回。"},
    {diag_code::kInvalidMainEntry, Severity::Error, "C-",
     R"doc(C− 程序入口不是末尾的 `void main(void)`)doc", R"doc(末尾声明为 `int main(void)` 或缺少 `main`)doc",
     "将无参无返回值的 void main(void) 放在全部全局声明的最后。"},
    {5000, Severity::Error, "VM",
     R"doc(栈式机运行失败，附 PC、源码行与具体原因)doc", R"doc([除零负例](../tests/cases/errors/vm_div_zero))doc",
     "查看失败指令的 PC 和源码行，按具体原因检查操作数、输入及栈状态。"},
};
static_assert(std::ranges::is_sorted(kEntries, {}, &DiagCatalogEntry::code));

}  // namespace

std::span<const DiagCatalogEntry> diag_catalog() noexcept { return kEntries; }

std::optional<DiagCatalogEntry> explain_code(DiagCode code) noexcept {
  const auto entries = diag_catalog();
  const auto it = std::ranges::lower_bound(entries, code, {}, &DiagCatalogEntry::code);
  if (it == entries.end() || it->code != code) return std::nullopt;
  return *it;
}

std::string_view severity_name(Severity severity) noexcept {
  switch (severity) {
    case Severity::Note: return "提示";
    case Severity::Warning: return "警告";
    case Severity::Error: return "错误";
    case Severity::Fatal: return "致命错误";
  }
  return "?";
}

std::string explain_code_text(DiagCode code) {
  const auto entry = explain_code(code);
  const auto label = "E" + std::to_string(code);
  if (!entry) return label + " 未登记\n";
  return label + " [" + std::string(severity_name(entry->severity)) + "] " +
         std::string(entry->rule) + " " + std::string(entry->title) + "\n示例  " +
         std::string(entry->example) + "\n建议  " + std::string(entry->hint) + "\n";
}

}  // namespace pl0::explain
