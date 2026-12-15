// 随机程序生成器（issue #20 Q4）。
//
// 与「随机拼接单词」不同，这里是从 `grammar/pl0.grammar` 的产生式出发往下展开，
// 展开时同步维护作用域栈，因此出来的一定是**语义合法**的程序，不需要事后筛选、
// 也不会因为筛不掉而死循环。四个引擎拿它做对拍时，任何事件流差异都是真差异。

#include "random_program.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/random.hpp"

namespace pl0::fuzz {
namespace {

/// 一层作用域里可见的名字。变量与形参都可写，常量不可写，过程带形参个数。
struct Scope {
  std::vector<std::string> consts;
  std::vector<std::string> vars;
  std::vector<std::string> params;
  struct Proc {
    std::string name;
    int arity = 0;
  };
  std::vector<Proc> procs;
};

class Generator {
 public:
  explicit Generator(const RandomProgramOptions& options) : opt_(options), rng_(options.seed) {}

  std::string run() {
    std::string text = "program prog;\n";
    block(text, 0);
    return text;
  }

 private:
  // ---------- 小工具 ----------

  int pick(int low, int high) {
    if (high <= low) return low;
    return low + static_cast<int>(rng_.next_bounded(static_cast<std::uint64_t>(high - low) + 1));
  }

  bool chance(int percent) { return pick(1, 100) <= percent; }

  /// 名字统一走全局计数器：a0/b0 之类前缀 + 单调编号，天然不重名、不遮蔽。
  std::string next_name(char prefix) {
    return std::string(1, prefix) + std::to_string(name_counter_++);
  }

  static std::string join(const std::vector<std::string>& parts, std::string_view sep) {
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
      if (i != 0) out += sep;
      out += parts[i];
    }
    return out;
  }

  static void append_all(std::vector<std::string>& dst, const std::vector<std::string>& src) {
    for (const std::string& item : src) {
      if (std::find(dst.begin(), dst.end(), item) == dst.end()) dst.push_back(item);
    }
  }

  // ---------- 可见名字查询（从最内层往外走） ----------

  std::vector<std::string> visible_writable() const {
    std::vector<std::string> out;
    for (std::size_t i = env_.size(); i > 0; --i) {
      append_all(out, env_[i - 1].vars);
      append_all(out, env_[i - 1].params);
    }
    return out;
  }

  std::vector<std::string> visible_consts() const {
    std::vector<std::string> out;
    for (std::size_t i = env_.size(); i > 0; --i) append_all(out, env_[i - 1].consts);
    return out;
  }

  std::vector<Scope::Proc> visible_procs() const {
    std::vector<Scope::Proc> out;
    for (std::size_t i = env_.size(); i > 0; --i) {
      for (const Scope::Proc& proc : env_[i - 1].procs) out.push_back(proc);
    }
    return out;
  }

  std::string declaration_name(char prefix, int index,
                               std::vector<std::string> Scope::*category) {
    if (opt_.shadow && index == 0 && env_.size() > 1) {
      auto outer = env_[env_.size() - 2].*category;
      if (!outer.empty()) {
        fisher_yates_shuffle(outer, rng_);
        return outer.front();
      }
    }
    return next_name(prefix);
  }

  // ---------- 表达式 ----------

  std::string factor(int depth) {
    const int roll = pick(0, 9);
    if (roll < 4) {
      const std::vector<std::string> names = visible_writable();
      if (!names.empty()) return names[static_cast<std::size_t>(pick(0, static_cast<int>(names.size()) - 1))];
    } else if (roll < 6) {
      const std::vector<std::string> consts = visible_consts();
      if (!consts.empty()) return consts[static_cast<std::size_t>(pick(0, static_cast<int>(consts.size()) - 1))];
    }
    if (roll >= 9 && depth < opt_.max_depth) {
      return "( " + exp(depth + 1) + " )";
    }
    return std::to_string(pick(0, static_cast<int>(opt_.max_integer)));
  }

  std::string term(int depth) {
    std::string out = factor(depth);
    if (chance(45)) {
      if (chance(50)) {
        out += " * " + factor(depth);
      } else {
        // 除数取非零字面量：不制造编译期就能确定的除以 0（E3007 的判据）。
        out += " / " + std::to_string(pick(1, 9));
      }
    }
    return out;
  }

  std::string exp(int depth) {
    std::string out;
    const int sign = pick(0, 4);  // SignOpt：空、一元 +、一元 -
    if (sign == 1) {
      out += "+ ";
    } else if (sign == 2) {
      out += "- ";
    }
    out += term(depth);
    const int tails = pick(0, opt_.max_terms);
    for (int i = 0; i < tails; ++i) {
      out += chance(50) ? " + " : " - ";
      out += term(depth);
    }
    return out;
  }

  std::string relop() {
    static constexpr std::string_view kOps[] = {"=", "<>", "<", "<=", ">", ">="};
    return std::string(kOps[static_cast<std::size_t>(pick(0, 5))]);
  }

  std::string condition(int depth) {
    if (chance(25)) return "odd ( " + exp(depth) + " )";
    std::string lhs = exp(depth);
    const std::string op = relop();
    return lhs + " " + op + " " + exp(depth);
  }

  // ---------- 语句 ----------

  std::string write_statement(int depth) {
    const int items = pick(1, 2);
    std::vector<std::string> parts;
    for (int i = 0; i < items; ++i) parts.push_back(exp(depth));
    return "write(" + join(parts, ", ") + ")";
  }

  std::string read_statement() {
    const std::vector<std::string> names = visible_writable();
    if (names.empty()) return write_statement(0);
    const int items = pick(1, 2);
    std::vector<std::string> parts;
    for (int i = 0; i < items; ++i) {
      parts.push_back(names[static_cast<std::size_t>(pick(0, static_cast<int>(names.size()) - 1))]);
    }
    return "read(" + join(parts, ", ") + ")";
  }

  std::string assign_statement(int depth) {
    const std::vector<std::string> names = visible_writable();
    if (names.empty()) return write_statement(depth);
    const std::string target = names[static_cast<std::size_t>(pick(0, static_cast<int>(names.size()) - 1))];
    return target + " := " + exp(depth);
  }

  std::string call_statement(int depth) {
    const std::vector<Scope::Proc> procs = visible_procs();
    if (procs.empty()) return write_statement(depth);
    const Scope::Proc& proc = procs[static_cast<std::size_t>(pick(0, static_cast<int>(procs.size()) - 1))];
    if (proc.arity == 0) return "call " + proc.name;
    std::vector<std::string> args;
    for (int i = 0; i < proc.arity; ++i) args.push_back(exp(depth));
    return "call " + proc.name + "(" + join(args, ", ") + ")";
  }

  std::string statement(int depth) {
    const std::vector<Scope::Proc> procs = visible_procs();
    // 0 赋值 / 1 write / 2 read / 3 call / 4 if / 5 while / 6 复合
    std::vector<int> kinds{0, 1, 2};
    if (!procs.empty()) kinds.push_back(3);
    if (depth < opt_.max_depth) {
      kinds.push_back(4);
      kinds.push_back(5);
      if (statement_budget_ > 2) kinds.push_back(6);
    }
    const int kind = kinds[static_cast<std::size_t>(pick(0, static_cast<int>(kinds.size()) - 1))];
    switch (kind) {
      case 0: return assign_statement(depth);
      case 1: return write_statement(depth);
      case 2: return read_statement();
      case 3: return call_statement(depth);
      case 4: {
        const std::string test = condition(depth);
        std::string out = "if " + test + " then " + nested_statement(depth);
        if (chance(50)) out += " else " + nested_statement(depth);
        return out;
      }
      case 5: {
        const std::string test = condition(depth);
        return "while " + test + " do " + nested_statement(depth);
      }
      default: {
        std::string out = "begin\n";
        out += statements(depth + 1);
        out += indent(depth + 1) + "end";
        return out;
      }
    }
  }

  /// if/while 的分支：优先用单条简单语句，避免规模爆炸；偶尔换成复合语句练 Body 产生式。
  std::string nested_statement(int depth) {
    if (statement_budget_ > 0 && chance(35)) {
      --statement_budget_;
      std::string out = "begin\n";
      out += statements(depth + 1);
      out += indent(depth + 1) + "end";
      return out;
    }
    --statement_budget_;
    return statement(depth + 1);
  }

  static std::string indent(int level) {
    return std::string(static_cast<std::size_t>(level) * 2, ' ');
  }

  std::string statements(int depth) {
    const int count = pick(1, opt_.max_statements);
    std::string out;
    for (int i = 0; i < count; ++i) {
      if (statement_budget_ <= 0) break;
      --statement_budget_;
      if (i != 0) out += ";\n";
      out += indent(depth) + statement(depth);
    }
    if (out.empty()) {  // Body 至少要一条语句
      out = indent(depth) + write_statement(depth);
    }
    out += "\n";
    return out;
  }

  // ---------- 块与过程 ----------

  /// 形参作为本层 params 注入，因此过程体内可以读写形参、也能读到外层变量。
  void block(std::string& out, int depth) { block(out, depth, {}); }

  void block(std::string& out, int depth, const std::vector<std::string>& params) {
    env_.emplace_back();
    env_.back().params = params;

    // 严格模式的 ConstOpt / VarOpt 产生式里没有分号：`var x` 之后直接跟下一个可选段。
    const int consts = pick(0, opt_.max_consts);
    if (consts > 0) {
      std::vector<std::string> items;
      for (int i = 0; i < consts; ++i) {
        const std::string name = declaration_name('c', i, &Scope::consts);
        items.push_back(name + " := " + std::to_string(pick(1, static_cast<int>(opt_.max_integer))));
        env_.back().consts.push_back(name);
      }
      out += indent(depth) + "const " + join(items, ", ") + "\n";
    }

    // 最外层一定要有可写变量：这样任何语句生成都有落点，不用退化成只 write。
    const int vars = depth == 0 ? pick(1, opt_.max_vars) : pick(0, opt_.max_vars);
    if (vars > 0) {
      std::vector<std::string> names;
      for (int i = 0; i < vars; ++i) {
        const std::string name = declaration_name('v', i, &Scope::vars);
        names.push_back(name);
        env_.back().vars.push_back(name);
      }
      out += indent(depth) + "var " + join(names, ", ") + "\n";
    }

    std::vector<std::string> procs;
    const int wanted = pick(0, opt_.max_procs);
    for (int i = 0; i < wanted && proc_budget_ > 0; ++i) {
      --proc_budget_;
      const std::string name = next_name('p');
      const int arity = pick(0, opt_.max_params);
      std::vector<std::string> formals;
      for (int k = 0; k < arity; ++k) formals.push_back(next_name('a'));

      // 先登记再展开过程体：@proc_begin 紧跟过程名，过程体内可以直接递归调用自己。
      env_.back().procs.push_back({name, arity});

      std::string body = indent(depth) + "procedure " + name + "(" + join(formals, ", ") + ");\n";
      block(body, depth + 1, formals);
      if (!body.empty() && body.back() == '\n') body.pop_back();  // 让 ProcTail 的 ';' 紧跟 end
      procs.push_back(std::move(body));
    }
    if (!procs.empty()) out += join(procs, ";\n") + "\n";

    out += indent(depth) + "begin\n";
    out += statements(depth + 1);
    out += indent(depth) + "end\n";

    env_.pop_back();
  }

  RandomProgramOptions opt_;
  SplitMix64 rng_;
  std::vector<Scope> env_;
  int name_counter_ = 0;
  int statement_budget_ = 60;
  int proc_budget_ = 6;
};

}  // namespace

std::string generate_program(const RandomProgramOptions& options) {
  return Generator(options).run();
}

}  // namespace pl0::fuzz
