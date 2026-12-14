#include <array>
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
  CHECK_EQ(t.symbol(4).use.calls, 1U);  // 仅计过程体外部调用，自递归不计入 calls。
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

TEST_CASE("语义：形参与局部变量冲突，重复过程体照常检查且恢复符号不进 xref/S08") {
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

  // 重复过程头返回 kNoSym，但建立隐藏恢复作用域，其形参声明与过程体内引用照常检查。
  CHECK_EQ(t.begin_proc(p, site(5)), kNoSym);
  const auto dup_param = t.declare_param(x, site(5, 8));
  CHECK(dup_param != kNoSym);
  CHECK_EQ(t.block_ready(), 4);
  check_binding(t.resolve(x, U::Read, site(5, 12)), dup_param, 0);
  CHECK(!t.resolve(s.name("y"), U::Read, site(6)));
  t.end_proc();
  CHECK_EQ(t.block_ready(), 3);
  check_binding(t.resolve_call(p, 1, site(7)), pid, 0);
  t.end_program();

  CHECK(t.symbol(pid).params == std::vector<SymId>{param});
  // 隐藏恢复过程符号不进 xref，也不触发 S08“从未被调用”。
  const auto rows = t.xref();
  CHECK_EQ(rows.size(), 3U);  // pid、param、dup_param（不含隐藏恢复符号）
  CHECK_EQ(s.diags.items.size(), 3U);
  if (s.diags.items.size() == 3) {
    expect_diag(s.diags.items[0], diag_code::kDuplicateDeclaration, Severity::Error, site(3, 5),
                "x", "前次声明在第 2 行第 8 列");
    expect_diag(s.diags.items[1], diag_code::kDuplicateDeclaration, Severity::Error, site(5),
                "proc", "前次声明在第 2 行第 1 列");
    expect_diag(s.diags.items[2], diag_code::kUndeclaredName, Severity::Error, site(6), "y",
                "是否要使用“x”？");
  }

  // 专项验证：重复过程 p 体内 write(y) 恰好产生 [E3002, E3001]。
  Scenario dup;
  auto& dt = dup.table;
  const auto dp = dup.name("p");
  dt.begin_program(dup.name("demo"), site(1));
  const auto first_p = dt.begin_proc(dp, site(2));
  dt.block_ready();
  dt.end_proc();
  CHECK_EQ(dt.begin_proc(dp, site(3)), kNoSym);
  dt.block_ready();
  CHECK(!dt.resolve(dup.name("y"), U::Read, site(4)));
  dt.end_proc();
  dt.block_ready();
  check_binding(dt.resolve_call(dp, 0, site(5)), first_p, 0);
  dt.end_program();
  CHECK_EQ(dup.diags.items.size(), 2U);
  if (dup.diags.items.size() == 2) {
    expect_diag(dup.diags.items[0], diag_code::kDuplicateDeclaration, Severity::Error, site(3), "p",
                "前次声明在第 2 行第 1 列");
    expect_diag(dup.diags.items[1], diag_code::kUndeclaredName, Severity::Error, site(4), "y",
                "是否要使用“p”？");
  }
  CHECK_EQ(dt.xref().size(), 1U);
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

TEST_CASE("语义：S03 S04 S05 S06 校验用途和实参数量，失败计 references 但不进 xref") {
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
  const auto failed = t.failed_bindings();
  const std::array expected_symbols{constant, proc, var, proc, proc, proc};
  const std::array expected_uses{U::Write, U::Write, U::Call, U::Read, U::Call, U::Call};
  CHECK_EQ(failed.size(), expected_symbols.size());
  for (std::size_t i = 0; i < failed.size() && i < expected_symbols.size(); ++i) {
    CHECK_EQ(failed[i].sym, expected_symbols[i]);
    CHECK(failed[i].use == expected_uses[i]);
    CHECK_EQ(failed[i].range.begin.line, static_cast<std::uint32_t>(6 + i));
    CHECK_EQ(failed[i].code, s.diags.items.at(i).code);
  }
  if (s.diags.items.size() == 6) {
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
  }
  CHECK_EQ(t.symbol(constant).use.references, 2U);
  CHECK_EQ(t.symbol(constant).use.reads, 1U);
  CHECK(!t.symbol(constant).use.assigned);
  CHECK_EQ(t.symbol(proc).use.references, 5U);
  CHECK_EQ(t.symbol(proc).use.calls, 1U);
  CHECK_EQ(t.symbol(var).use.references, 2U);
  CHECK_EQ(t.symbol(var).use.reads, 1U);
  const auto rows = t.xref();
  CHECK_EQ(rows.size(), 4U);
  if (rows.size() == 4) {
    CHECK_EQ(rows[0].references.size(), 1U);
    CHECK_EQ(rows[1].references.size(), 1U);
    CHECK_EQ(rows[2].references.size(), 1U);
    CHECK_EQ(rows[3].references.size(), 1U);
  }

  // read(k) 仅得 [E3003]，不再附带多余的“未使用 E3008”。
  Scenario read_const;
  const auto k_name = read_const.name("k");
  read_const.table.begin_program(read_const.name("demo"), site(1));
  const auto k_id = read_const.table.declare_const(k_name, 1, site(2));
  read_const.table.block_ready();
  CHECK(!read_const.table.resolve(k_name, U::Write, site(3)));
  read_const.table.end_program();
  CHECK_EQ(read_const.diags.items.size(), 1U);
  if (read_const.diags.items.size() == 1) {
    expect_diag(read_const.diags.items[0], diag_code::kNotWritable, Severity::Error, site(3), "k",
                "声明在第 2 行第 1 列");
  }
  CHECK_EQ(read_const.table.symbol(k_id).use.references, 1U);
  CHECK(!read_const.table.symbol(k_id).use.assigned);
  CHECK(read_const.table.xref().at(0).references.empty());

  // call x 仅得 [E3004]，不再附带多余的“未使用 E3008”。
  Scenario call_var;
  const auto x_name = call_var.name("x");
  call_var.table.begin_program(call_var.name("demo"), site(1));
  const auto x_id = call_var.table.declare_var(x_name, site(2));
  call_var.table.block_ready();
  CHECK(!call_var.table.resolve_call(x_name, 0, site(3)));
  call_var.table.end_program();
  CHECK_EQ(call_var.diags.items.size(), 1U);
  if (call_var.diags.items.size() == 1) {
    expect_diag(call_var.diags.items[0], diag_code::kNotCallable, Severity::Error, site(3), "x",
                "声明在第 2 行第 1 列");
  }
  CHECK_EQ(call_var.table.symbol(x_id).use.references, 1U);
  CHECK_EQ(call_var.table.symbol(x_id).use.calls, 0U);
  CHECK(call_var.table.xref().at(0).references.empty());

  // procedure p(a) 仅被外部 call p（缺实参 S06）调用时，仅得 [E3006]，不再附带多余 E3008。
  Scenario bad_argc;
  const auto p_name = bad_argc.name("p");
  const auto a_name = bad_argc.name("a");
  bad_argc.table.begin_program(bad_argc.name("demo"), site(1));
  const auto p_id = bad_argc.table.begin_proc(p_name, site(2));
  const auto a_id = bad_argc.table.declare_param(a_name, site(2, 12));
  bad_argc.table.block_ready();
  check_binding(bad_argc.table.resolve(a_name, U::Read, site(3)), a_id, 0);
  bad_argc.table.end_proc();
  bad_argc.table.block_ready();
  CHECK(!bad_argc.table.resolve_call(p_name, 0, site(4)));
  bad_argc.table.end_program();
  CHECK_EQ(bad_argc.diags.items.size(), 1U);
  if (bad_argc.diags.items.size() == 1) {
    expect_diag(bad_argc.diags.items[0], diag_code::kArgumentMismatch, Severity::Error, site(4),
                "需要 1 个实参，收到 0 个", "声明在第 2 行第 1 列");
  }
  CHECK_EQ(bad_argc.table.symbol(p_id).use.calls, 0U);
  CHECK_EQ(bad_argc.table.symbol(p_id).use.references, 1U);
  CHECK(bad_argc.table.xref().at(0).references.empty());
}

TEST_CASE("语义：S01 拼写建议按长度阈值与唯一最近候选选择，不级联检查用途") {
  Scenario s;
  auto& t = s.table;
  t.begin_program(s.name("demo"), site(1));
  t.declare_var(s.name("count"), site(2));
  t.declare_var(s.name("abc"), site(3));
  t.declare_var(s.name("alpha"), site(4));
  t.declare_var(s.name("cat"), site(5));
  t.begin_proc(s.name("proc"), site(6));
  t.declare_var(s.name("count"), site(7));  // 遮蔽外层同名符号，不应误判为并列候选。
  t.declare_var(s.name("cut"), site(8));
  t.declare_var(s.name("cit"), site(9));
  t.block_ready();
  // 长度 > 3 允许距离 <= 2：cont -> count，alpa -> alpha。
  CHECK(!t.resolve(s.name("cont"), U::Read, site(10)));
  CHECK(!t.resolve(s.name("alpa"), U::Read, site(11)));
  // 长度 <= 3 仅允许距离 <= 1：x 不建议 abc，alp 不建议 alpha。
  CHECK(!t.resolve(s.name("x"), U::Read, site(12)));
  CHECK(!t.resolve_call(s.name("alp"), 5, site(13)));
  // 并列最近候选（cut、cit、cat 距离均为 1）：不给建议。
  CHECK(!t.resolve(s.name("cot"), U::Write, site(14)));
  CHECK(!t.resolve(s.name("omega"), U::Read, site(15)));
  CHECK(!t.resolve(kNoName, U::Read, site(16)));
  // 跳过第 0 条遮蔽 Note，核对 6 条 E3001。
  CHECK_EQ(s.diags.items.size(), 7U);
  if (s.diags.items.size() == 7) {
    const auto& d = s.diags.items;
    expect_diag(d[0], diag_code::kShadowedDeclaration, Severity::Note, site(7), "count",
                "前次声明在第 2 行第 1 列");
    expect_diag(d[1], diag_code::kUndeclaredName, Severity::Error, site(10), "cont",
                "是否要使用“count”？");
    expect_diag(d[2], diag_code::kUndeclaredName, Severity::Error, site(11), "alpa",
                "是否要使用“alpha”？");
    expect_diag(d[3], diag_code::kUndeclaredName, Severity::Error, site(12), "x");
    expect_diag(d[4], diag_code::kUndeclaredName, Severity::Error, site(13), "alp");
    expect_diag(d[5], diag_code::kUndeclaredName, Severity::Error, site(14), "cot");
    expect_diag(d[6], diag_code::kUndeclaredName, Severity::Error, site(15), "omega");
  }
  t.end_proc();
  t.block_ready();
  // 退出过程后仅剩 cat 距离 cut 为 1，唯一命中。
  CHECK(!t.resolve(s.name("cut"), U::Read, site(17)));
  CHECK_EQ(s.diags.items.back().code, diag_code::kUndeclaredName);
  CHECK_EQ(s.diags.items.back().notes.size(), 1U);
  if (!s.diags.items.back().notes.empty())
    CHECK_EQ(s.diags.items.back().notes[0], "是否要使用“cat”？");
  t.end_program();
}

TEST_CASE("语义：S08 分类报告，仅自递归过程不计入外部调用并报从未被调用") {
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

  CHECK_EQ(s.diags.items.size(), 7U);
  if (s.diags.items.size() != 7) return;
  const auto& d = s.diags.items;
  const auto code = diag_code::kUnusedDeclaration;
  expect_diag(d[0], code, Severity::Warning, site(5, 9), "未使用");
  expect_diag(d[1], code, Severity::Warning, site(5, 13), "只写不读");
  expect_diag(d[2], code, Severity::Warning, site(2), "未使用");
  expect_diag(d[3], code, Severity::Warning, site(3), "未使用");
  expect_diag(d[4], code, Severity::Warning, site(4), "只写不读");
  expect_diag(d[5], code, Severity::Warning, site(5), "从未被调用");
  expect_diag(d[6], code, Severity::Warning, site(7), "从未被调用");
  CHECK_EQ(t.symbol(rec_id).use.calls, 0U);
  CHECK_EQ(t.symbol(rec_id).use.references, 1U);
  const auto rows = t.xref();
  CHECK_EQ(rows.size(), 7U);
  if (rows.size() == 7) {
    check_xref(t, rows[0], {});
    check_xref(t, rows[6], {{site(8), U::Call, 1}});
  }

  // 嵌套子过程调用外层过程 p：属于 p 自身过程体内部调用，p 未被外部调用仍报 E3008。
  Scenario nested;
  auto& nt = nested.table;
  const auto outer_name = nested.name("p");
  const auto inner_name = nested.name("inner");
  nt.begin_program(nested.name("demo"), site(1));
  const auto outer_id = nt.begin_proc(outer_name, site(2));
  const auto inner_id = nt.begin_proc(inner_name, site(3));
  nt.block_ready();
  check_binding(nt.resolve_call(outer_name, 0, site(4)), outer_id, 2);
  nt.end_proc();
  nt.block_ready();
  check_binding(nt.resolve_call(inner_name, 0, site(5)), inner_id, 0);
  nt.end_proc();
  nt.block_ready();
  nt.end_program();
  CHECK_EQ(nt.symbol(inner_id).use.calls, 1U);
  CHECK_EQ(nt.symbol(outer_id).use.calls, 0U);
  CHECK_EQ(nt.symbol(outer_id).use.references, 1U);
  CHECK_EQ(nested.diags.items.size(), 1U);
  if (nested.diags.items.size() == 1) {
    expect_diag(nested.diags.items[0], diag_code::kUnusedDeclaration, Severity::Warning, site(2),
                "从未被调用");
  }
  const auto nested_rows = nt.xref();
  CHECK_EQ(nested_rows.size(), 2U);
  if (nested_rows.size() == 2) {
    check_xref(nt, nested_rows[0], {{site(4), U::Call, 2}});
    check_xref(nt, nested_rows[1], {{site(5), U::Call, 0}});
  }
}

}  // namespace
