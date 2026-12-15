// src/grammar/railroad.cpp —— 文法铁路图（语法图）EBNF 还原与纯 SVG 生成器实现。

#include "railroad.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pl0::grammar {
namespace {

// ---------- 视觉与几何常数（全部采用偶数整数像素，消除跨平台浮点舍入差异） ----------

constexpr int kBoxHeight = 28;
constexpr int kBoxHalf = 14;
constexpr int kArcR = 10;
constexpr int kHGap = 16;
constexpr int kVGap = 14;
constexpr int kPadX = 24;
constexpr int kPadY = 20;
constexpr int kStartStub = 18;
constexpr int kEndStub = 18;
constexpr int kMinTermWidth = 44;
constexpr int kMinNontermWidth = 58;
constexpr int kEmptyWidth = 20;
constexpr int kMaxTrackWidth = 640;
constexpr int kMinCanvasWidth = 360;
constexpr int kSubtitleLineH = 15;

constexpr std::string_view kSansFont =
    "'Noto Sans CJK SC', 'Microsoft YaHei', 'PingFang SC', 'SimHei', sans-serif";
constexpr std::string_view kMonoFont =
    "'JetBrains Mono', 'Consolas', 'Noto Sans Mono CJK SC', 'Courier New', monospace";

// ---------- XML 安全转义与文本宽度估算 ----------

std::string xml_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char ch : text) {
    switch (ch) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out.push_back(ch); break;
    }
  }
  return out;
}

/// 估算 UTF-8 文本渲染宽度（返回偶数整数，便于居中对齐）。
int estimate_text_width(std::string_view text, bool monospace) {
  int px = 0;
  std::size_t i = 0;
  while (i < text.size()) {
    const auto byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x80U) {
      px += monospace ? 9 : 8;
      ++i;
    } else if ((byte & 0xE0U) == 0xC0U) {
      px += 12;
      i += 2;
    } else if ((byte & 0xF0U) == 0xE0U) {
      px += 15;  // 常见中文汉字
      i += 3;
    } else {
      px += 16;
      i += 4;
    }
  }
  if ((px & 1) != 0) ++px;
  return px;
}

int round_up_even(int v) { return ((v & 1) != 0) ? (v + 1) : v; }

// ---------- EBNF 抽象语法节点 ----------

struct Expr {
  enum class Kind : std::uint8_t {
    Empty,
    Terminal,
    Nonterminal,
    Sequence,
    Choice,
    Optional,
    OneOrMore,
    ZeroOrMore,
  };

  Kind kind = Kind::Empty;
  std::string text;
  std::vector<Expr> items;
  std::shared_ptr<Expr> body;  // Optional / OneOrMore / ZeroOrMore 主体
  std::shared_ptr<Expr> sep;   // OneOrMore 回环分隔符（可为 Empty）

  static Expr make_empty() {
    Expr e;
    e.kind = Kind::Empty;
    return e;
  }

  static Expr make_terminal(std::string label) {
    Expr e;
    e.kind = Kind::Terminal;
    e.text = std::move(label);
    return e;
  }

  static Expr make_nonterminal(std::string label) {
    Expr e;
    e.kind = Kind::Nonterminal;
    e.text = std::move(label);
    return e;
  }

  static Expr make_sequence(std::vector<Expr> seq) {
    std::vector<Expr> flat;
    for (auto& item : seq) {
      if (item.kind == Kind::Empty) continue;
      if (item.kind == Kind::Sequence) {
        for (auto& sub : item.items) flat.push_back(std::move(sub));
      } else {
        flat.push_back(std::move(item));
      }
    }
    if (flat.empty()) return make_empty();
    if (flat.size() == 1) return std::move(flat.front());
    Expr e;
    e.kind = Kind::Sequence;
    e.items = std::move(flat);
    return e;
  }

  static Expr make_choice(std::vector<Expr> branches) {
    std::vector<Expr> flat;
    for (auto& branch : branches) {
      if (branch.kind == Kind::Choice) {
        for (auto& sub : branch.items) flat.push_back(std::move(sub));
      } else {
        flat.push_back(std::move(branch));
      }
    }
    if (flat.empty()) return make_empty();
    if (flat.size() == 1) return std::move(flat.front());
    Expr e;
    e.kind = Kind::Choice;
    e.items = std::move(flat);
    return e;
  }

  static Expr make_optional(Expr inner) {
    if (inner.kind == Kind::Empty || inner.kind == Kind::Optional ||
        inner.kind == Kind::ZeroOrMore) {
      return inner;
    }
    Expr e;
    e.kind = Kind::Optional;
    e.body = std::make_shared<Expr>(std::move(inner));
    return e;
  }

  static Expr make_one_or_more(Expr inner, Expr separator) {
    Expr e;
    e.kind = Kind::OneOrMore;
    e.body = std::make_shared<Expr>(std::move(inner));
    e.sep = std::make_shared<Expr>(std::move(separator));
    return e;
  }

  static Expr make_zero_or_more(Expr inner) {
    if (inner.kind == Kind::Empty) return make_empty();
    Expr e;
    e.kind = Kind::ZeroOrMore;
    e.body = std::make_shared<Expr>(std::move(inner));
    return e;
  }
};

bool expr_equals(const Expr& a, const Expr& b) {
  if (a.kind != b.kind || a.text != b.text) return false;
  if (a.items.size() != b.items.size()) return false;
  for (std::size_t i = 0; i < a.items.size(); ++i) {
    if (!expr_equals(a.items[i], b.items[i])) return false;
  }
  const bool a_has_body = static_cast<bool>(a.body);
  const bool b_has_body = static_cast<bool>(b.body);
  if (a_has_body != b_has_body) return false;
  if (a_has_body && !expr_equals(*a.body, *b.body)) return false;

  const bool a_has_sep = static_cast<bool>(a.sep);
  const bool b_has_sep = static_cast<bool>(b.sep);
  if (a_has_sep != b_has_sep) return false;
  if (a_has_sep && !expr_equals(*a.sep, *b.sep)) return false;
  return true;
}

/// 生成人类可读的 EBNF 表达式字符串（用于图标题下方注释与索引）。
std::string format_ebnf(const Expr& e, bool parent_choice = false) {
  switch (e.kind) {
    case Expr::Kind::Empty: return "ε";
    case Expr::Kind::Terminal:
      if (e.text == "IDENT" || e.text == "INTEGER" || e.text == "EOF") return e.text;
      return "'" + e.text + "'";
    case Expr::Kind::Nonterminal: return e.text;
    case Expr::Kind::Sequence: {
      std::string out;
      for (std::size_t i = 0; i < e.items.size(); ++i) {
        if (i > 0) out += ' ';
        const bool need_paren = (e.items[i].kind == Expr::Kind::Choice);
        if (need_paren) out += "( ";
        out += format_ebnf(e.items[i], false);
        if (need_paren) out += " )";
      }
      return out;
    }
    case Expr::Kind::Choice: {
      std::string out;
      for (std::size_t i = 0; i < e.items.size(); ++i) {
        if (i > 0) out += " | ";
        out += format_ebnf(e.items[i], true);
      }
      (void)parent_choice;
      return out;
    }
    case Expr::Kind::Optional: return "[ " + format_ebnf(*e.body, false) + " ]";
    case Expr::Kind::ZeroOrMore: return "{ " + format_ebnf(*e.body, false) + " }";
    case Expr::Kind::OneOrMore: {
      const std::string body_str = format_ebnf(*e.body, false);
      if (e.sep && e.sep->kind != Expr::Kind::Empty) {
        return body_str + " { " + format_ebnf(*e.sep, false) + " " + body_str + " }";
      }
      return body_str + " { " + body_str + " }";
    }
  }
  return "";
}

// ---------- 从 Grammar 归约 EBNF（Arden 右递归消除 + 尾递归/可选内联折叠） ----------

struct RuleInfo {
  std::string name;
  Expr raw_ebnf;
  bool is_tail = false;
  bool is_opt = false;
  bool is_single_forward = false;
};

Expr production_to_expr(const std::vector<Symbol>& symbols) {
  std::vector<Expr> seq;
  for (const Symbol& sym : symbols) {
    if (sym.kind == Symbol::Kind::Action) continue;
    if (sym.kind == Symbol::Kind::Terminal) {
      seq.push_back(Expr::make_terminal(sym.text));
    } else {
      seq.push_back(Expr::make_nonterminal(sym.text));
    }
  }
  return Expr::make_sequence(std::move(seq));
}

RuleInfo analyze_rule(const std::string& name, const std::vector<const Production*>& prods) {
  RuleInfo info;
  info.name = name;

  std::vector<Expr> right_rec_prefixes;
  std::vector<Expr> non_rec_branches;
  bool has_empty_branch = false;

  for (const Production* prod : prods) {
    std::vector<Symbol> cleaned;
    for (const Symbol& sym : prod->rhs) {
      if (sym.kind != Symbol::Kind::Action) cleaned.push_back(sym);
    }
    if (cleaned.empty()) {
      has_empty_branch = true;
      continue;
    }
    if (cleaned.back().kind == Symbol::Kind::Nonterminal && cleaned.back().text == name &&
        cleaned.size() >= 2) {
      cleaned.pop_back();
      right_rec_prefixes.push_back(production_to_expr(cleaned));
    } else {
      non_rec_branches.push_back(production_to_expr(cleaned));
    }
  }

  // 检测单符号纯转发规则（例如 VarItem -> IDENT、ActualItem -> Exp）。
  if (prods.size() == 1 && !has_empty_branch && right_rec_prefixes.empty() &&
      non_rec_branches.size() == 1 &&
      (non_rec_branches[0].kind == Expr::Kind::Terminal ||
       non_rec_branches[0].kind == Expr::Kind::Nonterminal)) {
    info.is_single_forward = true;
  }

  // 仅对纯尾递归规则（A -> α A | ε，无其他非空基线分支）应用 Arden 消除；
  // 含多分支的主语法构型（如 Statement 中的 'while' Condition 'do' Statement）保留为常规分支。
  if (!right_rec_prefixes.empty() && non_rec_branches.empty() && has_empty_branch) {
    info.raw_ebnf = Expr::make_zero_or_more(Expr::make_choice(std::move(right_rec_prefixes)));
    info.is_tail = true;
  } else {
    // 非纯尾递归：将右递归候选按原产生式顺序还原回常规分支
    std::vector<Expr> all_branches;
    for (const Production* prod : prods) {
      std::vector<Symbol> cleaned;
      for (const Symbol& sym : prod->rhs) {
        if (sym.kind != Symbol::Kind::Action) cleaned.push_back(sym);
      }
      if (!cleaned.empty()) all_branches.push_back(production_to_expr(cleaned));
    }
    if (has_empty_branch) {
      if (all_branches.empty()) {
        info.raw_ebnf = Expr::make_empty();
      } else {
        info.raw_ebnf = Expr::make_optional(Expr::make_choice(std::move(all_branches)));
        info.is_opt = true;
      }
    } else {
      info.raw_ebnf = Expr::make_choice(std::move(all_branches));
    }
  }

  return info;
}

/// 尝试将 Sequence 中相邻的 `X, ZeroOrMore(Seq(Sep..., X))` 折叠为 `OneOrMore(X, Sep)`。
Expr fold_separated_loops(Expr node) {
  switch (node.kind) {
    case Expr::Kind::Sequence: {
      std::vector<Expr> folded;
      for (auto& child : node.items) {
        Expr next = fold_separated_loops(std::move(child));
        if (!folded.empty() && next.kind == Expr::Kind::ZeroOrMore && next.body) {
          const Expr& prev = folded.back();
          // 情形 1：prev 后紧跟 { prev } -> OneOrMore(prev, Empty)
          if (expr_equals(*next.body, prev)) {
            folded.back() = Expr::make_one_or_more(prev, Expr::make_empty());
            continue;
          }
          // 情形 2：prev 后紧跟 { sep... prev } -> OneOrMore(prev, sep)
          if (next.body->kind == Expr::Kind::Sequence && next.body->items.size() >= 2 &&
              expr_equals(next.body->items.back(), prev)) {
            std::vector<Expr> sep_items(next.body->items.begin(), next.body->items.end() - 1);
            Expr sep = Expr::make_sequence(std::move(sep_items));
            folded.back() = Expr::make_one_or_more(prev, std::move(sep));
            continue;
          }
        }
        folded.push_back(std::move(next));
      }
      return Expr::make_sequence(std::move(folded));
    }
    case Expr::Kind::Choice: {
      std::vector<Expr> branches;
      branches.reserve(node.items.size());
      for (auto& child : node.items) branches.push_back(fold_separated_loops(std::move(child)));
      return Expr::make_choice(std::move(branches));
    }
    case Expr::Kind::Optional:
      return Expr::make_optional(fold_separated_loops(*node.body));
    case Expr::Kind::ZeroOrMore:
      return Expr::make_zero_or_more(fold_separated_loops(*node.body));
    case Expr::Kind::OneOrMore:
      return Expr::make_one_or_more(fold_separated_loops(*node.body),
                                    fold_separated_loops(*node.sep));
    default:
      return node;
  }
}

/// 递归内联辅助规则（*Tail、*Opt 与单符号转发规则），并记录被折叠的非终结符名。
Expr expand_helpers(const Expr& node,
                    const std::string& root_name,
                    const std::map<std::string, RuleInfo>& rules,
                    std::set<std::string>& visiting,
                    std::vector<std::string>& collapsed_out) {
  auto record_collapsed = [&](const std::string& name) {
    if (std::find(collapsed_out.begin(), collapsed_out.end(), name) == collapsed_out.end()) {
      collapsed_out.push_back(name);
    }
  };

  switch (node.kind) {
    case Expr::Kind::Nonterminal: {
      if (node.text == root_name || visiting.count(node.text) > 0) return node;
      const auto it = rules.find(node.text);
      if (it == rules.end()) return node;
      const RuleInfo& target = it->second;
      if (target.is_tail || target.is_opt || target.is_single_forward) {
        record_collapsed(node.text);
        visiting.insert(node.text);
        Expr expanded = expand_helpers(target.raw_ebnf, root_name, rules, visiting, collapsed_out);
        visiting.erase(node.text);
        return expanded;
      }
      return node;
    }
    case Expr::Kind::Sequence: {
      std::vector<Expr> out;
      out.reserve(node.items.size());
      for (const Expr& child : node.items) {
        out.push_back(expand_helpers(child, root_name, rules, visiting, collapsed_out));
      }
      return Expr::make_sequence(std::move(out));
    }
    case Expr::Kind::Choice: {
      std::vector<Expr> out;
      out.reserve(node.items.size());
      for (const Expr& child : node.items) {
        out.push_back(expand_helpers(child, root_name, rules, visiting, collapsed_out));
      }
      return Expr::make_choice(std::move(out));
    }
    case Expr::Kind::Optional:
      return Expr::make_optional(
          expand_helpers(*node.body, root_name, rules, visiting, collapsed_out));
    case Expr::Kind::ZeroOrMore:
      return Expr::make_zero_or_more(
          expand_helpers(*node.body, root_name, rules, visiting, collapsed_out));
    case Expr::Kind::OneOrMore:
      return Expr::make_one_or_more(
          expand_helpers(*node.body, root_name, rules, visiting, collapsed_out),
          expand_helpers(*node.sep, root_name, rules, visiting, collapsed_out));
    default:
      return node;
  }
}

void collect_stats(const Expr& e,
                   std::vector<std::string>& terms,
                   std::vector<std::string>& nonterms,
                   bool& has_loop,
                   bool& has_optional) {
  auto add_unique = [](std::vector<std::string>& vec, const std::string& val) {
    if (std::find(vec.begin(), vec.end(), val) == vec.end()) vec.push_back(val);
  };
  switch (e.kind) {
    case Expr::Kind::Terminal:
      add_unique(terms, e.text);
      break;
    case Expr::Kind::Nonterminal:
      add_unique(nonterms, e.text);
      break;
    case Expr::Kind::Sequence:
    case Expr::Kind::Choice:
      for (const Expr& item : e.items) collect_stats(item, terms, nonterms, has_loop, has_optional);
      break;
    case Expr::Kind::Optional:
      has_optional = true;
      collect_stats(*e.body, terms, nonterms, has_loop, has_optional);
      break;
    case Expr::Kind::ZeroOrMore:
      has_optional = true;
      has_loop = true;
      collect_stats(*e.body, terms, nonterms, has_loop, has_optional);
      break;
    case Expr::Kind::OneOrMore:
      has_loop = true;
      collect_stats(*e.body, terms, nonterms, has_loop, has_optional);
      if (e.sep) collect_stats(*e.sep, terms, nonterms, has_loop, has_optional);
      break;
    case Expr::Kind::Empty:
      break;
  }
}

// ---------- SVG 几何测量与绘制引擎 ----------

struct Metrics {
  int width = 0;
  int up = 0;    // 主轨道 y 以上所需高度
  int down = 0;  // 主轨道 y 以下所需高度
};

Metrics measure_expr(const Expr& e);

Metrics measure_one_or_more(const Expr& body, const Expr& sep) {
  const Metrics bm = measure_expr(body);
  const Metrics sm = measure_expr(sep);
  const int inner_w = std::max(bm.width, sm.width);
  const int loop_dy = std::max(bm.down + kVGap + sm.up, 2 * kArcR);
  Metrics m;
  m.width = inner_w + 4 * kArcR;
  m.up = bm.up;
  m.down = loop_dy + std::max(sm.down, 8);
  return m;
}

Metrics measure_optional(const Expr& inner) {
  const Metrics im = measure_expr(inner);
  const int bypass_dy = std::max(im.up + kVGap, 2 * kArcR);
  Metrics m;
  m.width = im.width + 4 * kArcR;
  m.up = bypass_dy + 6;
  m.down = im.down;
  return m;
}

Metrics measure_expr(const Expr& e) {
  switch (e.kind) {
    case Expr::Kind::Empty:
      return {kEmptyWidth, 0, 0};
    case Expr::Kind::Terminal: {
      const int w = std::max(kMinTermWidth, round_up_even(estimate_text_width(e.text, true) + 28));
      return {w, kBoxHalf, kBoxHalf};
    }
    case Expr::Kind::Nonterminal: {
      const int w =
          std::max(kMinNontermWidth, round_up_even(estimate_text_width(e.text, false) + 28));
      return {w, kBoxHalf, kBoxHalf};
    }
    case Expr::Kind::Sequence: {
      int total_w = 0;
      int max_up = 0;
      int max_down = 0;
      for (std::size_t i = 0; i < e.items.size(); ++i) {
        const Metrics cm = measure_expr(e.items[i]);
        if (i > 0) total_w += kHGap;
        total_w += cm.width;
        max_up = std::max(max_up, cm.up);
        max_down = std::max(max_down, cm.down);
      }
      return {total_w, max_up, max_down};
    }
    case Expr::Kind::Choice: {
      if (e.items.empty()) return {kEmptyWidth, 0, 0};
      int max_w = 0;
      std::vector<Metrics> ms;
      ms.reserve(e.items.size());
      for (const Expr& b : e.items) {
        const Metrics bm = measure_expr(b);
        max_w = std::max(max_w, bm.width);
        ms.push_back(bm);
      }
      int cur_y = 0;
      for (std::size_t i = 1; i < ms.size(); ++i) {
        const int step = std::max(ms[i - 1].down + kVGap + ms[i].up, 2 * kArcR);
        cur_y += step;
      }
      Metrics m;
      m.width = max_w + 4 * kArcR;
      m.up = ms[0].up;
      m.down = cur_y + ms.back().down;
      return m;
    }
    case Expr::Kind::Optional:
      return measure_optional(*e.body);
    case Expr::Kind::OneOrMore:
      return measure_one_or_more(*e.body, *e.sep);
    case Expr::Kind::ZeroOrMore: {
      const Expr loop = Expr::make_one_or_more(*e.body, Expr::make_empty());
      return measure_optional(loop);
    }
  }
  return {kEmptyWidth, 0, 0};
}

void emit_line(std::ostringstream& out, int x1, int y1, int x2, int y2) {
  if (x1 == x2 && y1 == y2) return;
  out << "    <line class=\"track\" x1=\"" << x1 << "\" y1=\"" << y1 << "\" x2=\"" << x2
      << "\" y2=\"" << y2 << "\"/>\n";
}

void emit_arrow_right(std::ostringstream& out, int cx, int cy) {
  out << "    <polygon class=\"arrow\" points=\"" << (cx - 4) << "," << (cy - 3) << " " << (cx + 2)
      << "," << cy << " " << (cx - 4) << "," << (cy + 3) << "\"/>\n";
}

void emit_arrow_left(std::ostringstream& out, int cx, int cy) {
  out << "    <polygon class=\"arrow\" points=\"" << (cx + 4) << "," << (cy - 3) << " " << (cx - 2)
      << "," << cy << " " << (cx + 4) << "," << (cy + 3) << "\"/>\n";
}

void emit_arrow_up(std::ostringstream& out, int cx, int cy) {
  out << "    <polygon class=\"arrow\" points=\"" << (cx - 3) << "," << (cy + 4) << " " << cx
      << "," << (cy - 2) << " " << (cx + 3) << "," << (cy + 4) << "\"/>\n";
}

void emit_arrow_down(std::ostringstream& out, int cx, int cy) {
  out << "    <polygon class=\"arrow\" points=\"" << (cx - 3) << "," << (cy - 4) << " " << cx
      << "," << (cy + 2) << " " << (cx + 3) << "," << (cy - 4) << "\"/>\n";
}

void render_expr(std::ostringstream& out, const Expr& e, int x, int y);

void render_one_or_more(std::ostringstream& out, const Expr& body, const Expr& sep, int x, int y) {
  const Metrics bm = measure_expr(body);
  const Metrics sm = measure_expr(sep);
  const int inner_w = std::max(bm.width, sm.width);
  const int total_w = inner_w + 4 * kArcR;
  const int loop_y = y + std::max(bm.down + kVGap + sm.up, 2 * kArcR);

  const int body_x = x + 2 * kArcR + (inner_w - bm.width) / 2;
  const int sep_x = x + 2 * kArcR + (inner_w - sm.width) / 2;

  out << "    <g data-ebnf=\"loop\">\n";
  // 主轨进入与离开横线
  emit_line(out, x, y, body_x, y);
  emit_line(out, body_x + bm.width, y, x + total_w, y);

  // 回环轨道（从右侧向下转至 loop_y，向左经过 sep，再从左侧向上汇回主轨）
  const int rx = x + total_w - kArcR;
  const int lx = x + kArcR;
  const int r = kArcR;

  out << "    <path class=\"track\" d=\"M " << (rx - r) << " " << y << " A " << r << " " << r
      << " 0 0 1 " << rx << " " << (y + r) << " L " << rx << " " << (loop_y - r) << " A " << r
      << " " << r << " 0 0 1 " << (rx - r) << " " << loop_y << "\"/>\n";

  out << "    <path class=\"track\" d=\"M " << (lx + r) << " " << loop_y << " A " << r << " " << r
      << " 0 0 1 " << lx << " " << (loop_y - r) << " L " << lx << " " << (y + r) << " A " << r
      << " " << r << " 0 0 1 " << (lx + r) << " " << y << "\"/>\n";

  // 两侧竖线中点绘制方向箭头，不与回环内元素重叠
  const int mid_y = (y + loop_y) / 2;
  emit_arrow_down(out, rx, mid_y);
  emit_arrow_up(out, lx, mid_y);

  if (sep.kind == Expr::Kind::Empty) {
    emit_line(out, lx + r, loop_y, rx - r, loop_y);
    emit_arrow_left(out, x + total_w / 2, loop_y);
  } else {
    emit_line(out, lx + r, loop_y, sep_x, loop_y);
    emit_line(out, sep_x + sm.width, loop_y, rx - r, loop_y);
    render_expr(out, sep, sep_x, loop_y);
  }

  render_expr(out, body, body_x, y);
  out << "    </g>\n";
}

void render_optional(std::ostringstream& out, const Expr& inner, int x, int y) {
  const Metrics im = measure_expr(inner);
  const int total_w = im.width + 4 * kArcR;
  const int bypass_y = y - std::max(im.up + kVGap, 2 * kArcR);
  const int r = kArcR;

  out << "    <g data-ebnf=\"optional\">\n";
  // 主轨直接进入 inner
  emit_line(out, x, y, x + 2 * r, y);
  emit_line(out, x + 2 * r + im.width, y, x + total_w, y);

  // 上方跳过旁路（从 (x, y) 向上圆弧到 bypass_y，水平直通，再向右圆弧汇回 (x + total_w, y)）
  out << "    <path class=\"track bypass\" d=\"M " << x << " " << y << " A " << r << " " << r
      << " 0 0 0 " << (x + r) << " " << (y - r) << " L " << (x + r) << " " << (bypass_y + r)
      << " A " << r << " " << r << " 0 0 1 " << (x + 2 * r) << " " << bypass_y << " L "
      << (x + total_w - 2 * r) << " " << bypass_y << " A " << r << " " << r << " 0 0 1 "
      << (x + total_w - r) << " " << (bypass_y + r) << " L " << (x + total_w - r) << " "
      << (y - r) << " A " << r << " " << r << " 0 0 0 " << (x + total_w) << " " << y << "\"/>\n";
  emit_arrow_right(out, x + total_w / 2, bypass_y);

  render_expr(out, inner, x + 2 * r, y);
  out << "    </g>\n";
}

void render_expr(std::ostringstream& out, const Expr& e, int x, int y) {
  switch (e.kind) {
    case Expr::Kind::Empty:
      emit_line(out, x, y, x + kEmptyWidth, y);
      break;

    case Expr::Kind::Terminal: {
      const Metrics m = measure_expr(e);
      out << "    <g class=\"node-term\">\n";
      out << "      <rect class=\"term\" x=\"" << x << "\" y=\"" << (y - kBoxHalf) << "\" width=\""
          << m.width << "\" height=\"" << kBoxHeight << "\" rx=\"" << kBoxHalf << "\" ry=\""
          << kBoxHalf << "\"/>\n";
      out << "      <text class=\"term-text\" x=\"" << (x + m.width / 2) << "\" y=\"" << (y + 5)
          << "\">" << xml_escape(e.text) << "</text>\n";
      out << "    </g>\n";
      break;
    }

    case Expr::Kind::Nonterminal: {
      const Metrics m = measure_expr(e);
      out << "    <g class=\"node-nonterm\">\n";
      out << "      <rect class=\"nonterm\" x=\"" << x << "\" y=\"" << (y - kBoxHalf)
          << "\" width=\"" << m.width << "\" height=\"" << kBoxHeight
          << "\" rx=\"3\" ry=\"3\"/>\n";
      out << "      <text class=\"nonterm-text\" x=\"" << (x + m.width / 2) << "\" y=\""
          << (y + 5) << "\">" << xml_escape(e.text) << "</text>\n";
      out << "    </g>\n";
      break;
    }

    case Expr::Kind::Sequence: {
      int cur_x = x;
      for (std::size_t i = 0; i < e.items.size(); ++i) {
        if (i > 0) {
          emit_line(out, cur_x, y, cur_x + kHGap, y);
          emit_arrow_right(out, cur_x + kHGap / 2, y);
          cur_x += kHGap;
        }
        const Metrics cm = measure_expr(e.items[i]);
        render_expr(out, e.items[i], cur_x, y);
        cur_x += cm.width;
      }
      break;
    }

    case Expr::Kind::Choice: {
      if (e.items.empty()) {
        emit_line(out, x, y, x + kEmptyWidth, y);
        break;
      }
      std::vector<Metrics> ms;
      ms.reserve(e.items.size());
      int max_w = 0;
      for (const Expr& b : e.items) {
        const Metrics bm = measure_expr(b);
        max_w = std::max(max_w, bm.width);
        ms.push_back(bm);
      }
      const int total_w = max_w + 4 * kArcR;
      const int r = kArcR;

      // 计算各分支垂直坐标
      std::vector<int> ys(ms.size(), y);
      for (std::size_t i = 1; i < ms.size(); ++i) {
        const int step = std::max(ms[i - 1].down + kVGap + ms[i].up, 2 * r);
        ys[i] = ys[i - 1] + step;
      }

      out << "    <g data-ebnf=\"choice\">\n";
      // 第 0 条主轨分支
      const int bx0 = x + 2 * r + (max_w - ms[0].width) / 2;
      emit_line(out, x, y, bx0, y);
      emit_line(out, bx0 + ms[0].width, y, x + total_w, y);
      render_expr(out, e.items[0], bx0, y);

      // 第 1..n-1 条下方分支
      const int bottom_y = ys.back();
      // 左侧竖向主干（从 (x, y) 向下圆弧至 (x + r, y + r)，延展到最底分支前）
      out << "    <path class=\"track\" d=\"M " << x << " " << y << " A " << r << " " << r
          << " 0 0 1 " << (x + r) << " " << (y + r) << " L " << (x + r) << " " << (bottom_y - r)
          << "\"/>\n";
      // 右侧竖向主干
      out << "    <path class=\"track\" d=\"M " << (x + total_w - r) << " " << (bottom_y - r)
          << " L " << (x + total_w - r) << " " << (y + r) << " A " << r << " " << r << " 0 0 1 "
          << (x + total_w) << " " << y << "\"/>\n";

      for (std::size_t i = 1; i < ms.size(); ++i) {
        const int by = ys[i];
        const int bx = x + 2 * r + (max_w - ms[i].width) / 2;
        // 左侧进入弧
        out << "    <path class=\"track\" d=\"M " << (x + r) << " " << (by - r) << " A " << r
            << " " << r << " 0 0 0 " << (x + 2 * r) << " " << by << "\"/>\n";
        emit_line(out, x + 2 * r, by, bx, by);
        // 右侧汇出弧
        emit_line(out, bx + ms[i].width, by, x + total_w - 2 * r, by);
        out << "    <path class=\"track\" d=\"M " << (x + total_w - 2 * r) << " " << by << " A "
            << r << " " << r << " 0 0 0 " << (x + total_w - r) << " " << (by - r) << "\"/>\n";
        render_expr(out, e.items[i], bx, by);
      }
      out << "    </g>\n";
      break;
    }

    case Expr::Kind::Optional:
      render_optional(out, *e.body, x, y);
      break;

    case Expr::Kind::OneOrMore:
      render_one_or_more(out, *e.body, *e.sep, x, y);
      break;

    case Expr::Kind::ZeroOrMore: {
      const Expr loop = Expr::make_one_or_more(*e.body, Expr::make_empty());
      render_optional(out, loop, x, y);
      break;
    }
  }
}

void write_svg_styles(std::ostringstream& out) {
  out << "  <style>\n"
      << "    .bg { fill: #ffffff; }\n"
      << "    .title { font-family: " << kSansFont
      << "; font-size: 16px; font-weight: 700; fill: #111111; }\n"
      << "    .subtitle { font-family: " << kMonoFont << "; font-size: 11px; fill: #444444; }\n"
      << "    .divider { stroke: #d1d5db; stroke-width: 1; }\n"
      << "    .track { fill: none; stroke: #111111; stroke-width: 1.8; stroke-linecap: round; "
         "stroke-linejoin: round; }\n"
      << "    .bypass { stroke: #333333; }\n"
      << "    .arrow { fill: #111111; }\n"
      << "    .endpoint { fill: #ffffff; stroke: #111111; stroke-width: 2; }\n"
      << "    .endpoint-end { fill: #111111; stroke: #111111; stroke-width: 2; }\n"
      << "    .term { fill: #ffffff; stroke: #111111; stroke-width: 1.8; }\n"
      << "    .term-text { font-family: " << kMonoFont
      << "; font-size: 13px; font-weight: 700; fill: #111111; text-anchor: middle; }\n"
      << "    .nonterm { fill: #f3f4f6; stroke: #111111; stroke-width: 1.6; }\n"
      << "    .nonterm-text { font-family: " << kSansFont
      << "; font-size: 13px; font-weight: 600; fill: #111111; text-anchor: middle; }\n"
      << "  </style>\n";
}

/// 估算 11px 等宽副标题文本宽度（用于按画布宽度安全折行，不撑宽画布）。
int estimate_subtitle_width(std::string_view text) {
  int px = 0;
  std::size_t i = 0;
  while (i < text.size()) {
    const auto byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x80U) {
      px += 7;
      ++i;
    } else if ((byte & 0xE0U) == 0xC0U) {
      px += 10;
      i += 2;
    } else if ((byte & 0xF0U) == 0xE0U) {
      px += 12;
      i += 3;
    } else {
      px += 13;
      i += 4;
    }
  }
  return px;
}

/// 将长 EBNF 副标题按最大像素宽度折成多行（按空格优先断点，保持 UTF-8 字符完整）。
std::vector<std::string> wrap_subtitle(const std::string& text, int max_px) {
  if (max_px < 120 || estimate_subtitle_width(text) <= max_px) return {text};
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (start < text.size()) {
    while (start < text.size() && text[start] == ' ') ++start;
    if (start >= text.size()) break;
    std::size_t i = start;
    std::size_t last_space = std::string::npos;
    int cur_px = 0;
    while (i < text.size()) {
      const auto byte = static_cast<unsigned char>(text[i]);
      std::size_t step = 1;
      int ch_px = 7;
      if (byte < 0x80U) {
        step = 1;
        ch_px = 7;
      } else if ((byte & 0xE0U) == 0xC0U) {
        step = 2;
        ch_px = 10;
      } else if ((byte & 0xF0U) == 0xE0U) {
        step = 3;
        ch_px = 12;
      } else {
        step = 4;
        ch_px = 13;
      }
      if (i + step > text.size()) step = text.size() - i;
      if (cur_px + ch_px > max_px && i > start) break;
      if (text[i] == ' ') last_space = i;
      cur_px += ch_px;
      i += step;
    }
    if (i < text.size() && last_space != std::string::npos && last_space > start) {
      lines.push_back(text.substr(start, last_space - start));
      start = last_space + 1;
    } else {
      lines.push_back(text.substr(start, i - start));
      start = i;
    }
  }
  if (lines.empty()) lines.push_back(text);
  return lines;
}

struct WrappedLayout {
  bool wrapped = false;
  std::vector<Expr> rows;
  std::vector<Metrics> row_metrics;
  int inner_max_w = 0;
  int total_w = 0;
  int total_h = 0;  // 从最上边缘到最下边缘
  int first_y_off = 0;
  int last_y_off = 0;
  std::vector<int> row_y_off;  // 每行主轨相对图形顶部的 y 偏移
};

WrappedLayout layout_top_expr(const Expr& expr) {
  WrappedLayout out;
  const Metrics single = measure_expr(expr);
  if (expr.kind != Expr::Kind::Sequence || expr.items.size() < 2 ||
      single.width <= kMaxTrackWidth) {
    out.wrapped = false;
    out.rows.push_back(expr);
    out.row_metrics.push_back(single);
    out.inner_max_w = single.width;
    out.total_w = single.width;
    out.total_h = single.up + single.down;
    out.first_y_off = single.up;
    out.last_y_off = single.up;
    out.row_y_off.push_back(single.up);
    return out;
  }

  // 贪心拆分为多行，使每行宽度尽量不超过 kMaxTrackWidth
  std::vector<Expr> cur_items;
  int cur_w = 0;
  for (const Expr& item : expr.items) {
    const int iw = measure_expr(item).width;
    const int add_w = cur_items.empty() ? iw : (kHGap + iw);
    if (!cur_items.empty() && cur_w + add_w > kMaxTrackWidth) {
      out.rows.push_back(Expr::make_sequence(std::move(cur_items)));
      cur_items.clear();
      cur_w = 0;
    }
    cur_items.push_back(item);
    cur_w += cur_items.size() == 1 ? iw : (kHGap + iw);
  }
  if (!cur_items.empty()) {
    out.rows.push_back(Expr::make_sequence(std::move(cur_items)));
  }

  if (out.rows.size() <= 1) {
    out.wrapped = false;
    out.row_metrics.push_back(single);
    out.inner_max_w = single.width;
    out.total_w = single.width;
    out.total_h = single.up + single.down;
    out.first_y_off = single.up;
    out.last_y_off = single.up;
    out.row_y_off.push_back(single.up);
    return out;
  }

  out.wrapped = true;
  out.row_metrics.reserve(out.rows.size());
  for (const Expr& r_expr : out.rows) {
    const Metrics rm = measure_expr(r_expr);
    out.inner_max_w = std::max(out.inner_max_w, rm.width);
    out.row_metrics.push_back(rm);
  }
  out.total_w = out.inner_max_w + 4 * kArcR;

  int y_off = out.row_metrics[0].up;
  out.row_y_off.push_back(y_off);
  for (std::size_t i = 1; i < out.rows.size(); ++i) {
    const int gap_down = std::max(out.row_metrics[i - 1].down + kVGap, 2 * kArcR);
    const int gap_up = std::max(kVGap + out.row_metrics[i].up, 2 * kArcR);
    y_off += gap_down + gap_up;
    out.row_y_off.push_back(y_off);
  }
  out.first_y_off = out.row_y_off.front();
  out.last_y_off = out.row_y_off.back();
  out.total_h = out.last_y_off + out.row_metrics.back().down;
  return out;
}

/// 在给定偏移处绘制单张规则图的主体内容（复用于独立 SVG 和总览 SVG）。
void render_diagram_panel(std::ostringstream& out,
                          const std::string& name,
                          const std::vector<std::string>& subtitle_lines,
                          const WrappedLayout& layout,
                          int offset_y) {
  const int title_y = offset_y + 20;
  const int sub_start_y = offset_y + 37;
  const int header_h = 28 + static_cast<int>(subtitle_lines.size()) * kSubtitleLineH + 6;
  const int graph_top = offset_y + header_h + kPadY;
  const int start_x = kPadX;
  const int expr_x = start_x + kStartStub;
  const int end_x = expr_x + layout.total_w + kEndStub;

  out << "  <g class=\"rule-panel\" data-rule=\"" << xml_escape(name) << "\">\n";
  out << "    <text class=\"title\" x=\"" << kPadX << "\" y=\"" << title_y << "\">"
      << xml_escape(name) << "</text>\n";
  for (std::size_t li = 0; li < subtitle_lines.size(); ++li) {
    const int sy = sub_start_y + static_cast<int>(li) * kSubtitleLineH;
    out << "    <text class=\"subtitle\" x=\"" << kPadX << "\" y=\"" << sy << "\">"
        << xml_escape(subtitle_lines[li]) << "</text>\n";
  }

  const int first_y = graph_top + layout.first_y_off;
  const int last_y = graph_top + layout.last_y_off;

  if (!layout.wrapped) {
    emit_line(out, start_x + 4, first_y, expr_x, first_y);
    out << "    <circle class=\"endpoint\" cx=\"" << start_x << "\" cy=\"" << first_y
        << "\" r=\"4\"/>\n";
    render_expr(out, layout.rows[0], expr_x, first_y);
    emit_line(out, expr_x + layout.total_w, last_y, end_x - 4, last_y);
  } else {
    const int r = kArcR;
    const int row_x = expr_x + 2 * r;
    const int turn_x = row_x + layout.inner_max_w;

    // 起点圆圈到第 0 行左端
    emit_line(out, start_x + 4, first_y, row_x, first_y);
    out << "    <circle class=\"endpoint\" cx=\"" << start_x << "\" cy=\"" << first_y
        << "\" r=\"4\"/>\n";

    for (std::size_t i = 0; i < layout.rows.size(); ++i) {
      const int ry = graph_top + layout.row_y_off[i];
      const Metrics& rm = layout.row_metrics[i];
      render_expr(out, layout.rows[i], row_x, ry);

      if (i + 1 < layout.rows.size()) {
        const int next_y = graph_top + layout.row_y_off[i + 1];
        const int gap_down = std::max(rm.down + kVGap, 2 * r);
        const int mid_y = ry + gap_down;

        // 行尾延伸到 turn_x，再经规范 S 形续行轨道折返至下一行起点 row_x
        emit_line(out, row_x + rm.width, ry, turn_x, ry);
        out << "    <path class=\"track\" d=\"M " << turn_x << " " << ry << " A " << r << " " << r
            << " 0 0 1 " << (turn_x + r) << " " << (ry + r) << " L " << (turn_x + r) << " "
            << (mid_y - r) << " A " << r << " " << r << " 0 0 1 " << turn_x << " " << mid_y
            << " L " << row_x << " " << mid_y << " A " << r << " " << r << " 0 0 0 " << (row_x - r)
            << " " << (mid_y + r) << " L " << (row_x - r) << " " << (next_y - r) << " A " << r
            << " " << r << " 0 0 0 " << row_x << " " << next_y << "\"/>\n";
        emit_arrow_left(out, (row_x + turn_x) / 2, mid_y);
      } else {
        // 最后一行右端直接延伸到终点
        emit_line(out, row_x + rm.width, ry, end_x - 4, ry);
      }
    }
  }

  // 双环终点
  out << "    <circle class=\"endpoint\" cx=\"" << end_x << "\" cy=\"" << last_y
      << "\" r=\"5\"/>\n";
  out << "    <circle class=\"endpoint-end\" cx=\"" << end_x << "\" cy=\"" << last_y
      << "\" r=\"2.2\"/>\n";
  out << "  </g>\n";
}

bool is_core_outline_rule(const std::string& name) {
  static const std::set<std::string> kCore = {
      "Prog",      "Block",   "ConstOpt", "ConstItem", "VarOpt", "ProcItem",
      "Body",      "Statement", "Condition", "RelOp",  "Exp",    "Term",
      "Factor",
  };
  return kCore.count(name) > 0;
}

}  // namespace

RailroadCollection build_railroad_collection(const Grammar& grammar) {
  // 按左部分组产生式
  std::map<std::string, std::vector<const Production*>> by_lhs;
  for (const Production& prod : grammar.productions()) {
    by_lhs[prod.lhsName].push_back(&prod);
  }

  // 第一遍：对每个非终结符执行 Arden 右递归消除与可选识别
  std::map<std::string, RuleInfo> rules;
  for (const std::string& name : grammar.nonterminals()) {
    rules[name] = analyze_rule(name, by_lhs[name]);
  }

  RailroadCollection collection;
  collection.diagrams.reserve(grammar.nonterminals().size());

  // 缓存折行布局与副标题行，用于独立图与总览图复用
  std::vector<WrappedLayout> layouts;
  std::vector<std::string> raw_subtitles;
  layouts.reserve(grammar.nonterminals().size());
  raw_subtitles.reserve(grammar.nonterminals().size());

  for (std::size_t i = 0; i < grammar.nonterminals().size(); ++i) {
    const std::string& name = grammar.nonterminals()[i];
    const RuleInfo& info = rules.at(name);

    std::set<std::string> visiting;
    visiting.insert(name);
    std::vector<std::string> collapsed;
    Expr expanded = expand_helpers(info.raw_ebnf, name, rules, visiting, collapsed);
    expanded = fold_separated_loops(std::move(expanded));

    const WrappedLayout layout = layout_top_expr(expanded);
    const std::string ebnf_text = format_ebnf(expanded, false);

    std::string subtitle = name + " ::= " + ebnf_text;
    if (!collapsed.empty()) {
      subtitle += "  [还原自: ";
      for (std::size_t k = 0; k < collapsed.size(); ++k) {
        if (k > 0) subtitle += ", ";
        subtitle += collapsed[k];
      }
      subtitle += "]";
    }

    // 画布宽度由铁路图主体决定，不再被长 EBNF 副标题撑宽
    const int graph_w = kPadX * 2 + kStartStub + layout.total_w + kEndStub;
    const int svg_w = std::max(graph_w, kMinCanvasWidth);
    const std::vector<std::string> sub_lines = wrap_subtitle(subtitle, svg_w - 2 * kPadX);
    const int header_h = 28 + static_cast<int>(sub_lines.size()) * kSubtitleLineH + 6;
    const int svg_h = header_h + kPadY * 2 + layout.total_h;

    std::ostringstream svg;
    svg << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << svg_w << "\" height=\""
        << svg_h << "\" viewBox=\"0 0 " << svg_w << " " << svg_h << "\">\n";
    write_svg_styles(svg);
    svg << "  <rect class=\"bg\" x=\"0\" y=\"0\" width=\"" << svg_w << "\" height=\"" << svg_h
        << "\"/>\n";
    render_diagram_panel(svg, name, sub_lines, layout, 0);
    svg << "</svg>\n";

    RailroadDiagram diag;
    diag.nonterm_id = static_cast<std::uint16_t>(i + 1);
    diag.name = name;
    diag.ebnf_text = ebnf_text;
    diag.svg = svg.str();
    diag.collapsed_rules = std::move(collapsed);
    diag.is_core_rule = is_core_outline_rule(name);
    diag.width = svg_w;
    diag.height = svg_h;
    collect_stats(expanded, diag.terminals_rendered, diag.nonterms_rendered, diag.has_loop,
                  diag.has_optional);

    collection.diagrams.push_back(std::move(diag));
    layouts.push_back(layout);
    raw_subtitles.push_back(std::move(subtitle));
  }

  // 生成大纲核心主构型总览 SVG（若自定义小文法不含默认核心名，则收全全部非终结符）
  std::vector<std::size_t> overview_indices;
  for (std::size_t i = 0; i < collection.diagrams.size(); ++i) {
    if (collection.diagrams[i].is_core_rule) overview_indices.push_back(i);
  }
  if (overview_indices.empty()) {
    for (std::size_t i = 0; i < collection.diagrams.size(); ++i) overview_indices.push_back(i);
  }

  int overview_w = 560;
  for (const std::size_t idx : overview_indices) {
    overview_w = std::max(overview_w, collection.diagrams[idx].width);
  }
  std::vector<std::vector<std::string>> ov_sub_lines(overview_indices.size());
  std::vector<int> ov_heights(overview_indices.size(), 0);
  int overview_h = 56;  // 顶部总标题
  for (std::size_t pos = 0; pos < overview_indices.size(); ++pos) {
    const std::size_t idx = overview_indices[pos];
    ov_sub_lines[pos] = wrap_subtitle(raw_subtitles[idx], overview_w - 2 * kPadX);
    const int hh = 28 + static_cast<int>(ov_sub_lines[pos].size()) * kSubtitleLineH + 6;
    ov_heights[pos] = hh + kPadY * 2 + layouts[idx].total_h;
    overview_h += ov_heights[pos] + 12;
  }
  overview_h += 12;

  std::ostringstream ov;
  ov << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
  ov << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << overview_w << "\" height=\""
     << overview_h << "\" viewBox=\"0 0 " << overview_w << " " << overview_h << "\">\n";
  write_svg_styles(ov);
  ov << "  <rect class=\"bg\" x=\"0\" y=\"0\" width=\"" << overview_w << "\" height=\""
     << overview_h << "\"/>\n";
  ov << "  <text class=\"title\" x=\"" << kPadX << "\" y=\"30\">PL/0 严格文法 EBNF 铁路图总览（核心构型）</text>\n";
  ov << "  <line class=\"divider\" x1=\"" << kPadX << "\" y1=\"42\" x2=\"" << (overview_w - kPadX)
     << "\" y2=\"42\"/>\n";

  int cur_y = 52;
  for (std::size_t pos = 0; pos < overview_indices.size(); ++pos) {
    const std::size_t idx = overview_indices[pos];
    const RailroadDiagram& diag = collection.diagrams[idx];
    render_diagram_panel(ov, diag.name, ov_sub_lines[pos], layouts[idx], cur_y);
    cur_y += ov_heights[pos] + 6;
    if (pos + 1 < overview_indices.size()) {
      ov << "  <line class=\"divider\" x1=\"" << kPadX << "\" y1=\"" << cur_y << "\" x2=\""
         << (overview_w - kPadX) << "\" y2=\"" << cur_y << "\"/>\n";
    }
    cur_y += 6;
  }
  ov << "</svg>\n";
  collection.overview_svg = ov.str();

  // 生成确定性 Markdown 索引
  std::ostringstream md;
  md << "# PL/0 语法图（铁路图）索引\n\n";
  md << "由 `pl0 grammar --railroad` 从内嵌严格文法自动生成（共 " << collection.diagrams.size()
     << " 个非终结符，核心构型汇总见 [overview.svg](overview.svg)）。\n\n";
  md << "| 编号 | 非终结符 | EBNF 还原形式 | 折叠辅助规则 | 文件 |\n";
  md << "|---:|---|---|---|---|\n";
  for (const RailroadDiagram& diag : collection.diagrams) {
    std::string collapsed_str = "—";
    if (!diag.collapsed_rules.empty()) {
      collapsed_str.clear();
      for (std::size_t k = 0; k < diag.collapsed_rules.size(); ++k) {
        if (k > 0) collapsed_str += ", ";
        collapsed_str += "`" + diag.collapsed_rules[k] + "`";
      }
    }
    // 转义 Markdown 表格竖线
    std::string ebnf_md;
    for (const char ch : diag.ebnf_text) {
      if (ch == '|') {
        ebnf_md += "\\|";
      } else {
        ebnf_md.push_back(ch);
      }
    }
    md << "| " << diag.nonterm_id << " | `" << diag.name << "` | `" << ebnf_md << "` | "
       << collapsed_str << " | [" << diag.name << ".svg](" << diag.name << ".svg) |\n";
  }
  collection.index_markdown = md.str();

  return collection;
}

bool write_railroad_directory(const RailroadCollection& collection,
                              const std::filesystem::path& out_dir,
                              std::string& error) {
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  if (ec) {
    error = "无法创建输出目录 " + out_dir.string() + "：" + ec.message();
    return false;
  }

  auto write_binary = [&](const std::filesystem::path& path, const std::string& content) -> bool {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
      error = "无法写入文件 " + path.string();
      return false;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out) {
      error = "写入文件失败 " + path.string();
      return false;
    }
    return true;
  };

  for (const RailroadDiagram& diag : collection.diagrams) {
    if (!write_binary(out_dir / (diag.name + ".svg"), diag.svg)) return false;
  }
  if (!write_binary(out_dir / "overview.svg", collection.overview_svg)) return false;
  if (!write_binary(out_dir / "index.md", collection.index_markdown)) return false;
  return true;
}

}  // namespace pl0::grammar
