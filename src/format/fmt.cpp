// src/format/fmt.cpp —— PL/0 无损源码格式化器与 `pl0 fmt` 子命令。
//
// 【怎么排版】
//   用既有的 Lexer + RecursiveDescentParser 扫一遍源码，EventSink 收集
//   Enter/Exit/Token 建立语法树；语法正确才按文法规则输出，绝不输出半截结果。
//   所有单词的 lexeme 原样照抄（标识符大小写与整数写法不变），只在单词之间
//   重新插入换行与空格；相邻两词在原文中的行距 >= 2 时，在语句/声明边界
//   最多保留 1 个空行。
//
// 【规则摘要】详见 src/format/README.md。

#include "fmt.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../lex/lexer.hpp"
#include "../lex/name_table.hpp"
#include "../parse/recursive_descent.hpp"
#include "pl0/event.hpp"
#include "pl0/parser_engine.hpp"
#include "pl0/token.hpp"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace pl0::format {
namespace {

using K = TokenKind;
using N = NontermId;

struct Node {
  bool is_token = false;
  Token tok{};
  N rule = N::Prog;
  std::vector<Node> children;
};

class TreeSink final : public EventSink {
 public:
  void on_event(const Event& event) override {
    switch (event.kind) {
      case EventKind::Enter: {
        Node node;
        node.rule = static_cast<N>(event.id);
        stack_.push_back(std::move(node));
        break;
      }
      case EventKind::Exit: {
        if (stack_.size() < 2) break;
        Node finished = std::move(stack_.back());
        stack_.pop_back();
        stack_.back().children.push_back(std::move(finished));
        break;
      }
      case EventKind::Token: {
        if (event.token == nullptr || event.token->kind == K::Eof) break;
        if (stack_.empty()) break;
        Node leaf;
        leaf.is_token = true;
        leaf.tok = *event.token;
        stack_.back().children.push_back(std::move(leaf));
        break;
      }
      case EventKind::Action:
      case EventKind::Error:
        break;
    }
  }

  const Node* root() const { return stack_.size() == 1 ? &stack_.front() : nullptr; }

 private:
  std::vector<Node> stack_;
};

class LexerStream final : public TokenStream {
 public:
  LexerStream(std::string_view source, NameTable& names, DiagSink& diags)
      : lexer_(source, names, diags, 0) {}

  Token next() override {
    if (eof_) return eof_token_;
    Token token = lexer_.next();
    if (token.kind == K::Eof) {
      eof_ = true;
      eof_token_ = token;
    }
    return token;
  }

 private:
  Lexer lexer_;
  Token eof_token_{};
  bool eof_ = false;
};

class DiagCollector final : public DiagSink {
 public:
  explicit DiagCollector(std::vector<Diag>& out) : out_(out) {}
  void report(Diag diag) override { out_.push_back(std::move(diag)); }

 private:
  std::vector<Diag>& out_;
};

// ---------------------------------------------------------------------------
// 语法树导航辅助
// ---------------------------------------------------------------------------

const Token* find_token(const Node& node, K kind) {
  for (const Node& child : node.children) {
    if (child.is_token && child.tok.kind == kind) return &child.tok;
  }
  return nullptr;
}

const Token& token_or_empty(const Node& node, K kind) {
  if (const Token* found = find_token(node, kind); found != nullptr) return *found;
  static const Token empty{};
  return empty;
}

const Token& first_node_token(const Node& node) {
  for (const Node& child : node.children) {
    if (child.is_token) return child.tok;
    const Token& nested = first_node_token(child);
    if (!nested.lexeme.empty() || nested.kind != K::Eof) return nested;
  }
  static const Token empty{};
  return empty;
}

std::vector<const Node*> subnodes(const Node& node) {
  std::vector<const Node*> out;
  for (const Node& child : node.children) {
    if (!child.is_token) out.push_back(&child);
  }
  return out;
}

bool is_begin_statement(const Node& statement) {
  const Token* first = nullptr;
  for (const Node& child : statement.children) {
    if (child.is_token) {
      first = &child.tok;
      break;
    }
    const Token& nested = first_node_token(child);
    if (!nested.lexeme.empty() || nested.kind != K::Eof) {
      first = &nested;
      break;
    }
  }
  return first != nullptr && first->kind == K::KwBegin;
}

// ---------------------------------------------------------------------------
// 输出缓冲区：负责缩进、换行、单词间空格与原文空行保留
// ---------------------------------------------------------------------------

class Writer {
 public:
  void begin_line(int indent, const Token& first, bool allow_blank) {
    if (started_) {
      out_ += '\n';
      if (allow_blank && has_last_ && first.range.begin.line >= last_.range.end.line + 2) {
        out_ += '\n';
      }
    }
    started_ = true;
    indent_ = indent;
    at_line_start_ = true;
    pending_space_ = false;
  }

  void space() {
    if (!at_line_start_) pending_space_ = true;
  }

  void text(const Token& token) {
    flush_prefix();
    out_ += token.lexeme;
    last_ = token;
    has_last_ = true;
  }

  void word(const Token& token) {
    space();
    text(token);
  }

  void op(const Token& token) {
    space();
    text(token);
    space();
  }

  std::string finish() {
    if (!out_.empty() && out_.back() != '\n') out_ += '\n';
    return std::move(out_);
  }

 private:
  void flush_prefix() {
    if (!at_line_start_ && pending_space_) out_ += ' ';
    pending_space_ = false;
    if (at_line_start_) {
      out_.append(static_cast<std::size_t>(indent_) * 2, ' ');
      at_line_start_ = false;
    }
  }

  std::string out_;
  int indent_ = 0;
  bool started_ = false;
  bool at_line_start_ = true;
  bool pending_space_ = false;
  bool has_last_ = false;
  Token last_{};
};

// ---------------------------------------------------------------------------
// 各文法成分的排版
// ---------------------------------------------------------------------------

void emit_exp(Writer& w, const Node& exp);

void emit_factor(Writer& w, const Node& factor) {
  if (const Token* lparen = find_token(factor, K::LParen); lparen != nullptr) {
    const auto nodes = subnodes(factor);
    const Token* rparen = find_token(factor, K::RParen);
    w.text(*lparen);
    emit_exp(w, *nodes.at(0));
    if (rparen != nullptr) w.text(*rparen);
    return;
  }
  const Token& value = first_node_token(factor);
  w.text(value);
}

void emit_mul_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  const Token& oper = first_node_token(*nodes.at(0));
  w.op(oper);
  emit_factor(w, *nodes.at(1));
  emit_mul_tail(w, *nodes.at(2));
}

void emit_term(Writer& w, const Node& term) {
  const auto nodes = subnodes(term);
  emit_factor(w, *nodes.at(0));
  emit_mul_tail(w, *nodes.at(1));
}

void emit_add_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  const Token& oper = first_node_token(*nodes.at(0));
  w.op(oper);
  emit_term(w, *nodes.at(1));
  emit_add_tail(w, *nodes.at(2));
}

void emit_exp(Writer& w, const Node& exp) {
  const auto nodes = subnodes(exp);
  const Node& sign_opt = *nodes.at(0);
  for (const Node& child : sign_opt.children) {
    if (child.is_token) {
      w.text(child.tok);
      break;
    }
  }
  emit_term(w, *nodes.at(1));
  emit_add_tail(w, *nodes.at(2));
}

void emit_condition(Writer& w, const Node& cond) {
  const auto nodes = subnodes(cond);
  w.space();
  if (const Token* odd = find_token(cond, K::KwOdd); odd != nullptr) {
    w.word(*odd);
    w.space();
    emit_exp(w, *nodes.at(0));
    return;
  }
  const Token& relation = first_node_token(*nodes.at(1));
  emit_exp(w, *nodes.at(0));
  w.op(relation);
  emit_exp(w, *nodes.at(2));
}

void emit_actual_item(Writer& w, const Node& item) {
  const auto nodes = subnodes(item);
  emit_exp(w, *nodes.at(0));
}

void emit_actual_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Comma));
  w.space();
  emit_actual_item(w, *nodes.at(0));
  emit_actual_tail(w, *nodes.at(1));
}

void emit_actual_opt(Writer& w, const Node& opt) {
  if (opt.children.empty()) return;
  const auto nodes = subnodes(opt);
  w.text(token_or_empty(opt, K::LParen));
  emit_actual_item(w, *nodes.at(0));
  emit_actual_tail(w, *nodes.at(1));
  w.text(token_or_empty(opt, K::RParen));
}

void emit_read_item(Writer& w, const Node& item) {
  w.text(token_or_empty(item, K::Ident));
}

void emit_read_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Comma));
  w.space();
  emit_read_item(w, *nodes.at(0));
  emit_read_tail(w, *nodes.at(1));
}

void emit_write_item(Writer& w, const Node& item) {
  const auto nodes = subnodes(item);
  emit_exp(w, *nodes.at(0));
}

void emit_write_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Comma));
  w.space();
  emit_write_item(w, *nodes.at(0));
  emit_write_tail(w, *nodes.at(1));
}

void emit_formal_item(Writer& w, const Node& item) {
  w.text(token_or_empty(item, K::Ident));
}

void emit_formal_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Comma));
  w.space();
  emit_formal_item(w, *nodes.at(0));
  emit_formal_tail(w, *nodes.at(1));
}

void emit_formal_opt(Writer& w, const Node& opt) {
  if (opt.children.empty()) return;
  const auto nodes = subnodes(opt);
  emit_formal_item(w, *nodes.at(0));
  emit_formal_tail(w, *nodes.at(1));
}

void format_statement(Writer& w, const Node& statement, int indent);

void format_statement_tail(Writer& w, const Node& tail, int indent) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Semicolon));
  format_statement(w, *nodes.at(0), indent);
  format_statement_tail(w, *nodes.at(1), indent);
}

void format_body(Writer& w, const Node& body, int indent, bool inline_begin) {
  const auto nodes = subnodes(body);
  const Token& begin = token_or_empty(body, K::KwBegin);
  const Token& end = token_or_empty(body, K::KwEnd);
  if (inline_begin) {
    w.word(begin);
  } else {
    w.begin_line(indent, begin, true);
    w.word(begin);
  }
  format_statement(w, *nodes.at(0), indent + 1);
  format_statement_tail(w, *nodes.at(1), indent + 1);
  w.begin_line(indent, end, false);
  w.word(end);
}

void format_statement(Writer& w, const Node& statement, int indent) {
  const Token& leading = first_node_token(statement);
  switch (leading.kind) {
    case K::Ident: {
      const auto nodes = subnodes(statement);
      w.begin_line(indent, leading, true);
      w.word(leading);
      w.op(token_or_empty(statement, K::Assign));
      emit_exp(w, *nodes.at(0));
      break;
    }
    case K::KwIf: {
      const auto nodes = subnodes(statement);
      const Token& then_tok = token_or_empty(statement, K::KwThen);
      w.begin_line(indent, leading, true);
      w.word(leading);
      emit_condition(w, *nodes.at(0));
      w.word(then_tok);
      const Node& then_statement = *nodes.at(1);
      if (is_begin_statement(then_statement)) {
        const auto then_nodes = subnodes(then_statement);
        format_body(w, *then_nodes.at(0), indent, true);
      } else {
        format_statement(w, then_statement, indent + 1);
      }
      const Node& else_opt = *nodes.at(2);
      if (!else_opt.children.empty()) {
        const auto else_nodes = subnodes(else_opt);
        const Token& else_tok = token_or_empty(else_opt, K::KwElse);
        const Node& else_statement = *else_nodes.at(0);
        w.begin_line(indent, else_tok, false);
        w.word(else_tok);
        if (is_begin_statement(else_statement)) {
          const auto body_nodes = subnodes(else_statement);
          format_body(w, *body_nodes.at(0), indent, true);
        } else {
          format_statement(w, else_statement, indent + 1);
        }
      }
      break;
    }
    case K::KwWhile: {
      const auto nodes = subnodes(statement);
      const Token& do_tok = token_or_empty(statement, K::KwDo);
      w.begin_line(indent, leading, true);
      w.word(leading);
      emit_condition(w, *nodes.at(0));
      w.word(do_tok);
      const Node& loop_statement = *nodes.at(1);
      if (is_begin_statement(loop_statement)) {
        const auto loop_nodes = subnodes(loop_statement);
        format_body(w, *loop_nodes.at(0), indent, true);
      } else {
        format_statement(w, loop_statement, indent + 1);
      }
      break;
    }
    case K::KwCall: {
      const auto nodes = subnodes(statement);
      w.begin_line(indent, leading, true);
      w.word(leading);
      w.word(token_or_empty(statement, K::Ident));
      emit_actual_opt(w, *nodes.at(0));
      break;
    }
    case K::KwBegin: {
      const auto nodes = subnodes(statement);
      format_body(w, *nodes.at(0), indent, false);
      break;
    }
    case K::KwRead: {
      const auto nodes = subnodes(statement);
      w.begin_line(indent, leading, true);
      w.word(leading);
      w.text(token_or_empty(statement, K::LParen));
      emit_read_item(w, *nodes.at(0));
      emit_read_tail(w, *nodes.at(1));
      w.text(token_or_empty(statement, K::RParen));
      break;
    }
    case K::KwWrite: {
      const auto nodes = subnodes(statement);
      w.begin_line(indent, leading, true);
      w.word(leading);
      w.text(token_or_empty(statement, K::LParen));
      emit_write_item(w, *nodes.at(0));
      emit_write_tail(w, *nodes.at(1));
      w.text(token_or_empty(statement, K::RParen));
      break;
    }
    default:
      break;
  }
}

void format_const_item(Writer& w, const Node& item) {
  w.word(token_or_empty(item, K::Ident));
  w.op(token_or_empty(item, K::Assign));
  w.text(token_or_empty(item, K::Integer));
}

void format_const_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Comma));
  w.space();
  format_const_item(w, *nodes.at(0));
  format_const_tail(w, *nodes.at(1));
}

void format_var_item(Writer& w, const Node& item) {
  w.word(token_or_empty(item, K::Ident));
}

void format_var_tail(Writer& w, const Node& tail) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Comma));
  w.space();
  format_var_item(w, *nodes.at(0));
  format_var_tail(w, *nodes.at(1));
}

void format_const_opt(Writer& w, const Node& opt, int indent) {
  if (opt.children.empty()) return;
  const auto nodes = subnodes(opt);
  const Token& keyword = token_or_empty(opt, K::KwConst);
  w.begin_line(indent, keyword, true);
  w.word(keyword);
  format_const_item(w, *nodes.at(0));
  format_const_tail(w, *nodes.at(1));
}

void format_var_opt(Writer& w, const Node& opt, int indent) {
  if (opt.children.empty()) return;
  const auto nodes = subnodes(opt);
  const Token& keyword = token_or_empty(opt, K::KwVar);
  w.begin_line(indent, keyword, true);
  w.word(keyword);
  format_var_item(w, *nodes.at(0));
  format_var_tail(w, *nodes.at(1));
}

void format_block(Writer& w, const Node& block, int indent);

void format_proc_item(Writer& w, const Node& item, int indent) {
  const auto nodes = subnodes(item);
  const Token& keyword = token_or_empty(item, K::KwProcedure);
  w.begin_line(indent, keyword, true);
  w.word(keyword);
  w.word(token_or_empty(item, K::Ident));
  w.text(token_or_empty(item, K::LParen));
  emit_formal_opt(w, *nodes.at(0));
  w.text(token_or_empty(item, K::RParen));
  w.text(token_or_empty(item, K::Semicolon));
  format_block(w, *nodes.at(1), indent + 1);
}

void format_proc_tail(Writer& w, const Node& tail, int indent) {
  if (tail.children.empty()) return;
  const auto nodes = subnodes(tail);
  w.text(token_or_empty(tail, K::Semicolon));
  format_proc_item(w, *nodes.at(0), indent);
  format_proc_tail(w, *nodes.at(1), indent);
}

void format_proc_opt(Writer& w, const Node& opt, int indent) {
  if (opt.children.empty()) return;
  const auto nodes = subnodes(opt);
  format_proc_item(w, *nodes.at(0), indent);
  format_proc_tail(w, *nodes.at(1), indent);
}

void format_block(Writer& w, const Node& block, int indent) {
  const auto nodes = subnodes(block);
  format_const_opt(w, *nodes.at(0), indent);
  format_var_opt(w, *nodes.at(1), indent);
  format_proc_opt(w, *nodes.at(2), indent);
  format_body(w, *nodes.at(3), indent, false);
}

void format_program(Writer& w, const Node& program) {
  const auto nodes = subnodes(program);
  const Token& keyword = token_or_empty(program, K::KwProgram);
  w.begin_line(0, keyword, false);
  w.word(keyword);
  w.word(token_or_empty(program, K::Ident));
  w.text(token_or_empty(program, K::Semicolon));
  format_block(w, *nodes.at(0), 0);
}

void print_diag(const Diag& diag) {
  std::cerr << "source " << diag.range.begin.line << ':' << diag.range.begin.col << " error E"
            << diag.code << ' ' << diag.message << '\n';
}

bool read_file(const std::string& path, std::string& out) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return false;
  out.assign(std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{});
  return true;
}

bool write_file(const std::string& path, std::string_view content) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  if (!output) return false;
  output.write(content.data(), static_cast<std::streamsize>(content.size()));
  return static_cast<bool>(output);
}

}  // namespace

std::optional<std::string> format_pl0(std::string_view source, std::vector<Diag>& diags) {
  diags.clear();
  NameTable names;
  DiagCollector collector(diags);
  LexerStream stream(source, names, collector);
  TreeSink sink;
  parse::RecursiveDescentParser parser;
  parser.parse(stream, sink, collector);
  if (!diags.empty()) return std::nullopt;
  const Node* root = sink.root();
  if (root == nullptr || root->is_token || root->rule != N::Prog) return std::nullopt;
  Writer writer;
  format_program(writer, *root);
  return writer.finish();
}

int run_fmt_command(const std::vector<std::string>& args) {
  bool check = false;
  bool write = false;
  std::string file;
  for (const std::string& arg : args) {
    if (arg == "--check") {
      check = true;
    } else if (arg == "--write") {
      write = true;
    } else if (arg == "-h" || arg == "--help") {
      std::cout << "用法：pl0 fmt <文件> [--check] [--write]\n"
                << "  默认把格式化结果输出到标准输出（UTF-8 LF）；\n"
                << "  --check 只在输入已是规范格式时退出 0；--write 原地写回文件。\n";
      return 0;
    } else if (arg.starts_with("-")) {
      std::cerr << "pl0 fmt：未知选项 " << arg << "\n";
      return 2;
    } else if (!file.empty()) {
      std::cerr << "pl0 fmt：一次只能格式化一个文件\n";
      return 2;
    } else {
      file = arg;
    }
  }
  if (file.empty()) {
    std::cerr << "用法：pl0 fmt <文件> [--check] [--write]\n";
    return 2;
  }
  if (check && write) {
    std::cerr << "pl0 fmt：--check 与 --write 不能同时使用\n";
    return 2;
  }
  std::string source;
  if (!read_file(file, source)) {
    std::cerr << "pl0 fmt：打不开文件 " << file << "\n";
    return 1;
  }
  std::vector<Diag> diags;
  const auto formatted = format_pl0(source, diags);
  if (!formatted) {
    for (const Diag& diag : diags) print_diag(diag);
    if (diags.empty()) std::cerr << "pl0 fmt：无法解析输入\n";
    return 1;
  }
  if (check) return *formatted == source ? 0 : 1;
  if (write) {
    if (!write_file(file, *formatted)) {
      std::cerr << "pl0 fmt：无法写入文件 " << file << "\n";
      return 1;
    }
    return 0;
  }
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::cout.write(formatted->data(), static_cast<std::streamsize>(formatted->size()));
  return std::cout.good() ? 0 : 1;
}

}  // namespace pl0::format
