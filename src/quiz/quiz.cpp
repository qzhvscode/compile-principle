#include "quiz.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <set>
#include <stdexcept>

#include "../pipeline/explain.hpp"
#include "random.hpp"

namespace pl0::quiz {
namespace {

using K = QuestionKind;
using F = AnswerForm;
using Q = QOp;
using A = ir::FormArg;
using Words = std::vector<std::string>;
using Aliases = std::map<std::string, std::string>;

constexpr std::array kKinds{"level_diff", "frame_layout", "backpatch_target", "backpatch_order",
                            "postfix", "triples", "indirect_order", "semantic_rule",
                            "attribute_value", "attribute_dependency", "explain_chain"};
constexpr std::array kChapters{"课件第 7、8 章", "课件第 8 章", "课件第 7 章 S71–S82",
                               "课件第 7 章 S71–S82", "课件第 7 章 S7–S25", "课件第 7 章 S7–S25",
                               "课件第 7 章 S7–S25", "课件第 6、7 章", "课件第 6 章 S19–S24",
                               "课件第 6 章 S19–S24", "方案 §3.3"};

struct Draft {
  Question question;
  AnswerKey key;
  Words choices;
};

std::string join(const Words& words, std::string_view separator = " ") {
  std::string result;
  for (std::size_t i = 0; i < words.size(); ++i) {
    if (i != 0) result += separator;
    result += words[i];
  }
  return result;
}

std::string location(SourceRange range) {
  return std::to_string(range.begin.line) + ":" + std::to_string(range.begin.col);
}

std::string range_key(SourceRange range) {
  return std::to_string(range.file) + ":" + std::to_string(range.begin.offset) +
         ":" + std::to_string(range.end.offset);
}

Evidence evidence(std::string view, std::string key) {
  return {std::move(view), {std::move(key)}, {}, {}};
}

void source(Evidence& proof, SourceRange range, ProvId prov) {
  proof.ranges.push_back(range);
  if (prov != kNoProv) proof.prov.push_back(prov);
}

std::string symbol_name(const Module& module, std::int64_t id, Aliases* aliases = nullptr) {
  const auto& symbol = module.symbols.at(static_cast<std::size_t>(id));
  if (aliases) aliases->emplace("s" + std::to_string(id), symbol.name);
  return symbol.name;
}

std::string frame_name(const Module& module, SymId proc) {
  const auto& symbol = module.symbols.at(proc);
  return symbol.name + "（" + location(symbol.decl) + "）";
}

std::string operand_text(const Module& module, Operand operand) {
  using O = Operand::Kind;
  const auto number = std::to_string(operand.value);
  switch (operand.kind) {
    case O::None: return "-";
    case O::Sym: return symbol_name(module, operand.value);
    case O::Temp: return "t" + number;
    case O::Label: return "L" + number;
    default: return number;
  }
}

std::string quad_excerpt(const Module& module, const Function& fn, std::size_t begin,
                         std::size_t end) {
  constexpr std::array names{"Add",      "Sub",      "Mul",      "Div",      "Mod",
                             "Neg",      "Odd",      "Assign",   "Jmp",      "JEq",
                             "JNe",      "JLt",      "JLe",      "JGt",      "JGe",
                             "Jz",       "Label",    "Param",    "Call",     "Ret",
                             "Enter",    "Read",     "Write",    "Nop",      "RetVal",
                             "LoadIdx",  "StoreIdx", "AddrOf",   "LoadInd",  "StoreInd"};
  static_assert(names.size() == static_cast<std::size_t>(QOp::StoreInd) + 1);
  Words rows;
  for (std::size_t i = begin; i < end; ++i) {
    const auto& q = fn.code.at(i);
    rows.push_back("#" + std::to_string(i) + " (" + names.at(static_cast<std::size_t>(q.op)) +
                   ", " + operand_text(module, q.a1) + ", " + operand_text(module, q.a2) + ", " +
                   operand_text(module, q.res) + ")");
  }
  return join(rows, "\n");
}

std::string arg_text(const Module& module, A arg, Aliases* aliases = nullptr) {
  using Type = A::Kind;
  switch (arg.kind) {
    case Type::None: return "-";
    case Type::Sym: return symbol_name(module, arg.value, aliases);
    case Type::Ref: return "(" + std::to_string(arg.value) + ")";
    case Type::Target: return "@" + std::to_string(arg.value);
    case Type::Const: return std::to_string(arg.value);
  }
  throw std::invalid_argument("非法中间形式操作数");
}

std::string triple_text(const Module& module, const ir::Triple& row) {
  return "(" + std::string(row.op) + ", " + arg_text(module, row.args[0]) + ", " +
         arg_text(module, row.args[1]) + ")";
}

std::string unsigned_list(std::span<const std::uint32_t> values) {
  Words words;
  for (auto value : values) words.push_back(std::to_string(value));
  return "[" + join(words, ",") + "]";
}

std::string patch_text(const ir::PatchEntry& patch) {
  if (patch.op == ir::PatchOp::MakeList) return "makelist " + unsigned_list(patch.sites);
  if (patch.op == ir::PatchOp::Backpatch) {
    return "backpatch " + unsigned_list(patch.sites) + " -> " + std::to_string(*patch.target);
  }
  return "merge " + unsigned_list(patch.inputs.at(0)) + " " + unsigned_list(patch.inputs.at(1)) +
         " = " + unsigned_list(patch.sites);
}

class Pool {
 public:
  Pool(const pipeline::CompileResult& result, const QuizOptions& options)
      : result_(result), options_(options) {
    std::string program;
    for (const auto& token : result.tokens) {
      program += token.lexeme + '\n' + range_key(token.range) + '\n';
    }
    program_ = fnv1a_64(program);
    if (options.min_difficulty < 1 || options.max_difficulty > 3 ||
        options.min_difficulty > options.max_difficulty) {
      throw std::invalid_argument("难度须为 1–3 的有效区间");
    }
    if (options.kinds.empty()) {
      enabled_.fill(true);
      if (!result.events_recorded || result.profile != Profile::Advanced) {
        std::fill(enabled_.begin() + static_cast<std::ptrdiff_t>(K::AttributeValue),
                  enabled_.end(), false);
      }
    }
    for (const auto kind : options.kinds) {
      const auto index = static_cast<std::size_t>(kind);
      if (index >= enabled_.size()) throw std::invalid_argument("未知自测题型");
      if (kind >= K::AttributeValue && result.profile != Profile::Advanced) {
        throw std::invalid_argument("属性与讲解题型需要 advanced 档位");
      }
      if (kind >= K::AttributeValue && !result.events_recorded) {
        throw std::invalid_argument("属性与讲解题型需要开启 record_events");
      }
      enabled_[index] = true;
    }
  }

  bool enabled(K kind) const { return enabled_[static_cast<std::size_t>(kind)]; }

  void add(K kind, int difficulty, F form, Evidence proof, std::string prompt, std::string excerpt,
           Words answer, std::string explanation, Words choices = {}, Aliases aliases = {},
           bool local = true) {
    if (!enabled(kind) || difficulty < options_.min_difficulty ||
        difficulty > options_.max_difficulty) return;
    const auto k = static_cast<std::size_t>(kind);
    const auto id = std::string(kind_name(kind)) + "-" +
                    fnv1a_64((local ? program_ + "/" : "") + proof.keys.front());
    drafts_[k].push_back({{id, kind, kChapters[k], difficulty, std::move(prompt), std::move(excerpt),
                           form, {}, {std::move(proof)}},
                          {id, std::move(answer), std::move(explanation), std::move(aliases)},
                          std::move(choices)});
  }

  Quiz sample() {
    SplitMix64 random(options_.seed);
    Quiz quiz{options_.seed, result_.profile, {}, {}};
    std::vector<std::size_t> available;
    for (std::size_t k = 0; k < drafts_.size(); ++k) {
      auto& drafts = drafts_[k];
      if (drafts.empty()) continue;
      const auto id = [](const Draft& item) -> const std::string& { return item.question.id; };
      std::ranges::sort(drafts, {}, id);
      const auto duplicates = std::ranges::unique(drafts, {}, id);
      drafts.erase(duplicates.begin(), duplicates.end());
      fisher_yates_shuffle(drafts, random);
      available.push_back(k);
    }
    fisher_yates_shuffle(available, random);
    while (!available.empty() && quiz.questions.size() < options_.count) {
      for (const auto k : available) {
        auto& pool = drafts_[k];
        auto item = std::move(pool.back());
        pool.pop_back();
        materialize(item, random);
        quiz.questions.push_back(std::move(item.question));
        quiz.keys.push_back(std::move(item.key));
        if (quiz.questions.size() == options_.count) break;
      }
      std::erase_if(available, [&](std::size_t k) { return drafts_[k].empty(); });
    }
    return quiz;
  }

 private:
  static void materialize(Draft& item, SplitMix64& random) {
    if (item.choices.empty()) return;
    std::ranges::sort(item.choices);
    fisher_yates_shuffle(item.choices, random);
    for (auto& answer : item.key.answer) {
      const auto it = std::ranges::find(item.choices, answer);
      answer = std::string(1, static_cast<char>('A' + (it - item.choices.begin())));
    }
    for (std::size_t i = 0; i < item.choices.size(); ++i) {
      item.question.choices.push_back({std::string(1, static_cast<char>('A' + i)),
                                      std::move(item.choices[i])});
    }
  }

  const pipeline::CompileResult& result_;
  const QuizOptions& options_;
  std::string program_;
  std::array<bool, kKinds.size()> enabled_{};
  std::array<std::vector<Draft>, kKinds.size()> drafts_;
};

void symbols(Pool& pool, const pipeline::CompileResult& result) {
  for (const auto& item : result.xref) {
    for (const auto& ref : item.references) {
      auto proof = evidence("xref", "xref:" + std::to_string(item.symbol) + "@" + range_key(ref.range));
      source(proof, ref.range, ref.prov);
      pool.add(K::LevelDiff, ref.level_diff == 0 ? 1 : 2, F::Integer, std::move(proof),
               "在 " + location(ref.range) + " 引用 " + item.name + " 时，静态层差是多少？", {},
               {std::to_string(ref.level_diff)}, "静态层差等于引用点所在层减去声明所在层。");
    }
  }
  for (const auto& item : result.symbols) {
    if (item.id < result.hidden.size() && result.hidden[item.id]) continue;
    const bool procedure = item.kind == SymKind::Proc && item.frame_size > 0;
    if (!procedure && item.kind != SymKind::Var && item.kind != SymKind::Param) continue;
    const auto field = procedure ? "frame_size" : "offset";
    auto proof = evidence("symtab", "symtab:" + std::to_string(item.id) + ":" + field);
    source(proof, item.decl, item.prov);
    pool.add(K::FrameLayout, 1, F::Integer, std::move(proof),
             location(item.decl) + " 声明的 " + item.name +
                 (procedure ? " 的静态帧大小是多少？" : " 在活动记录中的偏移是多少？"), {},
             {std::to_string(procedure ? item.frame_size : item.offset)},
             procedure ? "连接单元占三格，再依次计入形参和局部变量。"
                       : "三个连接单元之后先分配形参，再按声明顺序分配局部变量。");
  }
}

void backpatch(Pool& pool, const pipeline::CompileResult& result, const Module& module) {
  std::map<SymId, std::vector<const ir::PatchEntry*>> chronological;
  for (const auto& patch : result.ledger) chronological[patch.proc].push_back(&patch);
  for (const auto& fn : module.functions) {
    const auto name = frame_name(module, fn.proc);
    const auto& entries = chronological[fn.proc];
    for (const auto* item : entries) {
      if (item->op != ir::PatchOp::Backpatch) continue;
      for (const auto site : item->sites) {
        const auto& q = fn.code.at(site);
        auto proof = evidence("backpatch", "jump:" + std::to_string(fn.proc) + "#" + std::to_string(site));
        proof.keys.push_back("backpatch#" + std::to_string(item->seq));
        if (const auto range = result.sources.find(q.prov); range != result.sources.end()) {
          source(proof, range->second, q.prov);
        }
        pool.add(K::BackpatchTarget, 2, F::Integer, std::move(proof),
                 name + " 的跳转 #" + std::to_string(site) + " 最终跳到哪条四元式？", {},
                 {std::to_string(q.res.value)}, "回填把该待填链上的跳转改写为后继四元式下标。");
      }
    }

    for (std::size_t i = 0; i + 3 <= entries.size(); ++i) {
      auto proof = evidence("backpatch", "order:" + std::to_string(fn.proc) + "#" + std::to_string(entries[i]->seq));
      Words rows;
      for (std::size_t j = i; j < i + 3; ++j) {
        rows.push_back(patch_text(*entries[j]));
        proof.keys.push_back("backpatch#" + std::to_string(entries[j]->seq));
        if (const auto range = result.sources.find(entries[j]->prov); range != result.sources.end()) {
          source(proof, range->second, entries[j]->prov);
        }
      }
      const std::set<std::string> distinct(rows.begin(), rows.end());
      if (distinct.size() != rows.size()) continue;
      pool.add(K::BackpatchOrder, 2, F::Sequence, std::move(proof),
               "把 " + name + " 的这三条操作按实际登记顺序排列。", {}, rows,
               "待填位置先入账，再按条件与语句边界确定目标。答案采用账本实际时间顺序。", rows);
    }
  }
}

void forms(Pool& pool, const pipeline::CompileResult& result, const Module& module) {
  const auto postfix = pool.enabled(K::Postfix) ? ir::to_postfix(module) : ir::Postfix{};
  for (std::size_t f = 0; f < postfix.size(); ++f) {
    const auto& fn = module.functions[f];
    const auto& groups = postfix[f].code;
    for (std::size_t j = 0; j < groups.size(); ++j) {
      const auto begin = groups[j].quad;
      const auto end = j + 1 < groups.size() ? groups[j + 1].quad : fn.code.size();
      if (std::none_of(fn.code.begin() + static_cast<std::ptrdiff_t>(begin),
                       fn.code.begin() + static_cast<std::ptrdiff_t>(end),
                       [](const Quad& q) { return q.op >= Q::Add && q.op <= Q::Odd; })) continue;
      auto proof = evidence("postfix", "postfix:" + std::to_string(fn.proc) + "#" + std::to_string(begin));
      Aliases aliases;
      Words words;
      for (const auto& word : groups[j].words) {
        words.push_back(word.op.empty() ? arg_text(module, word.arg, &aliases) : std::string(word.op));
      }
      for (std::size_t i = begin; i < end; ++i) {
        const auto prov = fn.code[i].prov;
        if (const auto range = result.sources.find(prov); range != result.sources.end()) {
          source(proof, range->second, prov);
        }
      }
      pool.add(K::Postfix, 2, F::Text, std::move(proof),
               "写出 " + frame_name(module, fn.proc) + " 这组四元式的逆波兰式，用空格分隔。",
               quad_excerpt(module, fn, begin, end), {join(words)},
               "按表达式树左到右后序生成操作数与运算符，再写出语句操作。", {}, std::move(aliases));
    }
  }

  const auto triples = pool.enabled(K::Triples) ? ir::to_triples(module) : ir::Triples{};
  for (std::size_t f = 0; f < triples.size(); ++f) {
    const auto& fn = module.functions[f];
    const auto& rows = triples[f].code;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto& row = rows[i];
      if (!row.temp && row.op != "jt") continue;
      auto proof = evidence("triples", "triples:" + std::to_string(fn.proc) + "#" + std::to_string(i));
      const auto prov = fn.code.at(row.quad).prov;
      if (const auto range = result.sources.find(prov); range != result.sources.end()) {
        source(proof, range->second, prov);
      }
      const auto answer = triple_text(module, row);
      auto changed = row;
      std::swap(changed.args[0], changed.args[1]);
      Words choices{answer};
      const auto add = [&](const ir::Triple& candidate) {
        auto label = triple_text(module, candidate);
        if (std::ranges::find(choices, label) == choices.end()) choices.push_back(std::move(label));
      };
      add(changed);
      for (std::int64_t n = 0; choices.size() < 4; ++n) {
        changed = row;
        changed.args[0] = {A::Kind::Const, n};
        add(changed);
      }
      pool.add(K::Triples, 2, F::Single, std::move(proof),
               frame_name(module, fn.proc) + " 的三元式 (" + std::to_string(i) + ") 是哪一项？",
               quad_excerpt(module, fn, 0, row.quad + 1), {answer},
               "临时量改用产生它的三元式编号。关系跳转拆成比较和 jt 两条。", std::move(choices));
    }
  }

  const auto indirect = pool.enabled(K::IndirectOrder) ? ir::to_indirect(module) : ir::IndirectTriples{};
  for (std::size_t f = 0; f < indirect.size(); ++f) {
    const auto& fn = module.functions[f];
    const auto& code = indirect[f].code;
    if (code.order.size() < 3) continue;
    auto proof = evidence("indirect_triples", "indirect:" + std::to_string(fn.proc));
    if (const auto prov = fn.code.front().prov; prov != kNoProv) {
      if (const auto range = result.sources.find(prov); range != result.sources.end()) {
        source(proof, range->second, prov);
      }
    }
    Words rows, order;
    for (std::size_t i = code.table.size(); i > 0; --i) {
      rows.push_back("(" + std::to_string(i - 1) + ") " + triple_text(module, code.table[i - 1]));
    }
    for (auto slot : code.order) order.push_back(std::to_string(slot));
    pool.add(K::IndirectOrder, 3, F::Sequence, std::move(proof),
             "根据 " + frame_name(module, fn.proc) + " 的原四元式写出间接三元式执行顺序表。",
             quad_excerpt(module, fn, 0, fn.code.size()) + "\n间接表\n" + join(rows, "\n"), std::move(order),
             "依次把原执行位置映射到表下标。重复表达式可复用同一表项，执行顺序仍保留每次出现。");
  }
}

void semantics(Pool& pool, const pipeline::CompileResult& result) {
  if (!pool.enabled(K::SemanticRule)) return;
  bool actual = false;
  const auto add = [&](const explain::DiagCatalogEntry& entry, const Diag* diag) {
    Words choices{std::string(entry.rule)};
    for (int i = 1; choices.size() < 4; ++i) {
      choices.push_back("S0" + std::to_string((entry.rule.back() - '1' + i) % 8 + 1));
    }
    const auto code = "E" + std::to_string(entry.code);
    auto proof = evidence("diagnostics", "diag:" + code + (diag ? "@" + range_key(diag->range) : ":bank"));
    Words line;
    if (diag) {
      source(proof, diag->range, kNoProv);
      for (const auto& token : result.tokens) {
        if (token.kind != TokenKind::Eof && token.range.file == diag->range.file &&
            token.range.begin.line == diag->range.begin.line) line.push_back(token.lexeme);
      }
    }
    pool.add(K::SemanticRule, 1, F::Single, std::move(proof),
             diag ? "标出的源码位置涉及哪条语义规则？" : "以下源码片段会触发哪条语义规则？",
             diag ? location(diag->range) + "  " + join(line) : std::string(entry.example),
             {std::string(entry.rule)}, std::string(entry.title) + "。 " + std::string(entry.hint),
             std::move(choices), {}, diag != nullptr);
  };
  for (const auto& diag : result.diags) {
    if (diag.code < 3001 || diag.code > 3009) continue;
    if (const auto entry = explain::explain_code(diag.code)) {
      add(*entry, &diag);
      actual = true;
    }
  }
  if (!actual) {
    for (DiagCode code = 3001; code <= 3008; ++code) {
      if (const auto entry = explain::explain_code(code)) add(*entry, nullptr);
    }
  }
}

std::string attribute_label(const explain::ParseTree& tree, const explain::AttrInstance& item) {
  const auto& node = tree.at(item.node);
  return "a" + std::to_string(item.id) + " " + explain::parse_label(node) + "." + item.name +
         "（" + location(node.range) + "）";
}

void attributes(Pool& pool, const pipeline::CompileResult& result, const explain::ParseTree& tree) {
  if (!result.attribute_graph || tree.empty()) return;
  const auto& graph = *result.attribute_graph;
  const auto all = graph.attributes();
  std::vector<std::vector<explain::AttrId>> parents(all.size());
  for (const auto& edge : graph.edges()) parents.at(edge.to).push_back(edge.from);
  for (const auto& item : all) {
    if (item.name == "place" || item.name == "inh" || item.name == "offset") {
      auto value = item.value;
      Aliases aliases;
      if (value.starts_with('s')) {
        std::size_t id = 0;
        const auto parsed = std::from_chars(value.data() + 1, value.data() + value.size(), id);
        if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && id < result.symbols.size()) {
          aliases.emplace(value, result.symbols[id].name);
          value = result.symbols[id].name;
        }
      }
      auto proof = evidence("attribute_graph", "attr:" + std::to_string(item.id));
      source(proof, tree.at(item.node).range, kNoProv);
      pool.add(K::AttributeValue, 2, F::Text, std::move(proof),
               attribute_label(tree, item) + " 的属性值是什么？", {}, {value},
               "按归约规则使用输入属性求出该值。继承属性来自左侧，综合属性由子节点或标记计算。",
               {}, std::move(aliases));
    }
    const auto& required = parents.at(item.id);
    if (required.empty() || required.size() > 20) continue;
    Words correct;
    for (const auto id : required) correct.push_back(attribute_label(tree, all[id]));
    auto choices = correct;
    for (const auto& other : all) {
      if (other.id == item.id || std::ranges::find(required, other.id) != required.end()) continue;
      choices.push_back(attribute_label(tree, other));
      if (choices.size() >= correct.size() + 3) break;
    }
    if (choices.size() == correct.size()) continue;
    auto proof = evidence("attribute_graph", "parents:" + std::to_string(item.id));
    source(proof, tree.at(item.node).range, kNoProv);
    pool.add(K::AttributeDependency, 3, F::Multiple, std::move(proof),
             "选择 " + attribute_label(tree, item) + " 直接依赖的全部实例。", {}, std::move(correct),
             "有边直接指向该实例的属性参与这一步计算。", std::move(choices));
  }
}

void explain_chain(Pool& pool, const pipeline::CompileResult& result,
                   const pipeline::ExplainIndex& index, const Module& module) {
  const auto label = [&](SymId proc, std::uint32_t quad) {
    return frame_name(module, proc) + " #" + std::to_string(quad);
  };
  for (const auto& token : result.tokens) {
    if (token.kind != TokenKind::Ident) continue;
    const auto report = index.explain_at(token.range.begin.line, token.range.begin.col);
    Words correct;
    for (const auto& q : report.quads) {
      if (q.relation == "direct") correct.push_back(label(q.proc, q.index));
    }
    if (correct.empty() || correct.size() > 20) continue;
    auto choices = correct;
    for (const auto& fn : module.functions) {
      for (std::uint32_t q = 0; q < fn.code.size() && choices.size() < correct.size() + 3; ++q) {
        auto option = label(fn.proc, q);
        if (std::ranges::find(correct, option) == correct.end()) choices.push_back(std::move(option));
      }
    }
    if (choices.size() == correct.size()) continue;
    auto proof = evidence("explain", "explain:" + range_key(token.range));
    source(proof, token.range, token.prov);
    pool.add(K::ExplainChain, 3, F::Multiple, std::move(proof),
             "选择 " + location(token.range) + " 的 " + token.lexeme + " 直接关联的全部四元式。", {},
             std::move(correct), "直接关联要求四元式的溯源祖先包含该单词，语句范围重叠并不足够。",
             std::move(choices));
  }
}

bool space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

std::string_view trim(std::string_view value) {
  while (!value.empty() && space(value.front())) value.remove_prefix(1);
  while (!value.empty() && space(value.back())) value.remove_suffix(1);
  return value;
}

std::string lowercase(std::string_view value) {
  std::string result;
  for (auto c : value) result += c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
  return result;
}

std::optional<std::int64_t> integer(std::string_view value) {
  value = trim(value);
  if (value.starts_with('+')) {
    value.remove_prefix(1);
    if (value.empty() || value.front() < '0' || value.front() > '9') return std::nullopt;
  }
  if (value.empty()) return std::nullopt;
  std::int64_t number = 0;
  const auto end = value.data() + value.size();
  const auto parsed = std::from_chars(value.data(), end, number);
  return parsed.ptr == end && parsed.ec == std::errc{} ? std::optional{number} : std::nullopt;
}

Words normalize(Words words) {
  for (auto& word : words) word = lowercase(trim(word));
  return words;
}

Words text_tokens(std::string_view value) {
  Words words;
  value = trim(value);
  while (!value.empty()) {
    const auto delimiter = std::ranges::find_if(value, space);
    const auto length = static_cast<std::size_t>(delimiter - value.begin());
    words.push_back(lowercase(value.substr(0, length)));
    value.remove_prefix(length);
    value = trim(value);
  }
  return words;
}

void judge(Verdict& verdict, const Question& question, const AnswerKey& key) {
  if (question.form == F::Integer) {
    if (verdict.given.size() != 1 || key.answer.size() != 1) return;
    const auto expected = integer(key.answer.front());
    verdict.correct = expected && integer(verdict.given.front()) == expected;
  } else if (question.form == F::Text) {
    const auto expected = text_tokens(join(key.answer));
    auto given = text_tokens(join(verdict.given));
    verdict.correct = given == expected;
    if (verdict.correct) return;
    for (auto& word : given) {
      if (const auto it = key.aliases.find(word); it != key.aliases.end()) word = lowercase(it->second);
    }
    verdict.correct = given == expected;
  } else {
    auto expected = normalize(key.answer);
    auto given = normalize(verdict.given);
    if (question.form == F::Multiple) {
      const auto canonical = [](Words& values) {
        std::erase(values, "");
        std::ranges::sort(values);
        const auto duplicate = std::ranges::unique(values);
        values.erase(duplicate.begin(), duplicate.end());
      };
      canonical(expected);
      canonical(given);
    }
    verdict.correct = given == expected;
    if (!verdict.correct && question.form == F::Sequence) {
      const auto mismatch = std::ranges::mismatch(expected, given);
      verdict.first_mismatch = static_cast<std::size_t>(mismatch.in1 - expected.begin());
    }
  }
}

}  // namespace

std::string_view kind_name(QuestionKind kind) { return kKinds.at(static_cast<std::size_t>(kind)); }

std::string_view form_name(AnswerForm form) {
  constexpr std::array names{"single", "multiple", "integer", "sequence", "text"};
  return names.at(static_cast<std::size_t>(form));
}

Quiz generate_quiz(const pipeline::CompileResult& result, const QuizOptions& options) {
  Pool pool(result, options);
  if (options.count == 0) return pool.sample();
  symbols(pool, result);
  semantics(pool, result);
  if (result.module) {
    backpatch(pool, result, *result.module);
    forms(pool, result, *result.module);
    if (pool.enabled(K::AttributeValue) || pool.enabled(K::AttributeDependency) ||
        pool.enabled(K::ExplainChain)) {
      const pipeline::ExplainIndex index(result);
      attributes(pool, result, index.tree());
      if (pool.enabled(K::ExplainChain)) explain_chain(pool, result, index, *result.module);
    }
  }
  return pool.sample();
}

std::vector<Verdict> grade(const Quiz& quiz,
                           const std::map<std::string, std::vector<std::string>>& answers) {
  std::vector<Verdict> results;
  for (const auto& question : quiz.questions) {
    Verdict verdict{question.id, false, {}, {}, {}, {}, question.evidence};
    if (const auto input = answers.find(question.id); input != answers.end()) verdict.given = input->second;
    if (const auto key = std::ranges::find(quiz.keys, question.id, &AnswerKey::question);
        key != quiz.keys.end()) {
      verdict.expected = key->answer;
      verdict.explanation = key->explanation;
      judge(verdict, question, *key);
    }
    results.push_back(std::move(verdict));
  }
  return results;
}

std::string quad_excerpt_text(const Module& module, const Function& fn, std::size_t begin,
                              std::size_t end) {
  return quad_excerpt(module, fn, begin, end);
}

}  // namespace pl0::quiz
