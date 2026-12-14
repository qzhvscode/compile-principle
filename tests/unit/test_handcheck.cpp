#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/pipeline/explain.hpp"
#include "../../src/quiz/handcheck.hpp"
#include "check.hpp"

namespace p5_test {
pl0::pipeline::CompileResult compile_fixture(std::string_view name, pl0::Profile profile);
std::string read_fixture(std::string_view name, std::string_view file);
}

namespace {
using namespace pl0;
using namespace pl0::quiz;

std::string read_repo_file(std::u8string_view relative) {
  const std::filesystem::path rel(relative);
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  if (const auto direct = root / rel; std::filesystem::exists(direct)) {
    std::ifstream in(direct, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
  }
  auto dir = std::filesystem::current_path();
  for (int i = 0; i < 6; ++i) {
    const auto candidate = dir / rel;
    if (std::filesystem::exists(candidate)) {
      std::ifstream in(candidate, std::ios::binary);
      std::ostringstream ss;
      ss << in.rdbuf();
      return ss.str();
    }
    if (!dir.has_parent_path()) break;
    dir = dir.parent_path();
  }
  throw std::runtime_error("找不到仓库文件");
}

std::string extract_plan_7_3_table() {
  const auto doc = read_repo_file(u8"docs/plan/02_课程设计实现方案.md");
  const std::string begin_marker = "`fact` 过程体（序号从 100 起，与课件习惯一致）：";
  const std::string end_marker = "| 109 | (ret, -, -, -) | | | |";
  const auto begin = doc.find(begin_marker);
  const auto end = doc.find(end_marker);
  CHECK(begin != std::string::npos);
  CHECK(end != std::string::npos);
  if (begin == std::string::npos || end == std::string::npos) return {};
  return doc.substr(begin, end + end_marker.size() - begin);
}

std::string replace_once(std::string text, std::string_view from, std::string_view to) {
  const auto pos = text.find(from);
  CHECK(pos != std::string::npos);
  if (pos != std::string::npos) text.replace(pos, from.size(), to);
  return text;
}

std::string remove_line_containing(std::string_view text, std::string_view needle) {
  std::istringstream in{std::string(text)};
  std::ostringstream out;
  bool removed = false;
  for (std::string line; std::getline(in, line);) {
    if (!removed && line.find(needle) != std::string::npos) {
      removed = true;
      continue;
    }
    out << line << '\n';
  }
  CHECK(removed);
  return out.str();
}

std::size_t count_status(const HandcheckReport& report, CheckStatus status) {
  return static_cast<std::size_t>(
      std::ranges::count(report.items, status, &HandcheckItem::status));
}

const HandcheckItem* find_item(const HandcheckReport& report, std::string_view id) {
  const auto it = std::ranges::find(report.items, id, &HandcheckItem::item);
  return it == report.items.end() ? nullptr : &*it;
}

std::string build_symtab_answer(const pipeline::CompileResult& result, bool use_source_names) {
  constexpr std::array kinds{"Const", "Var", "Param", "RefParam", "Proc", "Func", "Array"};
  std::ostringstream out;
  out << "| 名称 | 种类 | 层 | 偏移 | 帧大小 |\n";
  out << "|---|---|---|---|---|\n";
  for (const auto& sym : result.symbols) {
    const auto has_offset = sym.kind == SymKind::Var || sym.kind == SymKind::Param ||
                            sym.kind == SymKind::RefParam || sym.kind == SymKind::Array;
    const auto name = use_source_names ? sym.name : ("s" + std::to_string(sym.id));
    out << "| " << name << " | " << kinds.at(static_cast<std::size_t>(sym.kind)) << " | "
        << sym.level << " | " << (has_offset ? std::to_string(sym.offset) : "-") << " | "
        << (sym.frame_size > 0 ? std::to_string(sym.frame_size) : "-") << " |\n";
  }
  return out.str();
}

std::string build_xref_answer(const pipeline::CompileResult& result, bool use_source_names) {
  std::ostringstream out;
  out << "| 名称 | 位置 | 用途 | 层差 |\n";
  out << "|---|---|---|---|\n";
  for (const auto& entry : result.xref) {
    const auto name = use_source_names ? entry.name : ("s" + std::to_string(entry.symbol));
    for (const auto& ref : entry.references) {
      const auto use = ref.use == RefUse::Read ? "read" : ref.use == RefUse::Write ? "write" : "call";
      out << "| " << name << " | " << ref.range.begin.line << ':' << ref.range.begin.col << " | "
          << use << " | " << ref.level_diff << " |\n";
    }
  }
  return out.str();
}

std::string build_frame_answer(const pipeline::CompileResult& result, bool use_source_names) {
  const auto& module = *result.module;
  std::ostringstream out;
  out << "| 过程 | 偏移 | 槽位 |\n";
  out << "|---|---|---|\n";
  for (const auto& fn : module.functions) {
    const auto proc = use_source_names ? module.symbols.at(fn.proc).name : ("s" + std::to_string(fn.proc));
    out << "| " << proc << " | 0 | SL |\n";
    out << "| " << proc << " | 1 | DL |\n";
    out << "| " << proc << " | 2 | RA |\n";
    std::vector<const Symbol*> locals;
    for (const auto& sym : module.symbols) {
      if (sym.scope == fn.proc && (sym.kind == SymKind::Param || sym.kind == SymKind::Var)) {
        locals.push_back(&sym);
      }
    }
    std::ranges::stable_sort(locals, {}, &Symbol::offset);
    for (const auto* sym : locals) {
      const auto name = use_source_names ? sym->name : ("s" + std::to_string(sym->id));
      out << "| " << proc << " | " << sym->offset << " | " << name << " |\n";
    }
  }
  return out.str();
}

std::string build_backpatch_answer(std::span<const ir::PatchEntry> ledger, std::int64_t shift = 0) {
  const auto fmt_list = [shift](std::span<const std::uint32_t> values) {
    std::string text = "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
      if (i != 0) text += ',';
      text += std::to_string(static_cast<std::int64_t>(values[i]) + shift);
    }
    return text + "]";
  };
  std::ostringstream out;
  for (const auto& step : ledger) {
    out << step.proc << ' ';
    if (step.op == ir::PatchOp::MakeList) {
      out << "makelist " << fmt_list(step.sites) << '\n';
    } else if (step.op == ir::PatchOp::Backpatch) {
      out << "backpatch " << fmt_list(step.sites) << " -> "
          << (static_cast<std::int64_t>(*step.target) + shift) << '\n';
    } else {
      out << "merge " << fmt_list(step.inputs.at(0)) << ' ' << fmt_list(step.inputs.at(1))
          << " = " << fmt_list(step.sites) << '\n';
    }
  }
  return out.str();
}

TEST_CASE("手算核对：四个 M0 样例正面回归与档位约束") {
  for (const std::string_view fixture : {"arithmetic", "branch_loop", "nested_call", "fact_recursive"}) {
    const auto basic = p5_test::compile_fixture(fixture, Profile::Basic);
    const auto quad_report =
        handcheck("quad", p5_test::read_fixture(fixture, "expected-quads.md"), basic);
    CHECK(quad_report.passed);
    CHECK_EQ(quad_report.ok_count, quad_report.total);
    CHECK(quad_report.total > 0);
    CHECK(!quad_report.first_error.has_value());

    const auto forms_report =
        handcheck("forms", p5_test::read_fixture(fixture, "expected-forms.md"), basic);
    CHECK(forms_report.passed);
    CHECK_EQ(forms_report.ok_count, forms_report.total);
    CHECK(forms_report.total > 0);
    CHECK(!forms_report.first_error.has_value());

    // 符号表、引用表、活动记录在源码名和 sN 两种写法下均判通过。
    for (const bool use_names : {true, false}) {
      CHECK(handcheck("symtab", build_symtab_answer(basic, use_names), basic).passed);
      CHECK(handcheck("xref", build_xref_answer(basic, use_names), basic).passed);
      CHECK(handcheck("frame", build_frame_answer(basic, use_names), basic).passed);
    }

    // 自顶向下回填核对在 basic 下可用。
    const auto td_report = handcheck("backpatch", build_backpatch_answer(basic.ledger), basic);
    CHECK(td_report.passed);
    CHECK_EQ(td_report.ok_count, td_report.total);

    // basic 档位请求自底向上回填核对必须抛出异常。
    try {
      handcheck("backpatch", "", basic, {std::nullopt, true});
      CHECK(false);
    } catch (const std::invalid_argument& err) {
      CHECK(std::string_view(err.what()).find("advanced") != std::string_view::npos);
    }

    // advanced 档位自底向上回填核对。
    const auto adv = p5_test::compile_fixture(fixture, Profile::Advanced);
    if (fixture == "branch_loop" || fixture == "fact_recursive") {
      const auto bu_text = p5_test::read_fixture(fixture, "expected-backpatch-bottom-up.txt");
      const auto bu_report = handcheck("backpatch", bu_text, adv, {std::nullopt, true});
      CHECK(bu_report.passed);
      CHECK_EQ(bu_report.ok_count, bu_report.total);
      CHECK(bu_report.total > 0);
    } else {
      const auto empty_bu = handcheck("backpatch", "", adv, {std::nullopt, true});
      CHECK(empty_bu.passed);
      CHECK_EQ(empty_bu.total, std::size_t{0});
    }
  }
}

TEST_CASE("手算核对：方案 §7.3 阶乘原表黄金用例、运算符别名与基数换算") {
  const auto fact = p5_test::compile_fixture("fact_recursive", Profile::Basic);
  const auto table_7_3 = extract_plan_7_3_table();
  CHECK(!table_7_3.empty());

  // 1. 方案 §7.3 原文阶乘表（自动识别基数、显式 base=100、显式 base=99）均原样判 ok。
  for (const std::optional<std::uint32_t> base : {std::optional<std::uint32_t>{},
                                                  std::optional<std::uint32_t>{100},
                                                  std::optional<std::uint32_t>{99}}) {
    const auto report = handcheck("quad", table_7_3, fact, {base, false});
    CHECK(report.passed);
    CHECK_EQ(report.total, std::size_t{10});
    CHECK_EQ(report.ok_count, std::size_t{10});
    CHECK(!report.first_error.has_value());
  }

  // 2. 无表头、100 起含 Enter 完整表、操作符别名（j<= / <= / := / j / - / * / + / jf）与常量名 max 等价。
  const std::string alias_quads =
      "proc demo\n"
      "100 | (enter, demo, -, -)\n"
      "101 | (read, -, -, n)\n"
      "102 | (>, n, max, 104)\n"
      "103 | (j, -, -, 106)\n"
      "104 | (write, 0, -, -)\n"
      "105 | (j, -, -, 109)\n"
      "106 | (param, n, -, -)\n"
      "107 | (call, fact, 1, -)\n"
      "108 | (write, r, -, -)\n"
      "109 | (ret, -, -, -)\n"
      "proc fact\n"
      "100 | (enter, fact, -, -)\n"
      "101 | (<=, k, 1, 103)\n"
      "102 | (j, -, -, 105)\n"
      "103 | (:=, 1, -, r)\n"
      "104 | (j, -, -, 110)\n"
      "105 | (-, k, 1, t9)\n"
      "106 | (param, t9, -, -)\n"
      "107 | (call, fact, 1, -)\n"
      "108 | (*, r, k, t3)\n"
      "109 | (:=, t3, -, r)\n"
      "110 | (ret, -, -, -)\n";
  const auto alias_report = handcheck("quad", alias_quads, fact, {100, false});
  CHECK(alias_report.passed);
  CHECK_EQ(alias_report.total, std::size_t{21});

  // 3. branch_loop 中测试 jf -> Jz 和 < -> JLt 别名。
  const auto bl = p5_test::compile_fixture("branch_loop", Profile::Basic);
  auto bl_quads = p5_test::read_fixture("branch_loop", "expected-quads.md");
  bl_quads = replace_once(bl_quads, "(JLt, s1, 3, 4)", "(<, x, 3, 4)");
  bl_quads = replace_once(bl_quads, "(Jz, t0, -, 9)", "(jf, t1, -, 9)");
  bl_quads = replace_once(bl_quads, "(Odd, s1, -, t0)", "(odd, x, -, t1)");
  bl_quads = replace_once(bl_quads, "(Add, s1, 1, t1)", "(+, x, 1, t2)");
  bl_quads = replace_once(bl_quads, "(Assign, t1, -, s1)", "(:=, t2, -, x)");
  CHECK(handcheck("quad", bl_quads, bl).passed);

  // 4. backpatch 使用 100 基数换算与源码过程名均通过。
  const auto bp_100 = build_backpatch_answer(fact.ledger, 100);
  const auto bp_report = handcheck("backpatch", bp_100, fact, {100, false});
  CHECK(bp_report.passed);
  CHECK_EQ(bp_report.ok_count, fact.ledger.size());

  // 5. forms 使用源码真实名称代替 sN 也判通过。
  auto forms_named = p5_test::read_fixture("arithmetic", "expected-forms.md");
  forms_named = replace_once(forms_named, "proc 0 level 0", "proc arithmetic level 0");
  forms_named = replace_once(forms_named, "@1: s1 1 :=", "@1: x 1 :=");
  forms_named = replace_once(forms_named, "@2: s1 2 3 * + write", "@2: x 2 3 * + write");
  CHECK(handcheck("forms", forms_named, p5_test::compile_fixture("arithmetic", Profile::Basic)).passed);
}

TEST_CASE("手算核对：临时量严格双射反作弊（拒绝多对一与一对多）") {
  const auto fact = p5_test::compile_fixture("fact_recursive", Profile::Basic);
  const auto table_7_3 = extract_plan_7_3_table();

  // 反作弊 1：把两个不同程序临时量 t0 和 t1 都写成学生临时量 t1（破坏双射）必须判 mismatch！
  auto collapsed = replace_once(table_7_3, "(*, r, k, t2)", "(*, r, k, t1)");
  collapsed = replace_once(collapsed, "(:=, t2, -, r)", "(:=, t1, -, r)");
  const auto r1 = handcheck("quad", collapsed, fact);
  CHECK(!r1.passed);
  CHECK(r1.first_error.has_value());
  CHECK_EQ(r1.first_error.value_or(""), "quad:4#8");
  CHECK_EQ(count_status(r1, CheckStatus::Mismatch), std::size_t{2});
  CHECK_EQ(count_status(r1, CheckStatus::Ok), std::size_t{8});
  const auto* item8 = find_item(r1, "quad:4#8");
  const auto* item9 = find_item(r1, "quad:4#9");
  CHECK(item8 != nullptr && item8->status == CheckStatus::Mismatch);
  CHECK(item9 != nullptr && item9->status == CheckStatus::Mismatch);

  // 反作弊 2：同一个程序临时量 t0 在定义处写成 t1、使用处写成 t2（一对多分裂）必须判 mismatch！
  const auto split_temp = replace_once(table_7_3, "(param, t1, -, -)", "(param, t2, -, -)");
  const auto r2 = handcheck("quad", split_temp, fact);
  CHECK(!r2.passed);
  CHECK_EQ(r2.first_error.value_or(""), "quad:4#6");
  CHECK_EQ(count_status(r2, CheckStatus::Mismatch), std::size_t{1});
  CHECK_EQ(count_status(r2, CheckStatus::Ok), std::size_t{9});
}

TEST_CASE("手算核对：六类核对项全面变异测试（每类至少五种错误且零误报）") {
  const auto fact = p5_test::compile_fixture("fact_recursive", Profile::Basic);
  const auto fact_adv = p5_test::compile_fixture("fact_recursive", Profile::Advanced);

  // ==================== 1. quad（6 种变异） ====================
  {
    const auto base = p5_test::read_fixture("fact_recursive", "expected-quads.md");
    const std::size_t total = 21;

    // 1.1 错一个操作数
    const auto m1 = handcheck("quad", replace_once(base, "(Sub, s5, 1, t0)", "(Sub, s5, 2, t0)"), fact);
    CHECK(!m1.passed);
    CHECK_EQ(m1.first_error.value_or(""), "quad:4#5");
    CHECK_EQ(count_status(m1, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m1, CheckStatus::Ok), total - 1);

    // 1.2 跳转目标偏一
    const auto m2 = handcheck("quad", replace_once(base, "(JLe, s5, 1, 3)", "(JLe, s5, 1, 4)"), fact);
    CHECK(!m2.passed);
    CHECK_EQ(m2.first_error.value_or(""), "quad:4#1");
    CHECK_EQ(count_status(m2, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m2, CheckStatus::Ok), total - 1);

    // 1.3 少一条四元式
    const auto m3 = handcheck("quad", remove_line_containing(base, "(Param, t0, -, -)"), fact);
    CHECK(!m3.passed);
    CHECK_EQ(m3.first_error.value_or(""), "quad:4#6");
    CHECK_EQ(count_status(m3, CheckStatus::Missing), std::size_t{1});
    CHECK_EQ(count_status(m3, CheckStatus::Ok), total - 1);

    // 1.4 多一条四元式
    const auto with_extra =
        replace_once(base, "| 9 | (Ret, -, -, -) |", "| 9 | (Ret, -, -, -) |\n| 10 | (Nop, -, -, -) |");
    const auto m4 = handcheck("quad", with_extra, fact);
    CHECK(!m4.passed);
    CHECK_EQ(m4.first_error.value_or(""), "quad:0#extra-10");
    CHECK_EQ(count_status(m4, CheckStatus::Extra), std::size_t{1});
    CHECK_EQ(count_status(m4, CheckStatus::Ok), total);

    // 1.5 操作符写错
    const auto m5 = handcheck("quad", replace_once(base, "(JGt, s2, 10, 4)", "(JGe, s2, 10, 4)"), fact);
    CHECK(!m5.passed);
    CHECK_EQ(m5.first_error.value_or(""), "quad:0#2");
    CHECK_EQ(count_status(m5, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m5, CheckStatus::Ok), total - 1);

    // 1.6 方案 §7.3 100 起编号表的跳转目标偏一
    const auto t73 = extract_plan_7_3_table();
    const auto m6 = handcheck("quad", replace_once(t73, "(j<=, k, 1, **102**)", "(j<=, k, 1, **103**)"), fact);
    CHECK(!m6.passed);
    CHECK_EQ(m6.first_error.value_or(""), "quad:4#1");
    CHECK_EQ(count_status(m6, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m6, CheckStatus::Ok), std::size_t{9});
  }

  // ==================== 2. backpatch（5 种变异） ====================
  {
    const auto bu = p5_test::read_fixture("fact_recursive", "expected-backpatch-bottom-up.txt");
    const std::size_t total = fact_adv.bottom_up_ledger.size();
    const HandcheckOptions bu_opt{std::nullopt, true};

    // 2.1 回填目标偏一
    const auto m1 = handcheck("backpatch", replace_once(bu, "4 backpatch [1] -> 3", "4 backpatch [1] -> 4"),
                              fact_adv, bu_opt);
    CHECK(!m1.passed);
    CHECK_EQ(m1.first_error.value_or(""), "backpatch#3");
    CHECK_EQ(count_status(m1, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m1, CheckStatus::Ok), total - 1);

    // 2.2 回填顺序颠倒（前两条互换）
    const auto swapped = replace_once(bu, "4 makelist [1]\n4 makelist [2]", "4 makelist [2]\n4 makelist [1]");
    const auto m2 = handcheck("backpatch", swapped, fact_adv, bu_opt);
    CHECK(!m2.passed);
    CHECK_EQ(m2.first_error.value_or(""), "backpatch#0");
    CHECK_EQ(count_status(m2, CheckStatus::Mismatch), std::size_t{2});
    CHECK_EQ(count_status(m2, CheckStatus::Ok), total - 2);

    // 2.3 少一条操作
    const auto m3 = handcheck("backpatch", remove_line_containing(bu, "4 backpatch [2] -> 5"), fact_adv, bu_opt);
    CHECK(!m3.passed);
    CHECK_EQ(m3.first_error.value_or(""), "backpatch#4");
    CHECK_EQ(count_status(m3, CheckStatus::Missing), std::size_t{1});
    CHECK_EQ(count_status(m3, CheckStatus::Ok), total - 1);

    // 2.4 多一条操作
    const auto m4 = handcheck("backpatch", bu + "\n0 makelist [99]\n", fact_adv, bu_opt);
    CHECK(!m4.passed);
    CHECK_EQ(count_status(m4, CheckStatus::Extra), std::size_t{1});
    CHECK_EQ(count_status(m4, CheckStatus::Ok), total);

    // 2.5 归属过程写错（自顶向下 basic 档位）
    const auto td = build_backpatch_answer(fact.ledger);
    const auto td_total = fact.ledger.size();
    const auto m5 = handcheck("backpatch", replace_once(td, "4 makelist [1]", "0 makelist [1]"), fact);
    CHECK(!m5.passed);
    CHECK_EQ(m5.first_error.value_or(""), "backpatch#0");
    CHECK_EQ(count_status(m5, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m5, CheckStatus::Ok), td_total - 1);
  }

  // ==================== 3. symtab（5 种变异） ====================
  {
    const auto base = build_symtab_answer(fact, true);
    const std::size_t total = fact.symbols.size();

    // 3.1 种类写错
    const auto m1 = handcheck("symtab", replace_once(base, "| k | Param | 1 | 3 | - |", "| k | Var | 1 | 3 | - |"), fact);
    CHECK(!m1.passed);
    CHECK_EQ(m1.first_error.value_or(""), "symtab:5");
    CHECK_EQ(count_status(m1, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m1, CheckStatus::Ok), total - 1);

    // 3.2 层数写错
    const auto m2 = handcheck("symtab", replace_once(base, "| k | Param | 1 | 3 | - |", "| k | Param | 0 | 3 | - |"), fact);
    CHECK(!m2.passed);
    CHECK_EQ(m2.first_error.value_or(""), "symtab:5");
    CHECK_EQ(count_status(m2, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m2, CheckStatus::Ok), total - 1);

    // 3.3 偏移错一
    const auto m3 = handcheck("symtab", replace_once(base, "| r | Var | 0 | 4 | - |", "| r | Var | 0 | 5 | - |"), fact);
    CHECK(!m3.passed);
    CHECK_EQ(m3.first_error.value_or(""), "symtab:3");
    CHECK_EQ(count_status(m3, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m3, CheckStatus::Ok), total - 1);

    // 3.4 帧大小错一
    const auto m4 = handcheck("symtab", replace_once(base, "| fact | Proc | 0 | - | 4 |", "| fact | Proc | 0 | - | 5 |"), fact);
    CHECK(!m4.passed);
    CHECK_EQ(m4.first_error.value_or(""), "symtab:4");
    CHECK_EQ(count_status(m4, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m4, CheckStatus::Ok), total - 1);

    // 3.5 少一条与多一条
    const auto m5a = handcheck("symtab", remove_line_containing(base, "| max |"), fact);
    CHECK(!m5a.passed);
    CHECK_EQ(m5a.first_error.value_or(""), "symtab:1");
    CHECK_EQ(count_status(m5a, CheckStatus::Missing), std::size_t{1});
    CHECK_EQ(count_status(m5a, CheckStatus::Ok), total - 1);

    const auto m5b = handcheck("symtab", base + "| ghost | Var | 0 | 5 | - |\n", fact);
    CHECK(!m5b.passed);
    CHECK_EQ(count_status(m5b, CheckStatus::Extra), std::size_t{1});
    CHECK_EQ(count_status(m5b, CheckStatus::Ok), total);
  }

  // ==================== 4. xref（5 种变异） ====================
  {
    const auto base = build_xref_answer(fact, true);
    std::size_t total = 0;
    for (const auto& entry : fact.xref) total += entry.references.size();

    // 4.1 引用位置列号错一
    const auto m1 = handcheck("xref", replace_once(base, "| fact | 7:21 | call | 1 |", "| fact | 7:22 | call | 1 |"), fact);
    CHECK(!m1.passed);
    CHECK_EQ(m1.first_error.value_or(""), "xref:4@7:21");
    CHECK_EQ(count_status(m1, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m1, CheckStatus::Ok), total - 1);

    // 4.2 静态层差错一
    const auto m2 = handcheck("xref", replace_once(base, "| fact | 7:21 | call | 1 |", "| fact | 7:21 | call | 0 |"), fact);
    CHECK(!m2.passed);
    CHECK_EQ(m2.first_error.value_or(""), "xref:4@7:21");
    CHECK_EQ(count_status(m2, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m2, CheckStatus::Ok), total - 1);

    // 4.3 引用用途写错
    const auto m3 = handcheck("xref", replace_once(base, "| n | 10:8 | write | 0 |", "| n | 10:8 | read | 0 |"), fact);
    CHECK(!m3.passed);
    CHECK_EQ(m3.first_error.value_or(""), "xref:2@10:8");
    CHECK_EQ(count_status(m3, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m3, CheckStatus::Ok), total - 1);

    // 4.4 少一条引用
    const auto m4 = handcheck("xref", remove_line_containing(base, "| fact | 7:21 |"), fact);
    CHECK(!m4.passed);
    CHECK_EQ(m4.first_error.value_or(""), "xref:4@7:21");
    CHECK_EQ(count_status(m4, CheckStatus::Missing), std::size_t{1});
    CHECK_EQ(count_status(m4, CheckStatus::Ok), total - 1);

    // 4.5 多一条引用
    const auto m5 = handcheck("xref", base + "| n | 99:1 | read | 0 |\n", fact);
    CHECK(!m5.passed);
    CHECK_EQ(count_status(m5, CheckStatus::Extra), std::size_t{1});
    CHECK_EQ(count_status(m5, CheckStatus::Ok), total);
  }

  // ==================== 5. frame（5 种变异） ====================
  {
    const auto base = build_frame_answer(fact, true);
    // demo: SL, DL, RA, n, r (5) + fact: SL, DL, RA, k (4) = 9
    const std::size_t total = 9;

    // 5.1 连接单元槽位名写错
    const auto m1 = handcheck("frame", replace_once(base, "| demo | 0 | SL |", "| demo | 0 | DL |"), fact);
    CHECK(!m1.passed);
    CHECK_EQ(m1.first_error.value_or(""), "frame:0#0");
    CHECK_EQ(count_status(m1, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m1, CheckStatus::Ok), total - 1);

    // 5.2 局部变量偏移错一
    const auto m2 = handcheck("frame", replace_once(base, "| demo | 4 | r |", "| demo | 5 | r |"), fact);
    CHECK(!m2.passed);
    CHECK_EQ(m2.first_error.value_or(""), "frame:0#4");
    CHECK_EQ(count_status(m2, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m2, CheckStatus::Ok), total - 1);

    // 5.3 形参槽位名写错
    const auto m3 = handcheck("frame", replace_once(base, "| fact | 3 | k |", "| fact | 3 | r |"), fact);
    CHECK(!m3.passed);
    CHECK_EQ(m3.first_error.value_or(""), "frame:4#3");
    CHECK_EQ(count_status(m3, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m3, CheckStatus::Ok), total - 1);

    // 5.4 少一条槽位
    const auto m4 = handcheck("frame", remove_line_containing(base, "| fact | 2 | RA |"), fact);
    CHECK(!m4.passed);
    CHECK_EQ(m4.first_error.value_or(""), "frame:4#2");
    CHECK_EQ(count_status(m4, CheckStatus::Missing), std::size_t{1});
    CHECK_EQ(count_status(m4, CheckStatus::Ok), total - 1);

    // 5.5 多一条槽位
    const auto m5 = handcheck("frame", base + "| fact | 4 | ghost |\n", fact);
    CHECK(!m5.passed);
    CHECK_EQ(count_status(m5, CheckStatus::Extra), std::size_t{1});
    CHECK_EQ(count_status(m5, CheckStatus::Ok), total);
  }

  // ==================== 6. forms（5 种变异） ====================
  {
    const auto base = p5_test::read_fixture("fact_recursive", "expected-forms.md");
    const auto baseline = handcheck("forms", base, fact);
    CHECK(baseline.passed);
    const std::size_t total = baseline.total;

    // 6.1 逆波兰式运算符写错
    const auto m1 = handcheck("forms", replace_once(base, "@5: s5 1 - param s4 1 call",
                                                    "@5: s5 1 + param s4 1 call"), fact);
    CHECK(!m1.passed);
    CHECK(m1.first_error.has_value());
    CHECK(m1.first_error->starts_with("postfix#"));
    CHECK_EQ(count_status(m1, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m1, CheckStatus::Ok), total - 1);

    // 6.2 三元式引用前驱编号错一
    const auto m2 = handcheck("forms", replace_once(base, "(7) (param, (6), -)", "(7) (param, (5), -)"), fact);
    CHECK(!m2.passed);
    CHECK(m2.first_error.has_value());
    CHECK(m2.first_error->starts_with("triples#"));
    CHECK_EQ(count_status(m2, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m2, CheckStatus::Ok), total - 1);

    // 6.3 间接三元式 order 序列错位
    const auto m3 = handcheck("forms", replace_once(base, "order: 0 1 2 3 4 5 6 7 8 9 10 11",
                                                    "order: 0 1 2 3 4 5 6 7 8 9 10 10"), fact);
    CHECK(!m3.passed);
    CHECK(m3.first_error.has_value());
    CHECK(m3.first_error->starts_with("indirect_triples#"));
    CHECK_EQ(count_status(m3, CheckStatus::Mismatch), std::size_t{1});
    CHECK_EQ(count_status(m3, CheckStatus::Ok), total - 1);

    // 6.4 少一条三元式
    const auto m4 = handcheck("forms", remove_line_containing(base, "(8) (call, s4, 1)"), fact);
    CHECK(!m4.passed);
    CHECK_EQ(count_status(m4, CheckStatus::Missing), std::size_t{1});
    CHECK_EQ(count_status(m4, CheckStatus::Ok), total - 1);

    // 6.5 多一条三元式
    const auto with_extra = replace_once(base, "(11) (ret, -, -)", "(11) (ret, -, -)\n(12) (nop, -, -)");
    const auto m5 = handcheck("forms", with_extra, fact);
    CHECK(!m5.passed);
    CHECK_EQ(count_status(m5, CheckStatus::Extra), std::size_t{1});
    CHECK_EQ(count_status(m5, CheckStatus::Ok), total);
  }
}

TEST_CASE("手算核对：插件注册表、first_follow 扩展点与 JSON/文本导出") {
  const auto fact = p5_test::compile_fixture("fact_recursive", Profile::Basic);
  CheckerRegistry registry;

  const auto names = registry.list_checkers();
  CHECK_EQ(names.size(), std::size_t{6});
  for (const std::string_view expected : {"quad", "backpatch", "symtab", "xref", "frame", "forms"}) {
    CHECK(registry.find_checker(expected) != nullptr);
  }
  CHECK(registry.find_checker("first_follow") == nullptr);

  // 未注册 first_follow 时调用给出明确提示。
  try {
    registry.check("first_follow", "FIRST(Block) = {const, var}", fact);
    CHECK(false);
  } catch (const std::invalid_argument& err) {
    CHECK(std::string_view(err.what()).find("first_follow") != std::string_view::npos);
  }

  // 注册自定义 first_follow 插件并验证查询、防重复与调用汇总闭环。
  registry.register_checker({"first_follow", [](std::string_view answer, const pipeline::CompileResult& res) {
    HandcheckReport report{};
    report.profile = res.profile;
    const bool ok = answer.find("FIRST(Factor) = {ident, integer, (}") != std::string_view::npos;
    report.items.push_back({"FIRST(Factor)", ok ? CheckStatus::Ok : CheckStatus::Mismatch,
                            "{ident, integer, (}", std::string(answer),
                            ok ? "集合一致。" : "缺少首终结符。",
                            {{"grammar", {"FIRST:Factor"}, {}, {}}}});
    return report;
  }});

  CHECK(registry.find_checker("first_follow") != nullptr);
  CHECK_EQ(registry.list_checkers().size(), std::size_t{7});

  // 重复注册同名插件抛异常。
  try {
    registry.register_checker({"first_follow", [](std::string_view, const pipeline::CompileResult&) {
      return HandcheckReport{};
    }});
    CHECK(false);
  } catch (const std::invalid_argument&) {
    CHECK(true);
  }

  const auto pass_plugin = registry.check("first_follow", "FIRST(Factor) = {ident, integer, (}", fact);
  CHECK(pass_plugin.passed);
  CHECK_EQ(pass_plugin.total, std::size_t{1});
  CHECK_EQ(pass_plugin.ok_count, std::size_t{1});
  CHECK(!pass_plugin.first_error.has_value());

  const auto fail_plugin = registry.check("first_follow", "FIRST(Factor) = {ident}", fact);
  CHECK(!fail_plugin.passed);
  CHECK_EQ(fail_plugin.total, std::size_t{1});
  CHECK_EQ(fail_plugin.ok_count, std::size_t{0});
  CHECK_EQ(fail_plugin.first_error.value_or(""), "FIRST(Factor)");

  // 验证 handcheck_json 与 handcheck_text 输出结构。
  const auto pass_json = handcheck_json(pass_plugin);
  CHECK(pass_json.find("{\"version\":1,\"profile\":\"basic\",\"handcheck\":{") == 0);
  CHECK(pass_json.find("\"total\":1,\"ok_count\":1,\"passed\":true,\"first_error\":null") != std::string::npos);
  CHECK(pass_json.find("\"status\":\"ok\"") != std::string::npos);

  const auto fail_json = handcheck_json(fail_plugin);
  CHECK(fail_json.find("\"passed\":false,\"first_error\":\"FIRST(Factor)\"") != std::string::npos);
  CHECK(fail_json.find("\"status\":\"mismatch\"") != std::string::npos);

  const auto fail_text = handcheck_text(fail_plugin);
  CHECK(fail_text.find("手算核对 0/1") != std::string::npos);
  CHECK(fail_text.find("首处错误 FIRST(Factor)") != std::string::npos);
  CHECK(fail_text.find("FIRST(Factor) | mismatch |") != std::string::npos);
}

}  // namespace
