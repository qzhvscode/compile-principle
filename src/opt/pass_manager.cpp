// pass 管理器：按 -O 级别挑选并运行 pass，收集优化备注。负责人 C。
#include <array>
#include <stdexcept>

#include "passes.hpp"
#include "pl0/opt.hpp"

namespace pl0::opt {

namespace {

constexpr std::array kPasses = {
    Pass{"local", "基本块内 DAG 优化（合并已知量、公共子表达式、常量与复写传播）", 1, run_local},
    Pass{"branch", "常量条件跳转化简、删除跳到下一条的无条件跳转", 2, run_branch},
    Pass{"dce", "删除不可达代码和无用赋值（活跃变量）", 1, run_dce},
};

constexpr int kMaxRounds = 8;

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
  const int rounds = level >= 2 ? kMaxRounds : 1;
  for (int r = 0; r < rounds; ++r) {
    bool changed = false;
    for (const Pass& p : kPasses)
      if (p.level <= level && p.run(module, out)) changed = true;
    ++stats.rounds;
    if (!changed) break;
  }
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
