// C− 管线、按位置讲解、语言探测与 quiz 扩展操作名表的端到端单元测试。
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/cminus/lexer.hpp"
#include "../../src/cminus/parser.hpp"
#include "../../src/cminus/translator.hpp"
#include "../../src/pipeline/cminus.hpp"
#include "check.hpp"

namespace pl0::quiz {
std::string quad_excerpt_text(const Module& module, const Function& fn, std::size_t begin,
                              std::size_t end);
}

namespace {

using namespace pl0;
namespace fs = std::filesystem;

const auto kRoot = fs::path(__FILE__).parent_path().parent_path().parent_path();
const auto kCmCases = kRoot / "tests/cases/cminus";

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

bool quad_same(const Quad& a, const Quad& b) {
  return a.op == b.op && a.a1.kind == b.a1.kind && a.a1.value == b.a1.value &&
         a.a2.kind == b.a2.kind && a.a2.value == b.a2.value && a.res.kind == b.res.kind &&
         a.res.value == b.res.value;
}

TEST_CASE("C− 端到端管线：compile_cminus 与 CMinusTranslator 四元式逐条一致") {
  for (std::string_view name : {"gcd", "sort"}) {
    const auto source = read_text(kCmCases / name / "prog.cm");
    const auto piped = pipeline::compile_cminus(source, {.validate_events = true});
    CHECK(piped.executable);
    CHECK(piped.module.has_value());
    CHECK(piped.diags.empty());
    CHECK(piped.violations.empty());
    CHECK(!piped.tokens.empty());
    CHECK(!piped.symbols.empty());
    CHECK_EQ(piped.hidden.size(), piped.symbols.size());

    NameTable names;
    CollectDiags diags;
    explain::ProvRegistry registry;
    cminus::CMinusTranslator translator(names, diags, registry);
    cminus::CMinusLexer lexer(source, names, translator.diagnostics());
    cminus::CMinusParser parser;
    parser.parse(lexer, translator, translator.diagnostics());
    const auto direct = translator.finish();
    CHECK(direct.executable);
    CHECK(direct.module.has_value());
    if (!piped.module || !direct.module) continue;

    const auto& pm = *piped.module;
    const auto& dm = *direct.module;
    const auto fn_a = pm.functions.size();
    const auto fn_b = dm.functions.size();
    CHECK_EQ(fn_a, fn_b);
    for (std::size_t f = 0; f < std::min(fn_a, fn_b); ++f) {
      const auto n1 = pm.functions[f].code.size();
      const auto n2 = dm.functions[f].code.size();
      CHECK_EQ(n1, n2);
      for (std::size_t i = 0; i < std::min(n1, n2); ++i) {
        CHECK(quad_same(pm.functions[f].code[i], dm.functions[f].code[i]));
      }
    }
  }
}

TEST_CASE("C− 讲解索引：gcd 第 5 行命中 RetVal/Jmp 及 PCode 精确行号") {
  const auto source = read_text(kCmCases / "gcd/prog.cm");
  auto result = pipeline::compile_cminus(source);
  CHECK(result.executable);
  CHECK(result.module.has_value());
  if (!result.module) return;

  const auto program =
      backend::compile_module(*result.module, {result.sources}, false, nullptr, &result.registry);
  std::vector<explain::DownstreamRecord> downstream;
  for (std::size_t pc = 0; pc < program.code.size(); ++pc) {
    const auto& ins = program.code[pc];
    if (!ins.prov) continue;
    const auto& rec = result.registry.at(ins.prov);
    downstream.push_back(
        {Stage::PCode, ins.prov, "PC=" + std::to_string(pc) + " " + pl0::to_string(ins),
         rec.parents.front(), rec.range ? std::optional{rec.range->begin.line} : std::nullopt,
         true});
  }

  // 第 5 行 "   else return gcd(v,u-u/v*v);" 的分号位置 5:30 触发 @return_value，命中 RetVal 与 Jmp。
  const auto ret_report = pipeline::explain_cminus_at(result, 5, 30, downstream);
  CHECK(ret_report.token.has_value());
  const bool hit_retval = std::any_of(ret_report.quads.begin(), ret_report.quads.end(),
                                      [](const explain::QuadFact& q) {
                                        return q.text.find("RetVal") != std::string::npos;
                                      });
  const bool hit_jmp = std::any_of(ret_report.quads.begin(), ret_report.quads.end(),
                                   [](const explain::QuadFact& q) {
                                     return q.text.find("Jmp") != std::string::npos;
                                   });
  const bool hit_pcode_line5 = std::any_of(
      ret_report.downstream.begin(), ret_report.downstream.end(),
      [](const explain::DownstreamRecord& d) { return d.stage == Stage::PCode && d.line == 5U; });
  CHECK(hit_retval);
  CHECK(hit_jmp);
  CHECK(hit_pcode_line5);

  // 第 5 行第 22 列 'u' 命中 Sub/Param 以及对应 PCode（line=5）。
  const auto expr_report = pipeline::explain_cminus_at(result, 5, 22, downstream);
  CHECK(expr_report.token.has_value());
  const bool hit_sub = std::any_of(expr_report.quads.begin(), expr_report.quads.end(),
                                   [](const explain::QuadFact& q) {
                                     return q.text.find("Sub") != std::string::npos;
                                   });
  const bool expr_line5 = std::any_of(
      expr_report.downstream.begin(), expr_report.downstream.end(),
      [](const explain::DownstreamRecord& d) { return d.stage == Stage::PCode && d.line == 5U; });
  CHECK(hit_sub);
  CHECK(expr_line5);
}

TEST_CASE("quiz：quad_excerpt 支持全部 6 个扩展 QOp 且不抛异常") {
  Module m;
  Symbol main_sym;
  main_sym.id = 0;
  main_sym.name = "main";
  main_sym.kind = SymKind::Proc;
  Symbol arr_sym;
  arr_sym.id = 1;
  arr_sym.name = "arr";
  arr_sym.kind = SymKind::Array;
  Symbol ptr_sym;
  ptr_sym.id = 2;
  ptr_sym.name = "ptr";
  ptr_sym.kind = SymKind::RefParam;
  m.symbols = {main_sym, arr_sym, ptr_sym};

  using O = Operand;
  Function fn{0,
              0,
              {
                  {QOp::AddrOf, O::sym(1), O::none(), O::temp(0)},
                  {QOp::StoreIdx, O::sym(1), O::constant(0), O::constant(7)},
                  {QOp::LoadIdx, O::sym(1), O::constant(0), O::temp(1)},
                  {QOp::StoreInd, O::sym(2), O::temp(1), O::none()},
                  {QOp::LoadInd, O::sym(2), O::none(), O::temp(2)},
                  {QOp::RetVal, O::temp(2), O::none(), O::none()},
              }};
  const auto text = quiz::quad_excerpt_text(m, fn, 0, fn.code.size());
  CHECK(text.find("AddrOf") != std::string::npos);
  CHECK(text.find("StoreIdx") != std::string::npos);
  CHECK(text.find("LoadIdx") != std::string::npos);
  CHECK(text.find("StoreInd") != std::string::npos);
  CHECK(text.find("LoadInd") != std::string::npos);
  CHECK(text.find("RetVal") != std::string::npos);
}

}  // namespace
