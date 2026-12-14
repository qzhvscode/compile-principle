#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/lex/name_table.hpp"
#include "../../src/sema/symbol_table.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using U = RefUse;
using K = SymKind;

class Diags : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

struct Scenario {
  NameTable names;
  Diags diags;
  SymbolTable table{names, diags};

  NameId name(std::string_view text) { return names.intern(text); }
};

SourceRange site(std::uint32_t line, std::uint32_t col = 1, std::uint32_t width = 1) {
  const auto offset = line * 100 + col;
  return {4, {line, col, offset}, {line, col + width, offset + width}};
}

std::string read_fixture(std::string_view name) {
  const auto path = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases/m0" /
                    std::string{name} / "prog.pl0";
  std::ifstream file(path, std::ios::binary);
  CHECK(file.is_open());
  return {std::istreambuf_iterator<char>{file}, {}};
}

SourceRange fixture_site(std::string_view source, std::uint32_t line, std::uint32_t col,
                         std::string_view name) {
  auto start = std::size_t{0};
  for (std::uint32_t i = 1; i < line; ++i) {
    start = source.find('\n', start);
    CHECK(start != std::string_view::npos);
    if (start == std::string_view::npos) return {};
    ++start;
  }
  const auto offset = static_cast<std::uint32_t>(start) + col - 1;
  const auto width = static_cast<std::uint32_t>(name.size());
  CHECK(offset <= source.size());
  if (offset > source.size()) return {};
  CHECK_EQ(source.substr(offset, width), name);
  return {0, {line, col, offset}, {line, col + width, offset + width}};
}

void check_range(SourceRange got, SourceRange want) {
  CHECK_EQ(got.file, want.file);
  CHECK_EQ(got.begin.line, want.begin.line);
  CHECK_EQ(got.begin.col, want.begin.col);
  CHECK_EQ(got.begin.offset, want.begin.offset);
  CHECK_EQ(got.end.line, want.end.line);
  CHECK_EQ(got.end.col, want.end.col);
  CHECK_EQ(got.end.offset, want.end.offset);
}

void check_binding(Resolution got, SymId symbol, std::int32_t diff) {
  CHECK(got);
  CHECK_EQ(got.symbol, symbol);
  CHECK_EQ(got.level_diff, diff);
}

void check_decl(const SymbolTable& table, SymId id, std::string_view name, SymKind kind,
                std::int32_t level, SymId owner, std::int32_t offset, SourceRange range) {
  const auto& decl = table.symbol(id);
  CHECK_EQ(decl.id, id);
  CHECK_EQ(decl.name, name);
  CHECK(decl.kind == kind);
  CHECK_EQ(decl.level, level);
  CHECK_EQ(decl.scope, owner);
  CHECK_EQ(decl.offset, offset);
  check_range(decl.decl, range);
}

void check_xref(const SymbolTable& table, const XrefEntry& row,
                std::initializer_list<Reference> expected) {
  const auto& decl = table.symbol(row.symbol);
  CHECK_EQ(row.name_id, decl.name_id);
  CHECK_EQ(row.name, decl.name);
  CHECK(row.kind == decl.kind);
  CHECK_EQ(row.level, decl.level);
  CHECK_EQ(row.prov, decl.prov);
  check_range(row.decl, decl.decl);
  if (decl.kind == K::Var || decl.kind == K::Param) {
    CHECK(row.offset == decl.offset);
  } else {
    CHECK(!row.offset);
  }
  CHECK_EQ(row.references.size(), expected.size());
  if (row.references.size() != expected.size()) return;

  std::size_t index = 0;
  for (const auto& ref : expected) {
    const auto& actual = row.references[index++];
    check_range(actual.range, ref.range);
    CHECK(actual.use == ref.use);
    CHECK_EQ(actual.level_diff, ref.level_diff);
    CHECK_EQ(actual.prov, ref.prov);
  }
  CHECK_EQ(decl.use.references, expected.size());
}

void expect_diag(const Diag& d, DiagCode code, Severity severity, SourceRange range,
                 std::string_view message, std::string_view note = {}) {
  CHECK_EQ(d.code, code);
  CHECK(d.severity == severity);
  check_range(d.range, range);
  CHECK(d.message.find(message) != std::string::npos);
  if (note.empty()) {
    CHECK(d.notes.empty());
  } else {
    CHECK_EQ(d.notes.size(), 1U);
    if (d.notes.size() == 1) CHECK_EQ(d.notes.front(), note);
  }
}

TEST_CASE("语义：嵌套调用的符号、帧、层差和完整 xref 与手算一致") {
  const auto source = read_fixture("nested_call");
  if (source.empty()) return;
  const auto p = [&](std::uint32_t line, std::uint32_t col, std::string_view word) {
    return fixture_site(source, line, col, word);
  };
  Scenario s;
  auto& t = s.table;
  const auto main = s.name("nestedcall");
  const auto sum = s.name("sum");
  const auto outer = s.name("outer");
  const auto limit = s.name("limit");
  const auto k = s.name("k");
  const auto inner = s.name("inner");
  const auto delta = s.name("delta");

  // NontermId::Prog / ActionId::ProgramBegin；VarItem / DeclareVar。
  CHECK_EQ(t.begin_program(main, p(1, 9, "nestedcall")), 0U);
  CHECK_EQ(t.declare_var(sum, p(2, 5, "sum"), 21), 1U);
  // ProcItem / ProcBegin；FormalItem / DeclareParam；VarItem / DeclareVar。
  CHECK_EQ(t.begin_proc(outer, p(3, 11, "outer")), 2U);
  CHECK_EQ(t.declare_param(limit, p(3, 17, "limit")), 3U);
  CHECK_EQ(t.declare_var(k, p(4, 7, "k")), 4U);
  CHECK_EQ(t.begin_proc(inner, p(5, 13, "inner")), 5U);
  CHECK_EQ(t.declare_param(delta, p(5, 19, "delta")), 6U);

  // Block / BlockReady；Factor / LoadName 两次；Statement / Assign；ProcItem / ProcEnd。
  CHECK_EQ(t.block_ready(), 4);
  check_binding(t.resolve(sum, U::Read, p(6, 18, "sum"), 61), 1, 2);
  check_binding(t.resolve(delta, U::Read, p(6, 24, "delta")), 6, 0);
  check_binding(t.resolve(sum, U::Write, p(6, 11, "sum"), 62), 1, 2);
  t.end_proc();

  // Block / BlockReady；Factor / LoadName，Statement / Assign。
  CHECK_EQ(t.block_ready(), 5);
  check_binding(t.resolve(limit, U::Read, p(7, 14, "limit")), 3, 0);
  check_binding(t.resolve(k, U::Write, p(7, 9, "k")), 4, 0);
  // Factor / LoadName 出现在 ActualItem / Argument 前；Statement / Call。
  check_binding(t.resolve(k, U::Read, p(7, 32, "k")), 4, 0);
  check_binding(t.resolve_call(inner, 1, p(7, 26, "inner")), 5, 0);
  t.end_proc();

  // Block / BlockReady；Statement / Assign、Call；Factor / LoadName；Prog / ProgramEnd。
  CHECK_EQ(t.block_ready(), 4);
  check_binding(t.resolve(sum, U::Write, p(8, 7, "sum")), 1, 0);
  check_binding(t.resolve_call(outer, 1, p(8, 22, "outer")), 2, 0);
  check_binding(t.resolve(sum, U::Read, p(8, 38, "sum")), 1, 0);
  t.end_program();

  CHECK(s.diags.items.empty());
  CHECK_EQ(t.symbols().size(), 7U);
  check_decl(t, 0, "nestedcall", K::Proc, -1, kNoSym, 0, p(1, 9, "nestedcall"));
  check_decl(t, 1, "sum", K::Var, 0, 0, 3, p(2, 5, "sum"));
  check_decl(t, 2, "outer", K::Proc, 0, 0, 0, p(3, 11, "outer"));
  check_decl(t, 3, "limit", K::Param, 1, 2, 3, p(3, 17, "limit"));
  check_decl(t, 4, "k", K::Var, 1, 2, 4, p(4, 7, "k"));
  check_decl(t, 5, "inner", K::Proc, 1, 2, 0, p(5, 13, "inner"));
  check_decl(t, 6, "delta", K::Param, 2, 5, 3, p(5, 19, "delta"));
  CHECK_EQ(t.symbol(0).frame_size, 4);
  CHECK_EQ(t.symbol(2).frame_size, 5);
  CHECK_EQ(t.symbol(5).frame_size, 4);
  CHECK(t.symbol(2).params == std::vector<SymId>{3});
  CHECK(t.symbol(5).params == std::vector<SymId>{6});
  CHECK_EQ(t.symbol(1).prov, 21U);
  CHECK_EQ(t.symbol(1).use.reads, 2U);
  CHECK(t.symbol(1).use.assigned);

  const auto rows = t.xref();
  CHECK_EQ(rows.size(), 6U);
  if (rows.size() != 6) return;
  for (std::size_t i = 0; i < rows.size(); ++i) CHECK_EQ(rows[i].symbol, i + 1);
  check_xref(t, rows[0],
             {{p(6, 11, "sum"), U::Write, 2, 62},
              {p(6, 18, "sum"), U::Read, 2, 61},
              {p(8, 7, "sum"), U::Write, 0},
              {p(8, 38, "sum"), U::Read, 0}});
  check_xref(t, rows[1], {{p(8, 22, "outer"), U::Call, 0}});
  check_xref(t, rows[2], {{p(7, 14, "limit"), U::Read, 0}});
  check_xref(t, rows[3], {{p(7, 9, "k"), U::Write, 0}, {p(7, 32, "k"), U::Read, 0}});
  check_xref(t, rows[4], {{p(7, 26, "inner"), U::Call, 0}});
  check_xref(t, rows[5], {{p(6, 24, "delta"), U::Read, 0}});
}

TEST_CASE("语义：阶乘手算的递归调用、声明层和 xref") {
  const auto source = read_fixture("fact_recursive");
  if (source.empty()) return;
  const auto p = [&](std::uint32_t line, std::uint32_t col, std::string_view word) {
    return fixture_site(source, line, col, word);
  };
  Scenario s;
  auto& t = s.table;
  const auto demo = s.name("demo");
  const auto max = s.name("max");
  const auto n = s.name("n");
  const auto r = s.name("r");
  const auto fact = s.name("fact");
  const auto k = s.name("k");

  // NontermId::Prog / ActionId::ProgramBegin；ConstItem / DeclareConst；VarItem / DeclareVar。
  CHECK_EQ(t.begin_program(demo, p(1, 9, "demo")), 0U);
  CHECK_EQ(t.declare_const(max, 10, p(2, 7, "max")), 1U);
  CHECK_EQ(t.declare_var(n, p(3, 5, "n")), 2U);
  CHECK_EQ(t.declare_var(r, p(3, 8, "r")), 3U);
  // ProcItem / ProcBegin；FormalItem / DeclareParam；Block / BlockReady。
  CHECK_EQ(t.begin_proc(fact, p(4, 11, "fact")), 4U);
  CHECK_EQ(t.declare_param(k, p(4, 16, "k")), 5U);
  CHECK_EQ(t.block_ready(), 4);
  // Factor / LoadName，Statement / Assign；Factor / LoadName，Statement / Call。
  check_binding(t.resolve(k, U::Read, p(6, 8, "k")), 5, 0);
  check_binding(t.resolve(r, U::Write, p(6, 20, "r")), 3, 1);
  check_binding(t.resolve(k, U::Read, p(7, 26, "k")), 5, 0);
  check_binding(t.resolve_call(fact, 1, p(7, 21, "fact")), 4, 1);
  check_binding(t.resolve(r, U::Read, p(7, 39, "r")), 3, 1);
  check_binding(t.resolve(k, U::Read, p(7, 43, "k")), 5, 0);
  check_binding(t.resolve(r, U::Write, p(7, 34, "r")), 3, 1);
  t.end_proc();  // ProcItem / ProcEnd。
  CHECK_EQ(t.block_ready(), 5);
  check_binding(t.resolve(n, U::Write, p(10, 8, "n")), 2, 0);  // ReadItem / Read。
  check_binding(t.resolve(n, U::Read, p(11, 6, "n")), 2, 0);
  check_binding(t.resolve(max, U::Read, p(11, 10, "max")), 1, 0);
  check_binding(t.resolve(n, U::Read, p(11, 49, "n")), 2, 0);
  check_binding(t.resolve_call(fact, 1, p(11, 44, "fact")), 4, 0);
  check_binding(t.resolve(r, U::Read, p(11, 59, "r")), 3, 0);
  t.end_program();  // Prog / ProgramEnd。

  CHECK(s.diags.items.empty());
  CHECK_EQ(t.symbols().size(), 6U);
  check_decl(t, 0, "demo", K::Proc, -1, kNoSym, 0, p(1, 9, "demo"));
  check_decl(t, 1, "max", K::Const, 0, 0, 0, p(2, 7, "max"));
  check_decl(t, 2, "n", K::Var, 0, 0, 3, p(3, 5, "n"));
  check_decl(t, 3, "r", K::Var, 0, 0, 4, p(3, 8, "r"));
  check_decl(t, 4, "fact", K::Proc, 0, 0, 0, p(4, 11, "fact"));
  check_decl(t, 5, "k", K::Param, 1, 4, 3, p(4, 16, "k"));
  CHECK_EQ(t.symbol(0).frame_size, 5);
  CHECK_EQ(t.symbol(4).frame_size, 4);
  CHECK_EQ(t.symbol(1).value, 10);
  CHECK(t.symbol(4).params == std::vector<SymId>{5});
  CHECK_EQ(t.symbol(4).use.calls, 2U);
  const auto rows = t.xref();
  CHECK_EQ(rows.size(), 5U);
  if (rows.size() != 5) return;
  for (std::size_t i = 0; i < rows.size(); ++i) CHECK_EQ(rows[i].symbol, i + 1);
  check_xref(t, rows[0], {{p(11, 10, "max"), U::Read, 0}});
  check_xref(
      t, rows[1],
      {{p(10, 8, "n"), U::Write, 0}, {p(11, 6, "n"), U::Read, 0}, {p(11, 49, "n"), U::Read, 0}});
  check_xref(t, rows[2],
             {{p(6, 20, "r"), U::Write, 1},
              {p(7, 34, "r"), U::Write, 1},
              {p(7, 39, "r"), U::Read, 1},
              {p(11, 59, "r"), U::Read, 0}});
  check_xref(t, rows[3], {{p(7, 21, "fact"), U::Call, 1}, {p(11, 44, "fact"), U::Call, 0}});
  check_xref(
      t, rows[4],
      {{p(6, 8, "k"), U::Read, 0}, {p(7, 26, "k"), U::Read, 0}, {p(7, 43, "k"), U::Read, 0}});
}

TEST_CASE("语义：主程序名不参加查找，同层兄弟过程各有局部表") {
  Scenario s;
  auto& t = s.table;
  const auto demo = s.name("demo");
  const auto left = s.name("left");
  const auto right = s.name("right");
  const auto local = s.name("local");
  // Prog / ProgramBegin；两个 ProcItem / ProcBegin、VarItem / DeclareVar、ProcEnd。
  t.begin_program(demo, site(1));
  const auto l = t.begin_proc(left, site(2));
  const auto lv = t.declare_var(local, site(3));
  CHECK_EQ(t.block_ready(), 4);
  CHECK(!t.resolve_call(demo, 0, site(4)));
  check_binding(t.resolve(local, U::Read, site(5)), lv, 0);
  t.end_proc();
  const auto r = t.begin_proc(right, site(6));
  const auto rv = t.declare_var(local, site(7));
  CHECK_EQ(t.block_ready(), 4);
  check_binding(t.resolve(local, U::Read, site(8)), rv, 0);
  check_binding(t.resolve_call(left, 0, site(9)), l, 1);
  t.end_proc();
  CHECK_EQ(t.block_ready(), 3);
  check_binding(t.resolve_call(right, 0, site(10)), r, 0);
  t.end_program();
  CHECK_EQ(t.symbol(lv).scope, l);
  CHECK_EQ(t.symbol(rv).scope, r);
  CHECK_EQ(t.symbol(lv).offset, 3);
  CHECK_EQ(t.symbol(rv).offset, 3);
  CHECK_EQ(s.diags.items.size(), 1U);
  if (s.diags.items.size() == 1) {
    expect_diag(s.diags.items[0], diag_code::kUndeclaredName, Severity::Error, site(4), "demo");
  }

  // Prog / ProgramBegin；VarItem / DeclareVar 可复用程序名。
  Scenario same;
  const auto program = same.name("demo");
  same.table.begin_program(program, site(1));
  CHECK_EQ(same.table.declare_var(program, site(2)), 1U);
  CHECK_EQ(same.table.block_ready(), 4);
  check_binding(same.table.resolve(program, U::Read, site(3)), 1, 0);
  same.table.end_program();
  CHECK(same.diags.items.empty());
}

TEST_CASE("语义：形参与局部变量冲突，坏过程头保持作用域平衡") {
  Scenario s;
  auto& t = s.table;
  const auto p = s.name("proc");
  const auto x = s.name("x");
  t.begin_program(s.name("demo"), site(1));
  const auto pid = t.begin_proc(p, site(2));
  // ProcItem / ProcBegin；FormalItem / DeclareParam；VarItem / DeclareVar。
  const auto param = t.declare_param(x, site(2, 8));
  CHECK_EQ(t.declare_var(x, site(3, 5)), kNoSym);
  CHECK_EQ(t.block_ready(), 4);
  check_binding(t.resolve(x, U::Read, site(4)), param, 0);
  t.end_proc();

  CHECK_EQ(t.begin_proc(p, site(5)), kNoSym);
  CHECK_EQ(t.declare_param(x, site(5, 8)), kNoSym);
  CHECK_EQ(t.block_ready(), 0);
  CHECK(!t.resolve(s.name("missing"), U::Read, site(6)));
  t.end_proc();
  CHECK_EQ(t.block_ready(), 3);
  check_binding(t.resolve_call(p, 1, site(7)), pid, 0);
  t.end_program();
  CHECK_EQ(t.symbols().size(), 3U);
  CHECK(t.symbol(pid).params == std::vector<SymId>{param});
  CHECK_EQ(s.diags.items.size(), 2U);
  if (s.diags.items.size() != 2) return;
  expect_diag(s.diags.items[0], diag_code::kDuplicateDeclaration, Severity::Error, site(3, 5), "x",
              "前次声明在第 2 行第 8 列");
  expect_diag(s.diags.items[1], diag_code::kDuplicateDeclaration, Severity::Error, site(5), "proc",
              "前次声明在第 2 行第 1 列");
}

TEST_CASE("语义：形参遮蔽过程自身和最近外层名字均提示 E3009") {
  Scenario s;
  auto& t = s.table;
  const auto p = s.name("p");
  const auto x = s.name("x");
  t.begin_program(s.name("demo"), site(1));
  const auto global = t.declare_var(x, site(2));
  const auto proc = t.begin_proc(p, site(3));
  // FormalItem / DeclareParam 找到父作用域中的过程名和外层变量。
  const auto pp = t.declare_param(p, site(3, 8));
  const auto px = t.declare_param(x, site(3, 11));
  CHECK_EQ(t.block_ready(), 5);
  check_binding(t.resolve(p, U::Read, site(4)), pp, 0);
  check_binding(t.resolve(x, U::Read, site(4, 5)), px, 0);
  CHECK(!t.resolve_call(p, 2, site(5)));
  t.end_proc();
  CHECK_EQ(t.block_ready(), 4);
  check_binding(t.resolve(x, U::Read, site(6)), global, 0);
  check_binding(t.resolve_call(p, 2, site(7)), proc, 0);
  t.end_program();
  CHECK_EQ(s.diags.items.size(), 3U);
  if (s.diags.items.size() != 3) return;
  expect_diag(s.diags.items[0], diag_code::kShadowedDeclaration, Severity::Note, site(3, 8), "p",
              "前次声明在第 3 行第 1 列");
  expect_diag(s.diags.items[1], diag_code::kShadowedDeclaration, Severity::Note, site(3, 11), "x",
              "前次声明在第 2 行第 1 列");
  expect_diag(s.diags.items[2], diag_code::kNotCallable, Severity::Error, site(5), "p",
              "声明在第 3 行第 8 列");
}

TEST_CASE("语义：S03 S04 S05 S06 校验用途和实参数量，失败不登记 xref") {
  Scenario s;
  auto& t = s.table;
  const auto c = s.name("constant");
  const auto v = s.name("value");
  const auto p = s.name("proc");
  const auto arg = s.name("arg");
  t.begin_program(s.name("demo"), site(1));
  const auto constant = t.declare_const(c, 1, site(2));
  const auto var = t.declare_var(v, site(3));
  const auto proc = t.begin_proc(p, site(4));
  const auto formal = t.declare_param(arg, site(4, 10));
  t.block_ready();
  check_binding(t.resolve(arg, U::Read, site(5)), formal, 0);
  t.end_proc();
  t.block_ready();

  // Statement / Assign，ReadItem / Read，Statement / Call，Factor / LoadName。
  CHECK(!t.resolve(c, U::Write, site(6)));
  CHECK(!t.resolve(p, U::Write, site(7)));
  CHECK(!t.resolve_call(v, 0, site(8)));
  CHECK(!t.resolve(p, U::Read, site(9)));
  CHECK(!t.resolve_call(p, 0, site(10)));
  CHECK(!t.resolve_call(p, 2, site(11)));
  check_binding(t.resolve(c, U::Read, site(12)), constant, 0);
  check_binding(t.resolve(v, U::Read, site(13)), var, 0);
  check_binding(t.resolve_call(p, 1, site(14)), proc, 0);
  t.end_program();
  CHECK_EQ(s.diags.items.size(), 6U);
  if (s.diags.items.size() != 6) return;
  const auto& d = s.diags.items;
  expect_diag(d[0], diag_code::kNotWritable, Severity::Error, site(6), "constant",
              "声明在第 2 行第 1 列");
  expect_diag(d[1], diag_code::kNotWritable, Severity::Error, site(7), "proc",
              "声明在第 4 行第 1 列");
  expect_diag(d[2], diag_code::kNotCallable, Severity::Error, site(8), "value",
              "声明在第 3 行第 1 列");
  expect_diag(d[3], diag_code::kNotAValue, Severity::Error, site(9), "proc",
              "声明在第 4 行第 1 列");
  expect_diag(d[4], diag_code::kArgumentMismatch, Severity::Error, site(10),
              "需要 1 个实参，收到 0 个", "声明在第 4 行第 1 列");
  expect_diag(d[5], diag_code::kArgumentMismatch, Severity::Error, site(11),
              "需要 1 个实参，收到 2 个", "声明在第 4 行第 1 列");
  CHECK_EQ(t.symbol(constant).use.references, 1U);
  CHECK(!t.symbol(constant).use.assigned);
  CHECK_EQ(t.symbol(proc).use.calls, 1U);
  CHECK_EQ(t.symbol(var).use.references, 1U);
}

TEST_CASE("语义：S01 拼写建议按距离和层次选择，不级联检查用途") {
  Scenario s;
  auto& t = s.table;
  t.begin_program(s.name("demo"), site(1));
  t.declare_var(s.name("alpha"), site(2));
  t.declare_var(s.name("cat"), site(3));
  t.begin_proc(s.name("proc"), site(4));
  t.declare_var(s.name("cut"), site(5));
  t.declare_var(s.name("cit"), site(6));
  t.block_ready();
  // Factor / LoadName、Statement / Call 与 Assign：失败绑定各只报告一次 S01。
  CHECK(!t.resolve(s.name("alpa"), U::Read, site(7)));
  CHECK(!t.resolve_call(s.name("alp"), 5, site(8)));
  CHECK(!t.resolve(s.name("cot"), U::Write, site(9)));
  CHECK(!t.resolve(s.name("omega"), U::Read, site(10)));
  CHECK(!t.resolve(kNoName, U::Read, site(11)));
  CHECK_EQ(s.diags.items.size(), 4U);
  if (s.diags.items.size() == 4) {
    const auto& d = s.diags.items;
    expect_diag(d[0], diag_code::kUndeclaredName, Severity::Error, site(7), "alpa",
                "是否要使用“alpha”？");
    expect_diag(d[1], diag_code::kUndeclaredName, Severity::Error, site(8), "alp",
                "是否要使用“alpha”？");
    expect_diag(d[2], diag_code::kUndeclaredName, Severity::Error, site(9), "cot",
                "是否要使用“cit”？");
    expect_diag(d[3], diag_code::kUndeclaredName, Severity::Error, site(10), "omega");
  }
  t.end_proc();
  t.block_ready();
  CHECK(!t.resolve(s.name("cut"), U::Read, site(12)));
  CHECK_EQ(s.diags.items.back().code, diag_code::kUndeclaredName);
  CHECK_EQ(s.diags.items.back().notes.size(), 1U);
  if (!s.diags.items.back().notes.empty())
    CHECK_EQ(s.diags.items.back().notes[0], "是否要使用“cat”？");
  t.end_program();
}

TEST_CASE("语义：S08 分类报告，成功自调用计入 calls") {
  Scenario s;
  auto& t = s.table;
  t.begin_program(s.name("demo"), site(1));
  t.declare_const(s.name("unused"), 1, site(2));
  t.declare_var(s.name("alsoUnused"), site(3));
  const auto sink = s.name("result");
  t.declare_var(sink, site(4));
  t.begin_proc(s.name("never"), site(5));
  t.declare_param(s.name("arg"), site(5, 9));
  const auto arg = s.name("written");
  const auto written = t.declare_param(arg, site(5, 13));
  t.block_ready();
  check_binding(t.resolve(arg, U::Write, site(6)), written, 0);
  t.end_proc();  // ProcItem / ProcEnd：检查形参与局部声明。
  const auto rec = s.name("recursive");
  const auto rec_id = t.begin_proc(rec, site(7));
  t.block_ready();
  check_binding(t.resolve_call(rec, 0, site(8)), rec_id, 1);
  t.end_proc();
  t.block_ready();
  CHECK(t.resolve(sink, U::Write, site(9)));
  t.end_program();  // Prog / ProgramEnd：检查主程序块中的用户声明。

  CHECK_EQ(s.diags.items.size(), 6U);
  if (s.diags.items.size() != 6) return;
  const auto& d = s.diags.items;
  const auto code = diag_code::kUnusedDeclaration;
  expect_diag(d[0], code, Severity::Warning, site(5, 9), "未使用");
  expect_diag(d[1], code, Severity::Warning, site(5, 13), "只写不读");
  expect_diag(d[2], code, Severity::Warning, site(2), "未使用");
  expect_diag(d[3], code, Severity::Warning, site(3), "未使用");
  expect_diag(d[4], code, Severity::Warning, site(4), "只写不读");
  expect_diag(d[5], code, Severity::Warning, site(5), "从未被调用");
  CHECK_EQ(t.symbol(rec_id).use.calls, 1U);
  const auto rows = t.xref();
  CHECK_EQ(rows.size(), 7U);
  if (rows.size() == 7) {
    check_xref(t, rows[0], {});
    check_xref(t, rows[6], {{site(8), U::Call, 1}});
  }
}

}  // namespace
