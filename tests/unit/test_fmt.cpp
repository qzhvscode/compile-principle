// tests/unit/test_fmt.cpp —— PL/0 无损源码格式化器（src/format）。
//
// 覆盖：3 组手写基准逐字节一致、143 个用例与 500 个随机程序的幂等性与
// 语义/执行等价、空行使最多保留 1 个、错误诊断与递归下降一致、CLI 行为。

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/format/fmt.hpp"
#include "../../src/fuzz/random_program.hpp"
#include "../../src/lex/lexer.hpp"
#include "../../src/lex/name_table.hpp"
#include "../../src/parse/recursive_descent.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "../../src/vm/vm.hpp"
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

void write_text(const std::filesystem::path& path, std::string_view text) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::vector<std::filesystem::path> case_sources() {
  std::vector<std::filesystem::path> sources;
  const auto cases = repo_root() / "tests" / "cases";
  for (const auto& entry : std::filesystem::recursive_directory_iterator(cases)) {
    if (entry.is_regular_file() && entry.path().extension() == ".pl0") {
      sources.push_back(entry.path());
    }
  }
  std::ranges::sort(sources);
  return sources;
}

// ---------------------------------------------------------------------------
// 参考词法/语法诊断与语义对比
// ---------------------------------------------------------------------------

class ReferenceStream final : public TokenStream {
 public:
  ReferenceStream(std::string_view source, NameTable& names, DiagSink& diags)
      : lexer_(source, names, diags, 0) {}
  Token next() override {
    if (eof_) return eof_token_;
    Token token = lexer_.next();
    if (token.kind == TokenKind::Eof) {
      eof_ = true;
      eof_token_ = token;
    }
    return token;
  }

 private:
  Lexer lexer_;
  Token eof_token_{};
  bool eof_ = false;
};

class CollectDiags final : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

class NullEventSink final : public EventSink {
 public:
  void on_event(const Event&) override {}
};

std::vector<Diag> reference_diags(std::string_view source) {
  NameTable names;
  CollectDiags diags;
  ReferenceStream stream(source, names, diags);
  NullEventSink sink;
  parse::RecursiveDescentParser parser;
  parser.parse(stream, sink, diags);
  return diags.items;
}

bool same_diag_seq(const std::vector<Diag>& left, const std::vector<Diag>& right) {
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    const Diag& a = left[i];
    const Diag& b = right[i];
    if (a.code != b.code || a.severity != b.severity || a.message != b.message ||
        a.range.begin.line != b.range.begin.line || a.range.begin.col != b.range.begin.col ||
        a.range.begin.offset != b.range.begin.offset || a.range.end.line != b.range.end.line ||
        a.range.end.col != b.range.end.col || a.range.end.offset != b.range.end.offset) {
      return false;
    }
  }
  return true;
}

bool same_operand(const Operand& left, const Operand& right) {
  return left.kind == right.kind &&
         (left.kind == Operand::Kind::None || left.value == right.value);
}

bool same_symbol(const Symbol& left, const Symbol& right) {
  if (left.id != right.id || left.name != right.name || left.kind != right.kind ||
      left.level != right.level || left.offset != right.offset || left.value != right.value ||
      left.entry != right.entry || left.frame_size != right.frame_size ||
      left.params != right.params || left.scope != right.scope) {
    return false;
  }
  if (left.use.references != right.use.references || left.use.reads != right.use.reads ||
      left.use.calls != right.use.calls || left.use.assigned != right.use.assigned) {
    return false;
  }
  if (left.array.element_size != right.array.element_size ||
      left.array.dimensions.size() != right.array.dimensions.size()) {
    return false;
  }
  for (std::size_t i = 0; i < left.array.dimensions.size(); ++i) {
    const ArrayDimension& a = left.array.dimensions[i];
    const ArrayDimension& b = right.array.dimensions[i];
    if (a.lower != b.lower || a.upper != b.upper) return false;
  }
  return true;
}

bool same_module(const Module& left, const Module& right) {
  if (left.symbols.size() != right.symbols.size() ||
      left.functions.size() != right.functions.size()) {
    return false;
  }
  for (std::size_t i = 0; i < left.symbols.size(); ++i) {
    if (!same_symbol(left.symbols[i], right.symbols[i])) return false;
  }
  for (std::size_t i = 0; i < left.functions.size(); ++i) {
    const Function& a = left.functions[i];
    const Function& b = right.functions[i];
    if (a.proc != b.proc || a.level != b.level || a.code.size() != b.code.size()) return false;
    for (std::size_t j = 0; j < a.code.size(); ++j) {
      const Quad& qa = a.code[j];
      const Quad& qb = b.code[j];
      if (qa.op != qb.op || !same_operand(qa.a1, qb.a1) || !same_operand(qa.a2, qb.a2) ||
          !same_operand(qa.res, qb.res)) {
        return false;
      }
    }
  }
  return true;
}

bool same_ledger(const std::vector<ir::PatchEntry>& left, const std::vector<ir::PatchEntry>& right) {
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    const ir::PatchEntry& a = left[i];
    const ir::PatchEntry& b = right[i];
    if (a.seq != b.seq || a.op != b.op || a.proc != b.proc || a.inputs != b.inputs ||
        a.sites != b.sites || a.target != b.target || a.changes.size() != b.changes.size()) {
      return false;
    }
    for (std::size_t j = 0; j < a.changes.size(); ++j) {
      const ir::PatchChange& ca = a.changes[j];
      const ir::PatchChange& cb = b.changes[j];
      if (ca.index != cb.index || !same_operand(ca.before, cb.before) ||
          !same_operand(ca.after, cb.after)) {
        return false;
      }
    }
  }
  return true;
}

bool same_result(const pipeline::CompileResult& left, const pipeline::CompileResult& right) {
  if (left.executable != right.executable) return false;
  if (left.module.has_value() != right.module.has_value()) return false;
  if (left.module && !same_module(*left.module, *right.module)) return false;
  if (left.symbols.size() != right.symbols.size()) return false;
  for (std::size_t i = 0; i < left.symbols.size(); ++i) {
    if (!same_symbol(left.symbols[i], right.symbols[i])) return false;
  }
  if (left.hidden != right.hidden) return false;
  if (!same_ledger(left.ledger, right.ledger)) return false;
  if (left.diags.size() != right.diags.size()) return false;
  for (std::size_t i = 0; i < left.diags.size(); ++i) {
    if (left.diags[i].code != right.diags[i].code ||
        left.diags[i].severity != right.diags[i].severity) {
      return false;
    }
  }
  return true;
}

struct VmOutcome {
  bool threw = false;
  std::string error;
  std::vector<int> output;
  int steps = 0;
};

VmOutcome run_vm(const Module& module, std::string_view input_text) {
  backend::Program program = backend::compile_module(module);
  std::istringstream input{std::string(input_text)};
  backend::VMOptions options;
  options.maxSteps = 200000;
  VmOutcome outcome;
  std::optional<backend::VM> vm;
  try {
    vm.emplace(program, input, options);
    while (!vm->halted()) vm->step();
    outcome.output = vm->output;
    outcome.steps = vm->steps;
  } catch (const std::exception& error) {
    outcome.threw = true;
    outcome.error = error.what();
    if (vm) {
      outcome.output = vm->output;
      outcome.steps = vm->steps;
    }
  }
  return outcome;
}

void check_vm_equal(const pipeline::CompileResult& before, const pipeline::CompileResult& after,
                    std::string_view input_text) {
  if (!before.executable || !before.module || !after.executable || !after.module) return;
  const VmOutcome left = run_vm(*before.module, input_text);
  const VmOutcome right = run_vm(*after.module, input_text);
  CHECK(left.threw == right.threw);
  CHECK_EQ(left.error, right.error);
  CHECK(left.output == right.output);
  CHECK_EQ(left.steps, right.steps);
}

}  // namespace

TEST_CASE("格式化：3 组手写基准逐字节一致且幂等") {
  const auto fmt_dir = repo_root() / "tests" / "cases" / "fmt";
  for (const std::string_view name : {"basic_sections", "control_flow", "expressions_calls"}) {
    const std::string input = read_text(fmt_dir / (std::string(name) + ".in.txt"));
    const std::string expected = read_text(fmt_dir / (std::string(name) + ".out.txt"));
    CHECK(!input.empty());
    CHECK(!expected.empty());
    std::vector<Diag> diags;
    const auto formatted = format::format_pl0(input, diags);
    CHECK(formatted.has_value());
    CHECK(diags.empty());
    if (!formatted) continue;
    CHECK_EQ(*formatted, expected);
    CHECK(formatted->find('\r') == std::string::npos);
    const auto again = format::format_pl0(*formatted, diags);
    CHECK(again.has_value());
    if (again) CHECK_EQ(*again, expected);
  }
}

TEST_CASE("格式化：空行最多保留 1 个且 CRLF 归一为 LF") {
  const std::string input =
      "program p;\r\n"
      "\r\n"
      "var x\r\n"
      "\r\n"
      "\r\n"
      "begin\r\n"
      "\r\n"
      "  x := 1;\r\n"
      "\r\n"
      "\r\n"
      "  x := x + 1\r\n"
      "end\r\n";
  const std::string expected =
      "program p;\n"
      "\n"
      "var x\n"
      "\n"
      "begin\n"
      "\n"
      "  x := 1;\n"
      "\n"
      "  x := x + 1\n"
      "end\n";
  std::vector<Diag> diags;
  const auto formatted = format::format_pl0(input, diags);
  CHECK(formatted.has_value());
  if (!formatted) return;
  CHECK_EQ(*formatted, expected);
  const auto again = format::format_pl0(*formatted, diags);
  CHECK(again.has_value());
  if (again) CHECK_EQ(*again, expected);
}

TEST_CASE("格式化：全部用例幂等且语义、VM 执行等价") {
  const auto sources = case_sources();
  CHECK(sources.size() >= 143);
  std::size_t formatted_count = 0;
  std::size_t skipped_errors = 0;
  std::size_t vm_count = 0;
  for (const auto& path : sources) {
    const std::string source = read_text(path);
    std::vector<Diag> diags;
    const auto formatted = format::format_pl0(source, diags);
    if (!formatted) {
      ++skipped_errors;
      CHECK(!diags.empty());
      continue;
    }
    ++formatted_count;
    const auto again = format::format_pl0(*formatted, diags);
    CHECK(again.has_value());
    if (!again) continue;
    CHECK_EQ(*again, *formatted);
    CHECK(formatted->find('\r') == std::string::npos);
    CHECK(!formatted->empty() && formatted->back() == '\n');
    if (formatted->size() >= 2) CHECK(formatted->at(formatted->size() - 2) != '\n');

    parse::RecursiveDescentParser before_parser;
    parse::RecursiveDescentParser after_parser;
    const auto before = pipeline::compile_source(source, before_parser);
    const auto after = pipeline::compile_source(*formatted, after_parser);
    CHECK(same_result(before, after));
    if (before.executable && before.module && after.executable && after.module) {
      ++vm_count;
    }
    check_vm_equal(before, after, "4 7 10 13 16 19 22 25\n");
  }
  CHECK(formatted_count >= 107);
  CHECK(skipped_errors >= 31);
  CHECK(vm_count >= 80);
}

TEST_CASE("格式化：500 个随机程序幂等且语义、VM 执行等价") {
  constexpr std::uint32_t kPerMode = 250;
  std::size_t checked = 0;
  for (int mode = 0; mode < 2; ++mode) {
    for (std::uint32_t seed = 1; seed <= kPerMode; ++seed) {
      fuzz::RandomProgramOptions options;
      options.seed = seed;
      options.shadow = mode == 1;
      const std::string source = fuzz::generate_program(options);
      std::vector<Diag> diags;
      const auto formatted = format::format_pl0(source, diags);
      CHECK(formatted.has_value());
      if (!formatted) continue;
      const auto again = format::format_pl0(*formatted, diags);
      CHECK(again.has_value());
      if (!again) continue;
      CHECK_EQ(*again, *formatted);
      ++checked;

      parse::RecursiveDescentParser before_parser;
      parse::RecursiveDescentParser after_parser;
      const auto before = pipeline::compile_source(source, before_parser);
      const auto after = pipeline::compile_source(*formatted, after_parser);
      CHECK(same_result(before, after));
      check_vm_equal(before, after, "3 5 7 11\n");
    }
  }
  CHECK_EQ(checked, std::size_t{500});
}

TEST_CASE("格式化：错误输入返回 nullopt 且诊断与递归下降一致") {
  const std::array<std::string_view, 3> paths = {
      "tests/cases/errors/syntax/e2003-program-semicolon/prog.pl0",
      "tests/cases/errors/syntax/e2010-empty-body/prog.pl0",
      "tests/cases/lex/invalid_character/prog.pl0",
  };
  for (const std::string_view relative : paths) {
    const std::string source = read_text(repo_root() / std::filesystem::path(relative));
    std::vector<Diag> diags;
    const auto formatted = format::format_pl0(source, diags);
    CHECK(!formatted.has_value());
    CHECK(!diags.empty());
    const std::vector<Diag> reference = reference_diags(source);
    CHECK(same_diag_seq(diags, reference));

    // 再次调用时清理上一次留下的诊断，不累积。
    std::vector<Diag> second;
    const auto retry = format::format_pl0(source, second);
    CHECK(!retry.has_value());
    CHECK(same_diag_seq(second, reference));
  }
}

TEST_CASE("格式化：pl0 fmt 命令行 --check/--write、默认输出与参数检查") {
  std::error_code ec;
  const auto temp = std::filesystem::temp_directory_path(ec);
  CHECK(!ec);
  if (ec) return;
  const auto path = temp / "pl0_fmt_unit_test.pl0";
  const std::string flat =
      read_text(repo_root() / "tests" / "cases" / "fmt" / "basic_sections.in.txt");
  const std::string expected =
      read_text(repo_root() / "tests" / "cases" / "fmt" / "basic_sections.out.txt");
  write_text(path, flat);

  CHECK_EQ(format::run_fmt_command({path.string(), "--check"}), 1);
  CHECK_EQ(format::run_fmt_command({path.string(), "--write"}), 0);
  const std::string written = read_text(path);
  CHECK_EQ(written, expected);
  CHECK_EQ(format::run_fmt_command({path.string(), "--check"}), 0);

  std::ostringstream capture;
  std::streambuf* previous = std::cout.rdbuf(capture.rdbuf());
  const int rc = format::run_fmt_command({path.string()});
  std::cout.rdbuf(previous);
  CHECK_EQ(rc, 0);
  const std::string stdout_text = capture.str();
  CHECK_EQ(stdout_text, expected);

  CHECK_EQ(format::run_fmt_command({}), 2);
  CHECK_EQ(format::run_fmt_command({path.string(), "--check", "--write"}), 2);
  CHECK_EQ(format::run_fmt_command({path.string(), "--unknown"}), 2);

  std::error_code remove_ec;
  std::filesystem::remove(path, remove_ec);
  CHECK(!std::filesystem::exists(path));
}
