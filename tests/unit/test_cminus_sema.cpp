// C− 符号表、语义检查、延迟取值翻译器与 VM 端到端实跑单元测试。
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/backend/backend.hpp"
#include "../../src/backend/module.hpp"
#include "../../src/cminus/event_check.hpp"
#include "../../src/cminus/lexer.hpp"
#include "../../src/cminus/parser.hpp"
#include "../../src/cminus/translator.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"
#include "pl0/opt.hpp"

namespace {

using namespace pl0;
using namespace pl0::cminus;
namespace fs = std::filesystem;

const auto kRoot = fs::path(__FILE__).parent_path().parent_path().parent_path();
const auto kCmCases = kRoot / "tests/cminus";
const auto kCmActiveCases = kRoot / "tests/cases/cminus";

std::string read_text(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("找不到测试文件：" + path.string());
  return {std::istreambuf_iterator<char>{in}, {}};
}

class CollectDiags final : public DiagSink {
 public:
  void report(Diag d) override { items.push_back(std::move(d)); }
  std::vector<Diag> items;
};

class TeeEvents final : public EventSink {
 public:
  TeeEvents(EventSink& first, EventSink& second) : first_(first), second_(second) {}
  void on_event(const Event& event) override {
    first_.on_event(event);
    second_.on_event(event);
  }

 private:
  EventSink& first_;
  EventSink& second_;
};

struct CompileOut {
  CollectDiags diags;
  explain::ProvRegistry registry;
  CMinusTranslation translation;
  std::map<ProvId, SourceRange> sources;
  std::vector<EventViolation> event_violations;
};

CompileOut compile_cminus(std::string_view source) {
  CompileOut out;
  NameTable names;
  CMinusTranslator translator(names, out.diags, out.registry);
  EventCheck checker;
  TeeEvents tee(checker, translator);
  CMinusLexer lexer(source, names, translator.diagnostics());
  CMinusParser parser;
  parser.parse(lexer, tee, translator.diagnostics());
  out.translation = translator.finish();
  out.sources = translator.sources();
  out.event_violations = checker.finish();
  return out;
}

std::vector<int> run_vm(const backend::Program& program, std::string input_data = {},
                        bool display = false) {
  std::istringstream in(input_data);
  backend::VMOptions opts;
  opts.display = display;
  backend::VM vm(program, in, opts);
  while (!vm.halted()) vm.step();
  return vm.output;
}

std::string_view qop_tag(QOp op) {
  constexpr std::string_view kNames[] = {
      "Add",      "Sub",      "Mul",      "Div",      "Mod",      "Neg",      "Odd",     "Assign",
      "Jmp",      "JEq",      "JNe",      "JLt",      "JLe",      "JGt",      "JGe",     "Jz",
      "Label",    "Param",    "Call",     "Ret",      "Enter",    "Read",     "Write",   "Nop",
      "RetVal",   "LoadIdx",  "StoreIdx", "AddrOf",   "LoadInd",  "StoreInd",
  };
  const auto idx = static_cast<std::size_t>(op);
  return idx < std::size(kNames) ? kNames[idx] : "?";
}

std::string format_operand(const Operand& op) {
  switch (op.kind) {
    case Operand::Kind::None: return "-";
    case Operand::Kind::Const:
    case Operand::Kind::QuadIndex: return std::to_string(op.value);
    case Operand::Kind::Sym: return "s" + std::to_string(op.value);
    case Operand::Kind::Temp: return "t" + std::to_string(op.value);
    case Operand::Kind::Label: return "L" + std::to_string(op.value);
  }
  return "?";
}

std::string format_quad(const Quad& q) {
  return "(" + std::string(qop_tag(q.op)) + ", " + format_operand(q.a1) + ", " +
         format_operand(q.a2) + ", " + format_operand(q.res) + ")";
}

/// 从 expected-quads.md 中按节提取各函数的期望四元式列表。
std::vector<std::vector<std::string>> parse_expected_tables(std::string_view md) {
  std::vector<std::vector<std::string>> tables;
  std::vector<std::string> current;
  const std::regex row(R"(^\|\s*(\d+)\s*\|\s*(\([^|]+\))\s*\|.*$)");
  std::istringstream in{std::string(md)};
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.starts_with("## ")) {
      if (!current.empty()) {
        tables.push_back(std::move(current));
        current.clear();
      }
      continue;
    }
    std::smatch m;
    if (std::regex_match(line, m, row)) {
      std::string text = m[2].str();
      while (!text.empty() && text.back() == ' ') text.pop_back();
      current.push_back(std::move(text));
    }
  }
  if (!current.empty()) tables.push_back(std::move(current));
  return tables;
}

TEST_CASE("C− 语义与翻译：gcd 手算四元式逐条对拍与 VM 实跑") {
  const auto source = read_text(kCmActiveCases / "gcd/prog.cm");
  const auto out = compile_cminus(source);
  CHECK(out.event_violations.empty());
  CHECK(out.diags.items.empty());
  CHECK(out.translation.executable);
  CHECK(out.translation.module.has_value());
  if (!out.translation.module) return;

  const auto& mod = *out.translation.module;
  const auto sym_count = mod.symbols.size();
  CHECK_EQ(sym_count, std::size_t{7});
  CHECK_EQ(mod.symbols[0].name, "$program");
  CHECK_EQ(mod.symbols[1].name, "gcd");
  CHECK(mod.symbols[1].kind == SymKind::Func);
  CHECK_EQ(mod.symbols[1].params.size(), std::size_t{2});
  CHECK_EQ(mod.symbols[2].name, "u");
  CHECK_EQ(mod.symbols[2].offset, 3);
  CHECK_EQ(mod.symbols[3].name, "v");
  CHECK_EQ(mod.symbols[3].offset, 4);
  CHECK_EQ(mod.symbols[4].name, "main");
  CHECK(mod.symbols[4].kind == SymKind::Proc);
  CHECK_EQ(mod.symbols[5].name, "x");
  CHECK_EQ(mod.symbols[5].offset, 3);
  CHECK_EQ(mod.symbols[6].name, "y");
  CHECK_EQ(mod.symbols[6].offset, 4);

  // 与人工手写 tests/cases/cminus/gcd/expected-quads.md 逐条对拍。
  const auto expected_md = read_text(kCmActiveCases / "gcd/expected-quads.md");
  const auto tables = parse_expected_tables(expected_md);
  const auto fn_count = mod.functions.size();
  const auto table_count = tables.size();
  CHECK_EQ(fn_count, std::size_t{3});
  CHECK_EQ(table_count, std::size_t{3});
  for (std::size_t f = 0; f < std::min(fn_count, table_count); ++f) {
    const auto got_n = mod.functions[f].code.size();
    const auto want_n = tables[f].size();
    CHECK_EQ(got_n, want_n);
    for (std::size_t i = 0; i < std::min(got_n, want_n); ++i) {
      const auto got_text = format_quad(mod.functions[f].code[i]);
      const auto& want_text = tables[f][i];
      CHECK_EQ(got_text, want_text);
    }
  }

  // 端到端编译 + VM 实跑（含经 C 优化器 -O2 保守处理后实跑）。
  Module opt_mod = mod;
  std::vector<opt::Remark> remarks;
  (void)opt::optimize(opt_mod, 2, &remarks);
  CHECK(!remarks.empty());

  const backend::ModuleLayout layout{out.sources};
  const Module* targets[] = {&mod, &opt_mod};
  for (const Module* target : targets) {
    for (bool opt_flag : {false, true}) {
      const auto pg = backend::compile_module(*target, layout, opt_flag);
      for (bool display : {false, true}) {
        CHECK(run_vm(pg, "12 18", display) == std::vector<int>{6});
        CHECK(run_vm(pg, "7 5", display) == std::vector<int>{1});
        CHECK(run_vm(pg, "100 25", display) == std::vector<int>{25});
      }
    }
  }
}

TEST_CASE("C− 语义与翻译：sort 选择排序 VM 实跑验收（全局数组 + 数组形参透传）") {
  const auto source = read_text(kCmActiveCases / "sort/prog.cm");
  const auto out = compile_cminus(source);
  CHECK(out.event_violations.empty());
  CHECK(out.diags.items.empty());
  CHECK(out.translation.executable);
  CHECK(out.translation.module.has_value());
  if (!out.translation.module) return;

  const auto& mod = *out.translation.module;
  const backend::ModuleLayout layout{out.sources};
  const std::vector<int> want1{1, 3, 7, 10, 15, 19, 23, 42, 64, 88};
  const std::vector<int> want2{1, 2, 3, 4, 5, 6, 7, 8, 9, 9};
  for (bool opt_flag : {false, true}) {
    const auto pg = backend::compile_module(mod, layout, opt_flag);
    for (bool display : {false, true}) {
      CHECK(run_vm(pg, "42 7 19 3 88 15 1 64 23 10", display) == want1);
      CHECK(run_vm(pg, "9 9 8 7 6 5 4 3 2 1", display) == want2);
    }
  }
}

TEST_CASE("C− 运行时越界：循环越界触发 BND E5000 并精确定位 .cm 行号") {
  const std::string_view source =
      "void main(void) {\n"
      "  int a[4];\n"
      "  int i;\n"
      "  i = 0;\n"
      "  while (i <= 4) {\n"
      "    a[i] = i * 10;\n"
      "    i = i + 1;\n"
      "  }\n"
      "}\n";
  const auto out = compile_cminus(source);
  CHECK(out.diags.items.empty());
  CHECK(out.translation.executable);
  CHECK(out.translation.module.has_value());
  if (!out.translation.module) return;

  const backend::ModuleLayout layout{out.sources};
  const auto pg = backend::compile_module(*out.translation.module, layout);
  bool trapped = false;
  std::string message;
  try {
    (void)run_vm(pg);
  } catch (const std::runtime_error& e) {
    trapped = true;
    message = e.what();
  }
  CHECK(trapped);
  CHECK(message.find("E5000") != std::string::npos);
  CHECK(message.find("line=6") != std::string::npos);
  CHECK(message.find("数组下标越界") != std::string::npos);
}

TEST_CASE("C− 翻译特性：右结合赋值、比较求值、非比较条件、丢弃 input 与块作用域") {
  const std::string_view source =
      "int g;\n"
      "void bump(int arr[], int n) {\n"
      "  int i;\n"
      "  i = 0;\n"
      "  while (n - i) {\n"
      "    arr[i] = arr[i] + 1;\n"
      "    i = i + 1;\n"
      "  }\n"
      "}\n"
      "void main(void) {\n"
      "  int a;\n"
      "  int b;\n"
      "  int c;\n"
      "  int buf[3];\n"
      "  input();\n"
      "  g = input();\n"
      "  a = b = g + 1;\n"
      "  output(a);\n"
      "  output(b);\n"
      "  c = (a == b) + (a < b) + (a >= 5);\n"
      "  output(c);\n"
      "  buf[0] = 10; buf[1] = 20; buf[2] = 30;\n"
      "  bump(buf, 3);\n"
      "  output(buf[0]);\n"
      "  output(buf[1]);\n"
      "  output(buf[2]);\n"
      "  if (a) {\n"
      "    int a;\n"
      "    a = 99;\n"
      "    output(a);\n"
      "  }\n"
      "  output(a);\n"
      "}\n";

  const auto out = compile_cminus(source);
  CHECK(out.event_violations.empty());
  // 应仅有一条 E3009 遮蔽提示，无任何 Error。
  const auto diag_n = out.diags.items.size();
  CHECK_EQ(diag_n, std::size_t{1});
  if (diag_n == 1) {
    const auto code = out.diags.items[0].code;
    CHECK_EQ(code, diag_code::kShadowedDeclaration);
    CHECK(out.diags.items[0].severity == Severity::Note);
  }
  CHECK(out.translation.executable);
  CHECK(out.translation.module.has_value());
  if (!out.translation.module) return;

  const backend::ModuleLayout layout{out.sources};
  const std::vector<int> expected{10, 10, 2, 11, 21, 31, 99, 10};
  for (bool opt_flag : {false, true}) {
    const auto pg = backend::compile_module(*out.translation.module, layout, opt_flag);
    CHECK(run_vm(pg, "777 9") == expected);
  }
}

TEST_CASE("C− 语义负例集：28 个用例覆盖 E3001–E3012 编号、级别、位置与消息") {
  struct Expect {
    const char* file;
    DiagCode code;
    Severity severity;
    std::uint32_t line;
    const char* message_part;
    bool executable;
    const char* note_part;
  };

  const Expect cases[] = {
      {"e3001_undeclared_var.cm", diag_code::kUndeclaredName, Severity::Error, 4, "cont", false,
       "count"},
      {"e3001_forward_call.cm", diag_code::kUndeclaredName, Severity::Error, 2, "helper", false,
       nullptr},
      {"e3002_dup_local.cm", diag_code::kDuplicateDeclaration, Severity::Error, 2, "重复声明",
       false, "第 1 行"},
      {"e3002_dup_global.cm", diag_code::kDuplicateDeclaration, Severity::Error, 2, "重复声明",
       false, "第 1 行"},
      {"e3003_assign_call.cm", diag_code::kNotWritable, Severity::Error, 5, "标量变量或数组元素",
       false, nullptr},
      {"e3003_assign_array_name.cm", diag_code::kNotWritable, Severity::Error, 3, "整体赋值", false,
       nullptr},
      {"e3004_call_var.cm", diag_code::kNotCallable, Severity::Error, 4, "不是函数", false,
       nullptr},
      {"e3004_call_array.cm", diag_code::kNotCallable, Severity::Error, 3, "不是函数", false,
       nullptr},
      {"e3005_void_in_assign.cm", diag_code::kNotAValue, Severity::Error, 6, "void", false,
       nullptr},
      {"e3005_void_in_cond.cm", diag_code::kNotAValue, Severity::Error, 2, "void", false, nullptr},
      {"e3006_arg_count.cm", diag_code::kArgumentMismatch, Severity::Error, 5, "2 个实参", false,
       nullptr},
      {"e3006_scalar_to_array.cm", diag_code::kArgumentMismatch, Severity::Error, 7, "不能传入标量",
       false, nullptr},
      {"e3006_array_to_scalar.cm", diag_code::kArgumentMismatch, Severity::Error, 6, "不能传入数组",
       false, nullptr},
      {"e3007_div_zero_literal.cm", diag_code::kKnownZeroDivisor, Severity::Warning, 3, "除数为 0",
       true, nullptr},
      {"e3007_div_zero_const_expr.cm", diag_code::kKnownZeroDivisor, Severity::Warning, 3,
       "除数为 0", true, nullptr},
      {"e3009_shadow_global.cm", diag_code::kShadowedDeclaration, Severity::Note, 3, "遮蔽", true,
       "第 1 行"},
      {"e3009_shadow_block.cm", diag_code::kShadowedDeclaration, Severity::Note, 5, "遮蔽", true,
       "第 2 行"},
      {"e3010_void_var.cm", diag_code::kInvalidArrayOrType, Severity::Error, 2, "void", false,
       nullptr},
      {"e3010_zero_array.cm", diag_code::kInvalidArrayOrType, Severity::Error, 2, "大于 0", false,
       nullptr},
      {"e3010_const_oob.cm", diag_code::kInvalidArrayOrType, Severity::Error, 3, "越界", false,
       nullptr},
      {"e3010_index_scalar.cm", diag_code::kInvalidArrayOrType, Severity::Error, 3, "不是数组",
       false, nullptr},
      {"e3010_array_as_scalar.cm", diag_code::kInvalidArrayOrType, Severity::Error, 4,
       "不能直接作为标量值", false, nullptr},
      {"e3011_void_return_val.cm", diag_code::kInvalidReturn, Severity::Error, 2, "void 函数",
       false, nullptr},
      {"e3011_int_return_void.cm", diag_code::kInvalidReturn, Severity::Error, 2, "无值 return",
       false, nullptr},
      {"e3011_int_missing_return.cm", diag_code::kInvalidReturn, Severity::Warning, 1,
       "结构化近似检查", true, nullptr},
      {"e3012_int_main.cm", diag_code::kInvalidMainEntry, Severity::Error, 1, "void main(void)",
       false, nullptr},
      {"e3012_main_not_last.cm", diag_code::kInvalidMainEntry, Severity::Error, 4,
       "void main(void)", false, nullptr},
      {"e3012_main_with_param.cm", diag_code::kInvalidMainEntry, Severity::Error, 1,
       "void main(void)", false, nullptr},
      {"e3012_no_main.cm", diag_code::kInvalidMainEntry, Severity::Error, 1, "void main(void)",
       false, nullptr},
  };

  for (const auto& item : cases) {
    const auto source = read_text(kCmCases / "sema" / item.file);
    const auto out = compile_cminus(source);
    CHECK(out.event_violations.empty());
    CHECK_EQ(out.translation.executable, item.executable);

    const auto it = std::find_if(out.diags.items.begin(), out.diags.items.end(),
                                 [&](const Diag& d) { return d.code == item.code; });
    CHECK(it != out.diags.items.end());
    if (it == out.diags.items.end()) continue;
    const auto got_sev = static_cast<int>(it->severity);
    const auto want_sev = static_cast<int>(item.severity);
    const auto got_line = it->range.begin.line;
    CHECK_EQ(got_sev, want_sev);
    CHECK_EQ(got_line, item.line);
    CHECK(it->message.find(item.message_part) != std::string::npos);
    if (item.note_part) {
      const bool has_note =
          std::any_of(it->notes.begin(), it->notes.end(),
                      [&](const std::string& n) { return n.find(item.note_part) != std::string::npos; });
      CHECK(has_note);
    }
  }

  // 额外验证：e3009_shadow_block.cm 产生 Note 但依然可实跑，验证内外层同名变量互不覆盖。
  {
    const auto out = compile_cminus(read_text(kCmCases / "sema/e3009_shadow_block.cm"));
    CHECK(out.translation.executable);
    CHECK(out.translation.module.has_value());
    if (out.translation.module) {
      const backend::ModuleLayout layout{out.sources};
      const std::vector<int> want{2, 1};
      CHECK(run_vm(backend::compile_module(*out.translation.module, layout)) == want);
    }
  }
}

}  // namespace
