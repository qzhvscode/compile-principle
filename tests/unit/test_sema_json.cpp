#include <locale>
#include <stdexcept>

#include "../../src/lex/name_table.hpp"
#include "../../src/sema/sema_json.hpp"
#include "check.hpp"

namespace {

using namespace pl0;

class IgnoreDiags final : public DiagSink {
 public:
  void report(Diag) override {}
};

class GroupedNumbers final : public std::numpunct<char> {
  char do_thousands_sep() const override { return '_'; }
  std::string do_grouping() const override { return "\3"; }
  std::string do_truename() const override { return "oui"; }
  std::string do_falsename() const override { return "non"; }
};

class ScopedLocale {
 public:
  ScopedLocale()
      : previous_(std::locale::global(std::locale(std::locale::classic(), new GroupedNumbers))) {}
  ~ScopedLocale() { std::locale::global(previous_); }

 private:
  std::locale previous_;
};

TEST_CASE("语义 JSON：可空值、隐藏恢复符号、转义与经典 locale") {
  const ScopedLocale custom_locale;
  NameTable names;
  IgnoreDiags diags;
  SymbolTable table(names, diags);
  CHECK_EQ(sema::symtab_json(table), "[]");
  CHECK_EQ(sema::xref_json(table.xref()), "[]");

  auto special = std::string{"引号\"\\\0\n\t\x1f", sizeof("引号\"\\\0\n\t\x1f") - 1};
  const auto const_name = names.intern(special);
  SourceRange decl{4, {12, 1, 1234}, {12, 2, 1235}};
  table.begin_program(kNoName, {});
  table.declare_const(const_name, 1234567, decl, 17);
  table.begin_proc(kNoName, decl);
  table.end_proc();
  table.resolve(const_name, RefUse::Read, decl, 22);
  table.end_program();

  CHECK(!table.hidden(0));
  CHECK(!table.hidden(1));
  CHECK(table.hidden(2));
  try {
    table.hidden(3);
    CHECK(false);
  } catch (const std::out_of_range&) {
    CHECK(true);
  }

  const auto symtab = sema::symtab_json(table);
  CHECK_EQ(symtab, sema::symtab_json(table.symbols(), {false, false, true}));
  CHECK(symtab.starts_with(R"([{"id":0,"name_id":null,"name":"","kind":"Proc","scope":null)"));
  CHECK(symtab.find(R"("offset":null,"value":1234567,"entry":null,"frame_size":null,"params":[])") !=
        std::string::npos);
  CHECK(symtab.find(R"("name":"引号\"\\\u0000\u000a\u0009\u001f")") != std::string::npos);
  CHECK(symtab.find(R"("assigned":false},"array":null)") != std::string::npos);
  CHECK(symtab.ends_with(R"("offset":1235}},"prov":0,"hidden":true}])"));

  const auto xref = sema::xref_json(table.xref());
  CHECK(xref.starts_with(R"([{"symbol":1,"name_id":0,"name":"引号\"\\\u0000\u000a\u0009\u001f")"));
  CHECK(xref.ends_with(R"("prov":22,"use":"read","level_diff":0}]}])"));
  CHECK(xref.find("\"symbol\":2") == std::string::npos);
}

}  // namespace
