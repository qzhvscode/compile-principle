#include "strict_source.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace pl0::backend {
namespace {
using std::string;
struct Word {
  string text;
  int row, col;
};
std::vector<Word> scan(std::istream& in) {
  std::vector<Word> result;
  int row = 0;
  for (string line; std::getline(in, line);) {
    ++row;
    for (size_t i = 0; i < line.size();) {
      unsigned char c = line[i];
      size_t start = i++;
      if (std::isspace(c)) continue;
      if (std::isalpha(c)) {
        while (i < line.size() && std::isalnum(static_cast<unsigned char>(line[i]))) ++i;
      } else if (std::isdigit(c)) {
        while (i < line.size() && std::isdigit(static_cast<unsigned char>(line[i]))) ++i;
      } else if (i < line.size() &&
                 ((c == ':' && line[i] == '=') ||
                  (c == '<' && (line[i] == '=' || line[i] == '>')) || (c == '>' && line[i] == '=')))
        ++i;
      result.push_back({line.substr(start, i - start), row, int(start + 1)});
    }
  }
  result.push_back({"<EOF>", row + 1, 1});
  return result;
}
struct Q {
  int id, line;
  string op, a, b, d;
};
struct Name {
  string kind, value;
  int arity = 0;
};
struct Block {
  string name, parent;
  std::map<string, Name> bindings;
  std::vector<string> declarations;
  std::vector<Q> code;
};
class Reader {
  std::vector<Word> w;
  size_t cur = 0;
  std::vector<Block> blocks;
  std::vector<int> scopes;
  int next = 100, temp = 0;
  int depth = 0;
  struct Depth {
    int& d;
    explicit Depth(int& depth) : d(depth) {
      if (++d > 256) throw std::runtime_error("source nesting limit exceeded");
    }
    ~Depth() { --d; }
  };
  Block& here() { return blocks[scopes.back()]; }
  [[noreturn]] void err(const string& s) const {
    throw std::runtime_error("source " + std::to_string(w[cur].row) + ":" +
                             std::to_string(w[cur].col) + " " + s + " (found " + w[cur].text + ")");
  }
  bool take(const string& s) {
    if (w[cur].text != s) return false;
    ++cur;
    return true;
  }
  void expect(const string& s) {
    if (!take(s)) err("expected " + s);
  }
  string name() {
    static const std::set<string> reserved = {"program", "const", "var",  "procedure", "begin",
                                              "end",     "if",    "then", "else",      "while",
                                              "do",      "call",  "read", "write",     "odd"};
    string s = w[cur].text;
    if (!std::isalpha(static_cast<unsigned char>(s[0])) || reserved.count(s))
      err("expected identifier");
    ++cur;
    return s;
  }
  string literal() {
    string s = w[cur].text;
    int n = 0;
    auto res = std::from_chars(s.data(), s.data() + s.size(), n);
    if (res.ec != std::errc{} || res.ptr != s.data() + s.size() || n < 0)
      err("expected nonnegative 32-bit integer");
    ++cur;
    return std::to_string(n);
  }
  void bind(const string& s, Name n) {
    if (!here().bindings.emplace(s, std::move(n)).second) err("duplicate declaration " + s);
  }
  Name lookup(const string& s) {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
      auto& ns = blocks[*it].bindings;
      if (ns.count(s)) return ns.at(s);
    }
    err("unknown name " + s);
  }
  string var() {
    auto n = lookup(name());
    if (n.kind != "var") err("writable variable required");
    return n.value;
  }
  int emit(int line, string op, string a = "-", string b = "-", string d = "-") {
    int i = int(here().code.size());
    here().code.push_back({next++, line, op, a, b, d});
    return i;
  }
  string math(int line, string op, string a, string b = "-") {
    string t = "%t" + std::to_string(++temp);
    emit(line, op, a, b, t);
    return t;
  }
  string factor() {
    if (take("(")) {
      Depth guard(depth);
      string v = expression();
      expect(")");
      return v;
    }
    if (std::isdigit(static_cast<unsigned char>(w[cur].text[0]))) return literal();
    auto n = lookup(name());
    if (n.kind == "proc") err("procedure used as a value");
    return n.value;
  }
  string term() {
    string a = factor();
    while (w[cur].text == "*" || w[cur].text == "/") {
      Word op = w[cur++];
      auto b = factor();
      a = math(op.row, op.text, a, b);
    }
    return a;
  }
  string expression() {
    int line = w[cur].row;
    bool neg = take("-");
    if (!neg) take("+");
    string a = term();
    if (neg) a = math(line, "neg", a);
    while (w[cur].text == "+" || w[cur].text == "-") {
      Word op = w[cur++];
      auto b = term();
      a = math(op.row, op.text, a, b);
    }
    return a;
  }
  int condition() {
    int line = w[cur].row;
    if (take("odd")) {
      auto a = expression();
      emit(line, "jodd", a, "-", std::to_string(next + 2));
    } else {
      auto a = expression();
      auto rel = w[cur].text;
      static const std::set<string> rels = {"<", "<=", ">", ">=", "=", "<>"};
      if (!rels.count(rel)) err("expected comparison");
      ++cur;
      auto b = expression();
      emit(line, "j" + rel, a, b, std::to_string(next + 2));
    }
    return emit(line, "j");
  }
  void patch(int i) { here().code[i].d = std::to_string(next); }
  void statement() {
    Depth guard(depth);
    int line = w[cur].row;
    if (take("begin")) {
      statement();
      while (take(";")) statement();
      expect("end");
    } else if (take("if")) {
      int f = condition();
      expect("then");
      statement();
      if (take("else")) {
        int end = emit(line, "j");
        patch(f);
        statement();
        patch(end);
      } else
        patch(f);
    } else if (take("while")) {
      int head = next, f = condition();
      expect("do");
      statement();
      emit(line, "j", "-", "-", std::to_string(head));
      patch(f);
    } else if (take("read")) {
      expect("(");
      do {
        emit(line, "read", "-", "-", var());
      } while (take(","));
      expect(")");
    } else if (take("write")) {
      expect("(");
      do {
        auto a = expression();
        emit(line, "write", a);
      } while (take(","));
      expect(")");
    } else if (take("call")) {
      auto c = lookup(name());
      if (c.kind != "proc") err("procedure required");
      std::vector<string> args;
      if (take("(")) {
        do {
          args.push_back(expression());
        } while (take(","));
        expect(")");
      }
      if (int(args.size()) != c.arity) err("wrong number of arguments");
      for (auto& a : args) emit(line, "param", a);
      emit(line, "call", c.value, std::to_string(args.size()));
    } else {
      auto dst = var();
      expect(":=");
      auto v = expression();
      emit(line, ":=", v, "-", dst);
    }
  }
  void block() {
    Depth guard(depth);
    if (take("const")) do {
        auto s = name();
        expect(":=");
        auto value = literal();
        bind(s, {"const", value});
      } while (take(","));
    if (take("var")) do {
        auto s = name();
        bind(s, {"var", s});
        here().declarations.push_back("local " + s);
      } while (take(","));
    if (take("procedure"))
      for (;;) {
        auto s = name(), parent = here().name, qualified = parent + "." + s;
        expect("(");
        std::vector<string> args;
        if (!take(")")) {
          do {
            args.push_back(name());
          } while (take(","));
          expect(")");
        }
        expect(";");
        bind(s, {"proc", qualified, int(args.size())});
        int index = int(blocks.size());
        blocks.push_back({qualified, parent, {}, {}, {}});
        scopes.push_back(index);
        for (auto& a : args) {
          bind(a, {"var", a});
          here().declarations.push_back("param " + a);
        }
        block();
        scopes.pop_back();
        if (!take(";")) break;
        expect("procedure");
      }
    if (w[cur].text != "begin") err("expected begin");
    statement();
    emit(w[cur - 1].row, "ret");
  }

 public:
  explicit Reader(std::istream& in) : w(scan(in)) {}
  string parse() {
    expect("program");
    auto root = name();
    expect(";");
    blocks.push_back({root, "-", {}, {}, {}});
    scopes.push_back(0);
    block();
    if (w[cur].text != "<EOF>") err("unexpected trailing input");
    std::ostringstream out;
    for (const auto& b : blocks) {
      out << "proc " << b.name << ' ' << b.parent << '\n';
      for (const auto& s : b.declarations) out << s << '\n';
      for (const auto& q : b.code)
        out << q.id << ' ' << q.line << ' ' << q.op << ' ' << q.a << ' ' << q.b << ' ' << q.d
            << '\n';
      out << "end\n";
    }
    return out.str();
  }
};
}  // namespace
std::string lower_source(std::istream& in) {
  return Reader(in).parse();
}
}  // namespace pl0::backend
