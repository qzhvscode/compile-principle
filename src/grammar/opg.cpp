// src/grammar/opg.cpp —— 表达式子文法的 FIRSTVT / LASTVT 与算符优先关系表。
//
// 表达式子文法（左递归，等价于严格文法的 Exp/Term/Factor）：
//     E -> E + T | E - T | T
//     T -> T * F | T / F | F
//     F -> ( E ) | IDENT | INTEGER
//   （一元 +/- 属于严格文法的 SignOpt，不在这里，见 opg.hpp 的说明。）
//
// 算法（课件第 5 章 S31–S72）：
//   FIRSTVT(P) = { a | P ⇒+ a… 或 P ⇒+ Q a… }   （最左终结符集）
//   LASTVT(P)  = { a | P ⇒+ …a 或 P ⇒+ …a Q }   （最右终结符集）
//   优先关系（教材三条规则，对产生式 A -> X1 … Xn 考察相邻符号）：
//     (1) a ⋖ b   存在 A -> … a B … 且 b ∈ FIRSTVT(B)
//     (2) a ≐ b   存在 A -> … a b … 或 A -> … a B b …
//     (3) a ⋗ b   存在 A -> … B b … 且 a ∈ LASTVT(B)
//   FIRSTVT/LASTVT 用不动点迭代（因为子文法是左递归的）。

#include "opg.hpp"

#include <algorithm>

namespace pl0::grammar {
namespace {

using K = TokenKind;

// 子文法的非终结符编号（局部，与严格文法的 NontermId 无关）。
enum class Nt : int { E = 0, T = 1, F = 2, Count = 3 };

// 子文法符号：终结符或非终结符。
struct Sym {
  bool terminal = false;
  TokenKind tok = K::Eof;  ///< terminal 时为终结符
  Nt nt = Nt::E;           ///< 非终结符
};

// 一条产生式：lhs -> rhs。
struct Prod {
  Nt lhs;
  std::vector<Sym> rhs;
};

// 表达式子文法（左递归）。
// 注意：一元 +/- 不在子文法里——它属于严格文法的 SignOpt（表达式最前），
// 与二元 AddOp 分离。若把 F -> + F | - F 放进来，会与二元的 + - 用同一个
// TokenKind，导致优先关系表无法区分一元/二元（* ⋖ + 与 + ⋖ * 打架）。
const std::vector<Prod>& subgrammar() {
  static const std::vector<Prod> g = [] {
    auto t = [](TokenKind k) { Sym s; s.terminal = true; s.tok = k; return s; };
    auto n = [](Nt x) { Sym s; s.terminal = false; s.nt = x; return s; };
    std::vector<Prod> p;
    // E -> E + T | E - T | T
    p.push_back({Nt::E, {n(Nt::E), t(K::Plus), n(Nt::T)}});
    p.push_back({Nt::E, {n(Nt::E), t(K::Minus), n(Nt::T)}});
    p.push_back({Nt::E, {n(Nt::T)}});
    // T -> T * F | T / F | F
    p.push_back({Nt::T, {n(Nt::T), t(K::Star), n(Nt::F)}});
    p.push_back({Nt::T, {n(Nt::T), t(K::Slash), n(Nt::F)}});
    p.push_back({Nt::T, {n(Nt::F)}});
    // F -> ( E ) | IDENT | INTEGER
    p.push_back({Nt::F, {t(K::LParen), n(Nt::E), t(K::RParen)}});
    p.push_back({Nt::F, {t(K::Ident)}});
    p.push_back({Nt::F, {t(K::Integer)}});
    return p;
  }();
  return g;
}

bool contains(const std::vector<TokenKind>& set, TokenKind k) {
  return std::find(set.begin(), set.end(), k) != set.end();
}

bool merge(std::vector<TokenKind>& dst, const std::vector<TokenKind>& src) {
  bool changed = false;
  for (TokenKind k : src) {
    if (!contains(dst, k)) {
      dst.push_back(k);
      changed = true;
    }
  }
  return changed;
}

}  // namespace

OpgTable OpgTable::build() {
  OpgTable out;
  const auto& prods = subgrammar();

  // ---- FIRSTVT / LASTVT 不动点迭代（课件第 5 章 S38–S40）----
  //
  // 教材三条规则，只看右部的前两个符号（P -> X1 X2 …）：
  //   P -> a …       ⇒ a ∈ FIRSTVT(P)
  //   P -> Q a …     ⇒ a ∈ FIRSTVT(P)
  //   P -> Q …       ⇒ FIRSTVT(Q) ⊆ FIRSTVT(P)
  // 子文法无 ε 产生式；「再看第三、四个符号」不会新增终结符（Q 不可空，
  // Q 之后能出现的首终结符只可能是紧跟的那个），所以扫两个符号就够。
  // LASTVT 是它的镜像，对称地从右往左看。
  //
  // 迭代到不动点：子文法左递归（E -> E + T），必须反复扫到集合不再变化为止。
  bool changed = true;
  while (changed) {
    changed = false;
    for (const Prod& p : prods) {
      auto& fv = out.firstvt_[static_cast<int>(p.lhs)];
      auto& lv = out.lastvt_[static_cast<int>(p.lhs)];

      // FIRSTVT：右部第 1、2 个符号。
      if (!p.rhs.empty()) {
        const Sym& first = p.rhs[0];
        if (first.terminal) {
          if (!contains(fv, first.tok)) { fv.push_back(first.tok); changed = true; }
        } else {
          auto it = out.firstvt_.find(static_cast<int>(first.nt));
          if (it != out.firstvt_.end() && merge(fv, it->second)) changed = true;
          // P -> Q a …：Q 不可空，紧跟的终结符也算首终结符。
          if (p.rhs.size() > 1 && p.rhs[1].terminal) {
            if (!contains(fv, p.rhs[1].tok)) { fv.push_back(p.rhs[1].tok); changed = true; }
          }
        }
      }

      // LASTVT：右部倒数第 1、2 个符号。
      if (!p.rhs.empty()) {
        const Sym& last = p.rhs.back();
        if (last.terminal) {
          if (!contains(lv, last.tok)) { lv.push_back(last.tok); changed = true; }
        } else {
          auto it = out.lastvt_.find(static_cast<int>(last.nt));
          if (it != out.lastvt_.end() && merge(lv, it->second)) changed = true;
          // P -> … a Q：Q 不可空，紧邻的终结符也算末终结符。
          if (p.rhs.size() > 1 && p.rhs[p.rhs.size() - 2].terminal) {
            const TokenKind tok = p.rhs[p.rhs.size() - 2].tok;
            if (!contains(lv, tok)) { lv.push_back(tok); changed = true; }
          }
        }
      }
    }
  }

  // ---- 优先关系表 ----
  const auto n = static_cast<std::size_t>(TokenKind::Count_);
  out.table_.assign(n, std::vector<OpgRelation>(n, OpgRelation::None));

  for (const Prod& p : prods) {
    for (std::size_t i = 0; i + 1 < p.rhs.size(); ++i) {
      const Sym& a = p.rhs[i];
      const Sym& b = p.rhs[i + 1];

      // 规则 (2)：a ≐ b（终结符-终结符相邻）
      if (a.terminal && b.terminal) {
        out.table_[static_cast<std::size_t>(a.tok)][static_cast<std::size_t>(b.tok)] =
            OpgRelation::Equal;
        continue;
      }

      // 规则 (1)：a ⋖ b（a 终结符，b 非终结符 → a ⋖ FIRSTVT(b)）
      if (a.terminal && !b.terminal) {
        auto it = out.firstvt_.find(static_cast<int>(b.nt));
        if (it != out.firstvt_.end()) {
          for (TokenKind t : it->second) {
            out.table_[static_cast<std::size_t>(a.tok)][static_cast<std::size_t>(t)] =
                OpgRelation::Less;
          }
        }
        continue;
      }

      // 规则 (3)：a ⋗ b（a 非终结符，b 终结符 → LASTVT(a) ⋗ b）
      if (!a.terminal && b.terminal) {
        auto it = out.lastvt_.find(static_cast<int>(a.nt));
        if (it != out.lastvt_.end()) {
          for (TokenKind t : it->second) {
            out.table_[static_cast<std::size_t>(t)][static_cast<std::size_t>(b.tok)] =
                OpgRelation::Greater;
          }
        }
        continue;
      }
      // 非终结符-非终结符：子文法里不出现（左递归里相邻符号总有终结符）。
    }
  }

  return out;
}

OpgRelation OpgTable::relation(TokenKind a, TokenKind b) const {
  return table_[static_cast<std::size_t>(a)][static_cast<std::size_t>(b)];
}

std::string OpgTable::to_string() const {
  std::string result;
  for (std::size_t a = 0; a < table_.size(); ++a) {
    for (std::size_t b = 0; b < table_[a].size(); ++b) {
      const OpgRelation r = table_[a][b];
      if (r == OpgRelation::None) continue;
      const char* op = r == OpgRelation::Less    ? " ⋖ "
                       : r == OpgRelation::Equal ? " ≐ "
                                                  : " ⋗ ";
      result += token_kind_name(static_cast<TokenKind>(a));
      result += op;
      result += token_kind_name(static_cast<TokenKind>(b));
      result += "\n";
    }
  }
  return result;
}

}  // namespace pl0::grammar
