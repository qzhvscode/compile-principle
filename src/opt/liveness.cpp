#include "liveness.hpp"

namespace pl0::opt {

namespace {
bool is_variable(const Symbol& s) {
  return s.kind == SymKind::Var || s.kind == SymKind::Param || s.kind == SymKind::RefParam;
}
}  // namespace

UseDef use_def(const Module& m, const Function& f, const Quad& q) {
  UseDef r;
  auto use = [&](const Operand& x) {
    if (auto v = as_var(m, x)) r.use.insert(*v);
  };
  switch (q.op) {
    case QOp::Call:
      for (const Symbol& s : m.symbols)
        if (is_variable(s)) r.use.insert(Var{false, s.id});
      r.def = as_var(m, q.res);
      break;
    case QOp::Ret:
      for (const Symbol& s : m.symbols)
        if (is_variable(s) && s.scope != f.proc) r.use.insert(Var{false, s.id});
      break;
    case QOp::Read: r.def = as_var(m, q.res); break;
    case QOp::Assign:
      use(q.a1);
      r.def = as_var(m, q.res);
      break;
    case QOp::Write:
    case QOp::Param:
    case QOp::RetVal: use(q.a1); break;
    case QOp::LoadIdx:
      use(q.a2);
      r.def = as_var(m, q.res);
      break;
    case QOp::StoreIdx:
      use(q.a2);
      use(q.res);
      break;
    case QOp::AddrOf: r.def = as_var(m, q.res); break;
    case QOp::LoadInd:
      use(q.a1);
      r.def = as_var(m, q.res);
      break;
    case QOp::StoreInd:
      use(q.a1);
      use(q.a2);
      break;
    default:
      if (is_arith(q.op)) {
        use(q.a1);
        use(q.a2);
        r.def = as_var(m, q.res);
      } else if (is_conditional(q.op)) {
        use(q.a1);
        use(q.a2);
      }
      break;
  }
  return r;
}

Liveness live_variables(const Module& m, const Function& f, const FlowGraph& g) {
  const std::size_t n = g.blocks.size();
  std::vector<UseDef> ud(f.code.size());
  for (std::size_t i = 0; i < f.code.size(); ++i) ud[i] = use_def(m, f, f.code[i]);

  // USE[B]：在 B 中先引用后定值的单元；DEF[B]：在 B 中先定值的单元。
  std::vector<VarSet> use(n), def(n);
  for (std::size_t k = 0; k < n; ++k) {
    for (std::size_t i = g.blocks[k].begin; i < g.blocks[k].end; ++i) {
      for (const Var& v : ud[i].use)
        if (!def[k].count(v)) use[k].insert(v);
      if (ud[i].def && !use[k].count(*ud[i].def)) def[k].insert(*ud[i].def);
    }
  }

  Liveness lv;
  lv.in.assign(n, {});
  lv.out.assign(n, {});
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t k = n; k-- > 0;) {
      VarSet out;
      for (std::size_t s : g.blocks[k].succ) out.insert(lv.in[s].begin(), lv.in[s].end());
      VarSet in = use[k];
      for (const Var& v : out)
        if (!def[k].count(v)) in.insert(v);
      if (in != lv.in[k] || out != lv.out[k]) {
        lv.in[k] = std::move(in);
        lv.out[k] = std::move(out);
        changed = true;
      }
    }
  }

  // 块内从出口往回推，得到每条四元式之后的活跃集合。
  lv.after.assign(f.code.size(), {});
  for (std::size_t k = 0; k < n; ++k) {
    VarSet live = lv.out[k];
    for (std::size_t i = g.blocks[k].end; i-- > g.blocks[k].begin;) {
      lv.after[i] = live;
      if (ud[i].def) live.erase(*ud[i].def);
      live.insert(ud[i].use.begin(), ud[i].use.end());
    }
  }
  return lv;
}

std::string dump_set(const Module& m, const VarSet& s) {
  std::string out = "{";
  for (const Var& v : s) {
    if (out.size() > 1) out += ", ";
    out += var_name(m, v);
  }
  return out + "}";
}

}  // namespace pl0::opt
