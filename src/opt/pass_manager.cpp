/*
 * 程序名：pass_manager.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：pass 管理器，也是优化器对外的入口。按 -O 级别挑出要跑的 pass，按顺序运行，收集优化备注。
 * 主要函数：passes    全部 pass 的表
 *           optimize  优化器入口，D 的命令行在 -O1、-O2 时调用它
 *           to_string 把一条备注写成一行文字
 * 输入：B 翻译出的四元式（Module）、优化级别 0/1/2
 * 输出：原地改写后的四元式；统计（优化前后四元式条数、跑了几轮）；优化备注
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include <set>
#include <stdexcept>

#include "passes.hpp"
#include "pl0/opt.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

const std::vector<Pass>& passes() {
  // 每轮按这个顺序跑
  static const std::vector<Pass> all = {
      Pass{"local", "基本块内 DAG 优化（合并已知量、公共子表达式、常量与复写传播）", 1, run_local},
      Pass{"branch", "常量条件跳转化简、删除跳到下一条的无条件跳转", 2, run_branch},
      Pass{"licm", "循环不变运算外提（代码外提三个条件）", 2, run_licm},
      Pass{"iv", "强度削弱与删除归纳变量", 2, run_iv},
      Pass{"dce", "删除不可达代码和无用赋值（活跃变量）", 1, run_dce},
  };
  return all;
}

const int kMaxRounds = 8;

// 跑好几轮时，同一处“没优化”的原因每轮都会再报一次，只留第一次。
// from 之前的是调用 optimize 以前就有的备注，全部保留
static void drop_repeated_missed(std::vector<Remark>& remarks, std::size_t from) {
  std::set<std::string> seen;
  std::vector<Remark> kept;
  for (std::size_t i = 0; i < remarks.size(); i++) {
    const Remark& r = remarks[i];
    if (r.kind == RemarkKind::Missed) {
      std::string key = r.pass + "|" + std::to_string(r.proc) + "|" + std::to_string(r.prov) +
                        "|" + r.message;
      if (i >= from && seen.count(key) > 0) continue;  // 前面报过了
      seen.insert(key);
    }
    kept.push_back(r);
  }
  remarks = kept;
}

static std::size_t count_quads(const Module& m) {
  std::size_t n = 0;
  for (const Function& f : m.functions) n += f.code.size();
  return n;
}

/*
 * 函数：optimize
 * 功能：按优化级别运行各个 pass
 * 输入：module 四元式（会被原地改写）；level 优化级别；remarks 存放备注，可以是空指针
 * 输出：Stats（优化前后的四元式条数、跑了几轮）
 * 实现思想：-O1 把 local、dce 各跑一遍。-O2 按 local、branch、licm、iv、dce 的顺序反复跑，
 *           直到一整轮什么都没改（最多 8 轮），因为前一个 pass 常常给后一个制造机会，
 *           比如外提以后又能合并出新的已知量。最后把重复报的“没优化”备注去掉
 */
Stats optimize(Module& module, int level, std::vector<Remark>* remarks) {
  if (level < 0 || level > 2) throw std::invalid_argument("优化级别只能是 0、1、2");
  Stats stats;
  stats.quads_before = count_quads(module);
  stats.quads_after = stats.quads_before;
  if (level == 0) return stats;

  std::vector<Remark> ignored;  // 调用者不要备注时，记到这里再扔掉
  std::vector<Remark>& out = (remarks != nullptr) ? *remarks : ignored;
  std::size_t first_remark = out.size();
  // 含扩展四元式（数组、指针、返回值）的过程，各个 pass 都会跳过，这里先写一条备注说明
  for (std::size_t k = 0; k < module.functions.size(); k++) {
    const Function& f = module.functions[k];
    std::size_t index = 0;
    if (first_extended_quad(f, index)) {
      add_remark(out, "opt", RemarkKind::Missed, f, index, "含扩展数组/指针/返回值操作，暂保守跳过优化");
    }
  }
  int rounds = 1;
  if (level >= 2) rounds = kMaxRounds;  // -O2 反复跑，前一个 pass 可能给后一个制造机会
  for (int r = 0; r < rounds; r++) {
    bool changed = false;
    for (const Pass& p : passes()) {
      if (p.level <= level && p.run(module, out)) changed = true;
    }
    stats.rounds++;
    if (!changed) break;
  }
  drop_repeated_missed(out, first_remark);
  stats.quads_after = count_quads(module);
  return stats;
}

std::string to_string(const Remark& remark) {
  std::string kind = "已优化";
  if (remark.kind == RemarkKind::Missed) kind = "未优化";
  return "[" + remark.pass + "] " + kind + " 过程 s" + std::to_string(remark.proc) + " 第 " +
         std::to_string(remark.quad) + " 条：" + remark.message;
}

}  // namespace pl0::opt
