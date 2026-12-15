// pass 管理器：按 -O 级别挑选并运行 pass，收集优化备注。负责人 C。
#include <array>
#include <set>
#include <stdexcept>
#include <tuple>

#include "passes.hpp"
#include "pl0/opt.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

namespace {

constexpr std::array kPasses = {
    Pass{"local", "基本块内 DAG 优化（合并已知量、公共子表达式、常量与复写传播）", 1, run_local},
    Pass{"branch", "常量条件跳转化简、删除跳到下一条的无条件跳转", 2, run_branch},
    Pass{"licm", "循环不变运算外提（代码外提三个条件）", 2, run_licm},
    Pass{"iv", "强度削弱与删除归纳变量", 2, run_iv},
    Pass{"dce", "删除不可达代码和无用赋值（活跃变量）", 1, run_dce},
};

constexpr int kMaxRounds = 8;

// 多轮运行时，同一处“未优化”的原因每轮都会再报一次，只留第一次。
void drop_repeated_missed(std::vector<Remark>& remarks, std::size_t from) {
  std::set<std::tuple<std::string_view, SymId, ProvId, std::string>> seen;
  std::vector<Remark> kept(remarks.begin(), remarks.begin() + static_cast<std::ptrdiff_t>(from));
  for (const Remark& r : kept)
    if (r.kind == RemarkKind::Missed) seen.emplace(r.pass, r.proc, r.prov, r.message);
  for (std::size_t i = from; i < remarks.size(); ++i) {
    Remark& r = remarks[i];
    if (r.kind == RemarkKind::Missed && !seen.emplace(r.pass, r.proc, r.prov, r.message).second)
      continue;
    kept.push_back(std::move(r));
  }
  remarks = std::move(kept);
}

std::size_t count_quads(const Module& m) {
  std::size_t n = 0;
  for (const Function& f : m.functions) n += f.code.size();
  return n;
}

}  // namespace

std::span<const Pass> passes() noexcept { return kPasses; }

Stats optimize(Module& module, int level, std::vector<Remark>* remarks) {
  if (level < 0 || level > 2) throw std::invalid_argument("优化级别只能是 0、1、2");
  Stats stats;
  stats.quads_before = stats.quads_after = count_quads(module);
  if (level == 0) return stats;
  std::vector<Remark> ignored;
  std::vector<Remark>& out = remarks ? *remarks : ignored;
  const std::size_t first_remark = out.size();
  for (const Function& f : module.functions) {
    if (const auto idx = first_extended_quad(f)) {
      out.push_back(Remark{RemarkKind::Missed, "opt", f.proc, *idx, f.code[*idx].prov,
                           "含扩展数组/指针/返回值操作，暂保守跳过优化"});
    }
  }
  const int rounds = level >= 2 ? kMaxRounds : 1;
  for (int r = 0; r < rounds; ++r) {
    bool changed = false;
    for (const Pass& p : kPasses)
      if (p.level <= level && p.run(module, out)) changed = true;
    ++stats.rounds;
    if (!changed) break;
  }
  drop_repeated_missed(out, first_remark);
  stats.quads_after = count_quads(module);
  return stats;
}

std::string to_string(const Remark& remark) {
  return "[" + std::string(remark.pass) + "] " +
         (remark.kind == RemarkKind::Applied ? "已优化" : "未优化") + " 过程 s" +
         std::to_string(remark.proc) + " 第 " + std::to_string(remark.quad) + " 条：" +
         remark.message;
}

}  // namespace pl0::opt
