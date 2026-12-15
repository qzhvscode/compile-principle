/*
 * 程序名：reaching.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：到达定值分析：求每条四元式之前，哪些定值（哪条四元式给哪个变量赋的值）能到达这里。
 *       代码外提要用它判断不变运算、检查条件①(iii)；强度削弱要用它找归纳变量的初值。
 * 对应课件：第 10 章 10.3.1 代码外提（到达定值、ud 链）
 * 主要函数：reaching_definitions  解数据流方程，求到达定值
 *           may_define            一条四元式会不会给某个变量定值
 *           defs_of               到达某条四元式的、某个变量的全部定值点
 * 输入：整个程序 m、一个过程 f、它的程序流图 g
 * 输出：ReachingDefs（每块入口、出口和每条四元式之前的到达定值集合）
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include "reaching.hpp"

#include "liveness.hpp"

namespace pl0::opt {

// 本过程里出现过的所有单元（call 当成引用了全部变量，所以变量都在里面）
static std::set<Var> all_vars(const Module& m, const Function& f) {
  std::set<Var> vars;
  for (const Quad& q : f.code) {
    UseDef ud = use_def(m, f, q);
    for (const Var& v : ud.use) vars.insert(v);
    if (ud.has_def) vars.insert(ud.def);
  }
  return vars;
}

// 注销 v 的所有定值
static void kill(DefFacts& facts, const Var& v) {
  DefFacts::iterator it = facts.begin();
  while (it != facts.end()) {
    if (it->first == v) {
      it = facts.erase(it);  // erase 返回下一个位置
    } else {
      ++it;
    }
  }
}

// 第 i 条四元式对到达定值集合的作用：先注销被赋值变量以前的定值，再加上这一条
static void transfer(const Module& m, const Function& f, std::size_t i, const std::set<Var>& vars,
                     DefFacts& facts) {
  const Quad& q = f.code[i];
  if (q.op == QOp::Call || q.op == QOp::StoreInd) {
    // call 和通过指针写（扩展）可能改任何变量，但不一定改，所以只加不注销
    for (const Var& v : vars) {
      if (!v.temp) facts.insert(std::make_pair(v, i));
    }
    Var result;
    if (q.op == QOp::Call && as_var(m, q.res, result)) {  // 带返回值的 call 一定给结果定值
      kill(facts, result);
      facts.insert(std::make_pair(result, i));
    }
    return;
  }
  UseDef ud = use_def(m, f, q);
  if (!ud.has_def) return;
  kill(facts, ud.def);
  facts.insert(std::make_pair(ud.def, i));
}

bool may_define(const Module& m, const Function& f, std::size_t i, const Var& v) {
  const Quad& q = f.code[i];
  if (q.op == QOp::Call || q.op == QOp::StoreInd) {
    if (!v.temp) return true;  // 可能改任何变量
  }
  UseDef ud = use_def(m, f, q);
  return ud.has_def && ud.def == v;
}

std::vector<std::size_t> ReachingDefs::defs_of(std::size_t i, const Var& v) const {
  std::vector<std::size_t> defs;
  const DefFacts& facts = before.at(i);
  // set 按 (单元, 定值点) 排好了序，同一个单元的定值点是从小到大挨着的
  for (DefFacts::const_iterator it = facts.begin(); it != facts.end(); ++it) {
    if (it->first == v) defs.push_back(it->second);
  }
  return defs;
}

/*
 * 函数：reaching_definitions
 * 功能：到达定值分析
 * 输入：m 整个程序；f 一个过程；g 它的程序流图
 * 输出：ReachingDefs
 * 实现思想：数据流方程 in[B] = B 所有前驱的 out 的并集，out[B] = gen[B] ∪ (in[B] - kill[B])。
 *           首结点的 in 是每个单元的“入口定值”。这里不单独算 gen、kill，
 *           而是把块里的四元式一条条用 transfer 作用上去，效果一样。
 *           从全空开始按块的顺序反复算，直到一轮下来都不变；最后再算出每条四元式之前的集合
 */
ReachingDefs reaching_definitions(const Module& m, const Function& f, const FlowGraph& g) {
  std::size_t n = g.blocks.size();
  std::set<Var> vars = all_vars(m, f);
  ReachingDefs rd;
  rd.in.resize(n);
  rd.out.resize(n);
  rd.before.resize(f.code.size());
  if (n == 0) return rd;

  DefFacts entry;  // 首结点入口：每个单元都只有入口定值
  for (const Var& v : vars) entry.insert(std::make_pair(v, kEntryDef));

  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t k = 0; k < n; k++) {
      DefFacts in;
      if (k == 0) in = entry;
      for (std::size_t p : g.blocks[k].pred) {
        for (const std::pair<Var, std::size_t>& d : rd.out[p]) in.insert(d);
      }
      DefFacts out = in;
      for (std::size_t i = g.blocks[k].begin; i < g.blocks[k].end; i++) {
        transfer(m, f, i, vars, out);
      }
      if (in != rd.in[k] || out != rd.out[k]) {
        rd.in[k] = in;
        rd.out[k] = out;
        changed = true;
      }
    }
  }

  // 在块里从入口往后推，得到每条四元式之前的集合
  for (std::size_t k = 0; k < n; k++) {
    DefFacts facts = rd.in[k];
    for (std::size_t i = g.blocks[k].begin; i < g.blocks[k].end; i++) {
      rd.before[i] = facts;
      transfer(m, f, i, vars, facts);
    }
  }
  return rd;
}

std::string dump_facts(const Module& m, const DefFacts& facts) {
  std::string out = "{";
  bool first = true;
  for (const std::pair<Var, std::size_t>& d : facts) {
    if (!first) out += ", ";
    first = false;
    out += var_name(m, d.first) + "@";
    if (d.second == kEntryDef) {
      out += "入口";
    } else {
      out += std::to_string(d.second);
    }
  }
  return out + "}";
}

}  // namespace pl0::opt
