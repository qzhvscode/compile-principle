#include "reaching.hpp"

#include "liveness.hpp"

namespace pl0::opt {

namespace {

// 本函数里出现的全部单元（call 的引用集合包含全部变量，所以变量都会出现）。
std::set<Var> universe(const Module& m, const Function& f) {
  std::set<Var> vars;
  for (const Quad& q : f.code) {
    const UseDef ud = use_def(m, f, q);
    vars.insert(ud.use.begin(), ud.use.end());
    if (ud.def) vars.insert(*ud.def);
  }
  return vars;
}

void kill(DefFacts& facts, Var v) {
  facts.erase(facts.lower_bound({v, 0}), facts.upper_bound({v, kEntryDef}));
}

// 一条四元式对到达定值集合的作用。
void transfer(const Module& m, const Function& f, std::size_t i, const std::set<Var>& vars,
              DefFacts& facts) {
  const Quad& q = f.code[i];
  if (q.op == QOp::Call || q.op == QOp::StoreInd) {
    for (const Var& v : vars)
      if (!v.temp) facts.insert({v, i});
    if (q.op == QOp::Call) {
      if (const auto def = as_var(m, q.res)) {
        kill(facts, *def);
        facts.insert({*def, i});
      }
    }
    return;
  }
  const UseDef ud = use_def(m, f, q);
  if (!ud.def) return;
  kill(facts, *ud.def);
  facts.insert({*ud.def, i});
}

}  // namespace

bool may_define(const Module& m, const Function& f, std::size_t i, Var v) {
  const Quad& q = f.code[i];
  if (q.op == QOp::Call || q.op == QOp::StoreInd) {
    if (!v.temp) return true;
  }
  const UseDef ud = use_def(m, f, q);
  return ud.def && *ud.def == v;
}

std::vector<std::size_t> ReachingDefs::defs_of(std::size_t i, Var v) const {
  std::vector<std::size_t> defs;
  const DefFacts& facts = before.at(i);
  for (auto it = facts.lower_bound({v, 0}); it != facts.end() && it->first == v; ++it)
    defs.push_back(it->second);
  return defs;
}

ReachingDefs reaching_definitions(const Module& m, const Function& f, const FlowGraph& g) {
  const std::size_t n = g.blocks.size();
  const std::set<Var> vars = universe(m, f);
  ReachingDefs rd;
  rd.in.assign(n, {});
  rd.out.assign(n, {});
  rd.before.assign(f.code.size(), {});
  if (n == 0) return rd;

  DefFacts entry;
  for (const Var& v : vars) entry.insert({v, kEntryDef});

  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t k = 0; k < n; ++k) {
      DefFacts in = k == 0 ? entry : DefFacts{};
      for (std::size_t p : g.blocks[k].pred) in.insert(rd.out[p].begin(), rd.out[p].end());
      DefFacts out = in;
      for (std::size_t i = g.blocks[k].begin; i < g.blocks[k].end; ++i)
        transfer(m, f, i, vars, out);
      if (in != rd.in[k] || out != rd.out[k]) {
        rd.in[k] = std::move(in);
        rd.out[k] = std::move(out);
        changed = true;
      }
    }
  }

  for (std::size_t k = 0; k < n; ++k) {
    DefFacts facts = rd.in[k];
    for (std::size_t i = g.blocks[k].begin; i < g.blocks[k].end; ++i) {
      rd.before[i] = facts;
      transfer(m, f, i, vars, facts);
    }
  }
  return rd;
}

std::string dump_facts(const Module& m, const DefFacts& facts) {
  std::string out = "{";
  for (const auto& [v, site] : facts) {
    if (out.size() > 1) out += ", ";
    out += var_name(m, v) + "@" + (site == kEntryDef ? std::string("入口") : std::to_string(site));
  }
  return out + "}";
}

}  // namespace pl0::opt
