// src/lex/command.cpp —— `pl0 dfa`：正规式表、NFA、DFA、最小 DFA、等价性判定、扫描。

#include "command.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>

#include "dfa_lexer.hpp"
#include "pl0/token.hpp"
#include "spec.hpp"

namespace pl0::lex {
namespace {

/// 命令行里收集诊断的接收器（与 pipeline 的收集器同形，只用一次）。
class Collector final : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

bool read_file(const std::string& path, std::string& out) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    std::cerr << "pl0 dfa：打不开文件 " << path << "\n";
    return false;
  }
  out.assign(std::istreambuf_iterator<char>{input}, {});
  return true;
}

/// NFA 规模（状态数、字节边数、ε 边数）——报告里要用。
struct NfaStats {
  int states = 0;
  int byte_edges = 0;
  int epsilon_edges = 0;
};

NfaStats stats_of(const Nfa& nfa) {
  NfaStats stats;
  stats.states = nfa.size();
  for (const auto& row : nfa.go) {
    for (const int target : row) {
      if (target >= 0) ++stats.byte_edges;
    }
  }
  for (const auto& list : nfa.epsilon) stats.epsilon_edges += static_cast<int>(list.size());
  return stats;
}

void print_equiv(const Dfa& generated, const Dfa& hand) {
  std::cout << "\n=== 等价性判定（乘积自动机 + BFS 找最短反例）===\n"
            << "生成的最小 DFA：" << generated.live_states() << " 个状态\n"
            << "手写状态图转录：" << hand.live_states() << " 个状态\n";

  std::string witness;
  const bool same = equivalent(generated, hand, &witness);
  if (same) {
    std::cout << "结论：两者识别同一语言（乘积自动机可达对的终态标记处处相同）。\n";
    return;
  }
  std::cout << "结论：不等价，最短反例串 = \"" << escape(witness) << "\"（长度 " << witness.size()
            << "）\n";
  const int left = generated.run(witness);
  const int right = hand.run(witness);
  const std::string left_label =
      generated.accept_of(left) == 0 ? std::string("拒绝")
                                     : std::string(label_name_of(first_label(generated.accept_of(left))));
  const std::string right_label =
      hand.accept_of(right) == 0 ? std::string("拒绝")
                                 : std::string(label_name_of(first_label(hand.accept_of(right))));
  std::cout << "  生成的 DFA：" << left_label << "\n  手写的 DFA：" << right_label << "\n";
}

}  // namespace

int run_dfa_command(const std::vector<std::string>& args) {
  bool want_spec = false;
  bool want_nfa = false;
  bool want_dfa = false;
  bool want_min = false;
  bool want_equiv = false;
  std::string scan_path;
  std::string fault;

  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& arg = args[i];
    if (arg == "--spec") {
      want_spec = true;
    } else if (arg == "--nfa") {
      want_nfa = true;
    } else if (arg == "--dfa") {
      want_dfa = true;
    } else if (arg == "--min-dfa" || arg == "--min") {
      want_min = true;
    } else if (arg == "--equiv") {
      want_equiv = true;
    } else if (arg.rfind("--break=", 0) == 0) {
      fault = arg.substr(8);
    } else if (arg.rfind("--scan=", 0) == 0) {
      scan_path = arg.substr(7);
    } else if (arg == "--scan") {
      if (i + 1 >= args.size()) {
        std::cerr << "pl0 dfa：--scan 后面要跟文件名\n";
        return 1;
      }
      scan_path = args[++i];
    } else {
      std::cerr << "pl0 dfa：未知参数 " << arg << "（可用 --spec --nfa --dfa --min-dfa --equiv --scan）\n";
      return 1;
    }
  }

  const bool any = want_spec || want_nfa || want_dfa || want_min || want_equiv;
  if (!any && scan_path.empty()) {
    // 默认摘要：正规式条数与三档规模，一眼看出「生成」这条链路通了。
    const Nfa nfa = strict_nfa();
    const NfaStats stats = stats_of(nfa);
    const Dfa subset = subset_construct(nfa);
    const Dfa minimal = generated_dfa();
    const Dfa hand = hand_dfa();
    std::cout << "严格模式记号正规式：" << strict_spec().size() << " 条\n"
              << "NFA        ：" << stats.states << " 个状态，" << stats.byte_edges << " 条字节边，"
              << stats.epsilon_edges << " 条 ε 边\n"
              << "子集构造   ：" << (subset.live_states()) << " 个状态\n"
              << "最小 DFA   ：" << minimal.live_states() << " 个状态\n"
              << "手写 DFA   ：" << hand.live_states() << " 个状态\n";
    std::string witness;
    std::cout << "等价性     ：" << (equivalent(minimal, hand, &witness)
                                        ? "相同"
                                        : "不同（反例 \"" + escape(witness) + "\"）")
              << "\n";
    return 0;
  }

  if (want_spec) {
    std::cout << "=== 严格模式记号的正规式表 ===\n" << spec_table_text();
  }

  const Nfa nfa = strict_nfa();

  if (want_nfa) {
    const NfaStats stats = stats_of(nfa);
    std::cout << "\n=== Thompson 构造出的 NFA ===\n"
              << "状态 " << stats.states << " 个，字节边 " << stats.byte_edges << " 条，ε 边 "
              << stats.epsilon_edges << " 条\n"
              << "（全局初态 " << nfa.start << " 用 ε 边连到 " << strict_spec().size()
              << " 条正规式的入口）\n";
  }

  if (want_dfa) {
    std::cout << "\n=== 子集构造得到的 DFA（未最小化）===\n"
              << subset_construct(nfa, "子集构造 DFA").to_string(&label_name_of);
  }

  if (want_min) {
    std::cout << "\n=== 最小化后的 DFA ===\n" << generated_dfa().to_string(&label_name_of);
  }

  if (want_equiv) {
    Dfa hand = fault.empty() ? hand_dfa() : hand_dfa_with_fault(fault);
    if (!fault.empty()) std::cout << "\n（对手写 DFA 施加了故意改错：" << fault << "）\n";
    print_equiv(generated_dfa(), hand);
  }

  if (!scan_path.empty()) {
    std::string source;
    if (!read_file(scan_path, source)) return 1;
    const Dfa dfa = generated_dfa();
    NameTable names;
    Collector diags;
    DfaLexer lexer(dfa, source, names, diags);
    std::cout << "\n=== 用生成的 DFA 扫描 " << scan_path << " ===\n";
    for (;;) {
      const Token token = lexer.next();
      std::cout << token.range.begin.line << ":" << token.range.begin.col << "\t"
                << token_kind_name(token.kind) << "\t" << token.lexeme << "\n";
      if (token.kind == TokenKind::Eof) break;
    }
    for (const Diag& diag : diags.items) {
      std::cout << "诊断 " << diag.code << "（" << diag.range.begin.line << ":"
                << diag.range.begin.col << "）" << diag.message << "\n";
    }
  }

  return 0;
}

}  // namespace pl0::lex
