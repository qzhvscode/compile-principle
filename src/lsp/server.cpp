// src/lsp/server.cpp —— PL/0 语言服务器核心实现（JSON-RPC 2.0 over stdio）。
//
// 每份打开的文本文档按 URI 缓存最近一次 CompileResult 与 ExplainIndex：
//   didOpen / didChange：Advanced + record_events 重新编译，立即 publishDiagnostics；
//   hover / definition / references / rename / documentSymbol / foldingRange /
//   formatting / codeAction 均基于同一份编译结果或格式化器完成。

#include "server.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "convert.hpp"
#include "json.hpp"

#include "../explain/diag_catalog.hpp"
#include "../explain/query.hpp"
#include "../explain/syntax_tree.hpp"
#include "../format/fmt.hpp"
#include "../lex/lexer.hpp"
#include "../parse/recursive_descent.hpp"
#include "../parse/repair.hpp"
#include "../pipeline/explain.hpp"
#include "../pipeline/pipeline.hpp"
#include "pl0/diag.hpp"
#include "pl0/source.hpp"
#include "pl0/symbol.hpp"
#include "pl0/token.hpp"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace pl0::lsp {
namespace {

constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kInternalError = -32603;
constexpr int kServerNotInitialized = -32002;

Json position_json(Position position) {
  Json out = Json::object();
  out.set("line", Json::integer(position.line));
  out.set("character", Json::integer(position.character));
  return out;
}

Json range_json(Range range) {
  Json out = Json::object();
  out.set("start", position_json(range.start));
  out.set("end", position_json(range.end));
  return out;
}

Json location_json(const std::string& uri, SourceRange range, std::string_view source) {
  Json out = Json::object();
  out.set("uri", Json::string(uri));
  out.set("range", range_json(source_range_to_lsp(source, range)));
  return out;
}

int lsp_severity(Severity severity) {
  switch (severity) {
    case Severity::Error:
    case Severity::Fatal:
      return 1;
    case Severity::Warning:
      return 2;
    case Severity::Note:
      return 3;
  }
  return 1;
}

std::string_view sym_kind_name(SymKind kind) {
  switch (kind) {
    case SymKind::Const: return "Const";
    case SymKind::Var: return "Var";
    case SymKind::Param: return "Param";
    case SymKind::RefParam: return "RefParam";
    case SymKind::Proc: return "Proc";
    case SymKind::Func: return "Func";
    case SymKind::Array: return "Array";
  }
  return "?";
}

std::string diagnostic_message(const Diag& diag) {
  if (const auto entry = explain::explain_code(diag.code)) {
    const std::string title(entry->title);
    if (!title.empty() && diag.message.find(title) == std::string::npos) {
      return title + "：" + diag.message;
    }
  }
  return diag.message;
}

Json diagnostic_json(std::string_view source, const Diag& diag) {
  Json item = Json::object();
  item.set("range", range_json(source_range_to_lsp(source, diag.range)));
  item.set("severity", Json::integer(lsp_severity(diag.severity)));
  item.set("code", Json::string("E" + std::to_string(diag.code)));
  item.set("source", Json::string("pl0"));
  item.set("message", Json::string(diagnostic_message(diag)));
  return item;
}

bool parse_position_json(const Json* value, Position& out) {
  if (value == nullptr || !value->is_object()) return false;
  const Json* line = value->find("line");
  const Json* character = value->find("character");
  if (line == nullptr || character == nullptr || !line->is_number() || !character->is_number()) {
    return false;
  }
  const std::int64_t line_value = line->as_int(-1);
  const std::int64_t char_value = character->as_int(-1);
  if (line_value < 0 || char_value < 0) return false;
  out.line = static_cast<std::uint32_t>(line_value);
  out.character = static_cast<std::uint32_t>(char_value);
  return true;
}

bool parse_range_json(const Json* value, Range& out) {
  if (value == nullptr || !value->is_object()) return false;
  return parse_position_json(value->find("start"), out.start) &&
         parse_position_json(value->find("end"), out.end);
}

bool extract_uri(const Json& params, std::string& uri) {
  const Json* text_document = params.find("textDocument");
  if (text_document == nullptr || !text_document->is_object()) return false;
  const auto value = text_document->string_field("uri");
  if (!value) return false;
  uri = *value;
  return true;
}

bool extract_position(const Json& params, Position& position) {
  return parse_position_json(params.find("position"), position);
}

bool position_le(Position left, Position right) {
  return left.line < right.line ||
         (left.line == right.line && left.character <= right.character);
}

bool source_pos_le(SourcePos left, SourcePos right) {
  return left.line < right.line || (left.line == right.line && left.col <= right.col);
}

bool ranges_overlap(Range left, Range right) {
  return position_le(left.start, right.end) && position_le(right.start, left.end);
}

bool valid_identifier(std::string_view text) {
  if (text.empty()) return false;
  const auto is_alpha = [](char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
  };
  if (!is_alpha(text.front())) return false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    if (i == 0) continue;
    const bool digit = ch >= '0' && ch <= '9';
    if (!is_alpha(ch) && !digit) return false;
  }
  return true;
}

const explain::AstNode* child_with_kind(const explain::Ast& ast, const explain::AstNode& node,
                                        explain::AstKind kind) {
  for (const explain::SyntaxId child : node.children) {
    if (child < ast.size() && ast[child].kind == kind) return &ast[child];
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// 重命名捕获防护：在源码副本上套用编辑并重新编译，逐一比对名字绑定
// ---------------------------------------------------------------------------

struct RenameOffsetEdit {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::string replacement;
  std::uint32_t new_begin = 0;
};

bool apply_rename_edits(std::string_view source, std::vector<RenameOffsetEdit>& edits,
                        std::string& out) {
  std::sort(edits.begin(), edits.end(), [](const RenameOffsetEdit& left,
                                           const RenameOffsetEdit& right) {
    if (left.begin != right.begin) return left.begin < right.begin;
    return left.end < right.end;
  });
  out.clear();
  out.reserve(source.size());
  std::size_t cursor = 0;
  for (RenameOffsetEdit& edit : edits) {
    if (edit.begin > edit.end || edit.end > source.size() || edit.begin < cursor) return false;
    out.append(source.substr(cursor, edit.begin - cursor));
    edit.new_begin = static_cast<std::uint32_t>(out.size());
    out += edit.replacement;
    cursor = edit.end;
  }
  out.append(source.substr(cursor));
  return true;
}

std::uint32_t shifted_offset(std::uint32_t offset, const std::vector<RenameOffsetEdit>& edits) {
  std::int64_t shifted = static_cast<std::int64_t>(offset);
  for (const RenameOffsetEdit& edit : edits) {
    if (edit.end > offset) break;
    shifted += static_cast<std::int64_t>(edit.replacement.size()) -
               static_cast<std::int64_t>(edit.end - edit.begin);
  }
  return static_cast<std::uint32_t>(shifted);
}

std::pair<std::uint32_t, std::uint32_t> mapped_range(const SourceRange& range,
                                                     const std::vector<RenameOffsetEdit>& edits) {
  for (const RenameOffsetEdit& edit : edits) {
    if (edit.begin == range.begin.offset && edit.end == range.end.offset) {
      return {edit.new_begin, edit.new_begin + static_cast<std::uint32_t>(edit.replacement.size())};
    }
  }
  return {shifted_offset(range.begin.offset, edits), shifted_offset(range.end.offset, edits)};
}

using SiteKey = std::pair<std::uint32_t, std::uint32_t>;

std::map<SiteKey, SymId> binding_sites(const pipeline::CompileResult& result) {
  std::map<SiteKey, SymId> sites;
  for (const Symbol& symbol : result.symbols) {
    if (symbol.decl.end.offset > symbol.decl.begin.offset) {
      sites.try_emplace({symbol.decl.begin.offset, symbol.decl.end.offset}, symbol.id);
    }
  }
  for (const XrefEntry& entry : result.xref) {
    for (const Reference& reference : entry.references) {
      if (reference.range.end.offset > reference.range.begin.offset) {
        sites.try_emplace({reference.range.begin.offset, reference.range.end.offset}, entry.symbol);
      }
    }
  }
  return sites;
}

std::size_t error_diag_count(const std::vector<Diag>& diags) {
  std::size_t count = 0;
  for (const Diag& diag : diags) {
    if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) ++count;
  }
  return count;
}

}  // namespace

struct LspServer::Impl {
  struct Document {
    std::string uri;
    std::string text;
    pipeline::CompileResult result;
    std::unique_ptr<pipeline::ExplainIndex> explain;
  };

  Impl(std::istream& input, std::ostream& output) : input_(input), output_(output) {}

  int run() {
    while (!exit_requested_) {
      FrameRead frame = read_frame(input_);
      if (frame.status == FrameRead::Status::EndOfInput) break;
      if (frame.status == FrameRead::Status::Error) {
        send_error(Json::null(), kParseError, "Parse error: " + frame.message);
        continue;
      }
      std::string error;
      const auto message = parse_json(frame.payload, &error);
      if (!message) {
        send_error(Json::null(), kParseError, "Parse error: " + error);
        continue;
      }
      const Json* id_value = message->is_object() ? message->find("id") : nullptr;
      const bool has_id = id_value != nullptr;
      const Json response_id = has_id ? *id_value : Json::null();
      try {
        handle_message(*message);
      } catch (const std::exception& failure) {
        if (has_id) send_error(response_id, kInternalError, std::string("Internal error: ") + failure.what());
      } catch (...) {
        if (has_id) send_error(response_id, kInternalError, "Internal error");
      }
    }
    return exit_code_;
  }

 private:
  // ------------------------------------------------------------------
  // JSON-RPC 输出
  // ------------------------------------------------------------------

  void write_message(const Json& message) { write_frame(output_, message); }

  void send_response(const Json& id, Json result) {
    Json message = Json::object();
    message.set("jsonrpc", Json::string("2.0"));
    message.set("id", id);
    message.set("result", std::move(result));
    write_message(message);
  }

  void send_error(const Json& id, int code, const std::string& text) {
    Json error = Json::object();
    error.set("code", Json::integer(code));
    error.set("message", Json::string(text));
    Json message = Json::object();
    message.set("jsonrpc", Json::string("2.0"));
    message.set("id", id);
    message.set("error", std::move(error));
    write_message(message);
  }

  void notify(std::string_view method, Json params) {
    Json message = Json::object();
    message.set("jsonrpc", Json::string("2.0"));
    message.set("method", Json::string(std::string(method)));
    message.set("params", std::move(params));
    write_message(message);
  }

  // ------------------------------------------------------------------
  // 文档与编译缓存
  // ------------------------------------------------------------------

  Document* find_document(std::string_view uri) {
    const auto it = documents_.find(uri);
    return it == documents_.end() ? nullptr : it->second.get();
  }

  void recompile(Document& document) {
    document.explain.reset();
    try {
      parse::RecursiveDescentParser parser;
      pipeline::CompileOptions options;
      options.profile = Profile::Advanced;
      options.record_events = true;
      options.file = 0;
      document.result = pipeline::compile_source(document.text, parser, options);
    } catch (const std::exception&) {
      document.result = pipeline::CompileResult{};
      document.result.profile = Profile::Advanced;
    }
    try {
      document.explain = std::make_unique<pipeline::ExplainIndex>(document.result);
    } catch (const std::exception&) {
      document.explain.reset();
    }
  }

  void publish_diagnostics(const Document& document) {
    Json params = Json::object();
    params.set("uri", Json::string(document.uri));
    Json diagnostics = Json::array();
    for (const Diag& diag : document.result.diags) {
      diagnostics.push(diagnostic_json(document.text, diag));
    }
    params.set("diagnostics", std::move(diagnostics));
    notify("textDocument/publishDiagnostics", std::move(params));
  }

  void publish_empty_diagnostics(const std::string& uri) {
    Json params = Json::object();
    params.set("uri", Json::string(uri));
    params.set("diagnostics", Json::array());
    notify("textDocument/publishDiagnostics", std::move(params));
  }

  explain::ExplainReport explain_at_position(const Document& document, Position position) {
    const auto source = lsp_to_source(document.text, position);
    if (!source || !document.explain) return {};
    return document.explain->explain_at(source->line, source->col);
  }

  // ------------------------------------------------------------------
  // 生命周期与同步
  // ------------------------------------------------------------------

  void handle_initialize(const Json& id) {
    Json capabilities = Json::object();
    capabilities.set("textDocumentSync", Json::integer(1));
    capabilities.set("hoverProvider", Json::boolean(true));
    capabilities.set("definitionProvider", Json::boolean(true));
    capabilities.set("referencesProvider", Json::boolean(true));
    Json rename = Json::object();
    rename.set("prepareProvider", Json::boolean(true));
    capabilities.set("renameProvider", std::move(rename));
    capabilities.set("documentSymbolProvider", Json::boolean(true));
    capabilities.set("foldingRangeProvider", Json::boolean(true));
    capabilities.set("documentFormattingProvider", Json::boolean(true));
    capabilities.set("codeActionProvider", Json::boolean(true));
    Json result = Json::object();
    result.set("capabilities", std::move(capabilities));
    Json info = Json::object();
    info.set("name", Json::string("pl0-lsp"));
    result.set("serverInfo", std::move(info));
    send_response(id, std::move(result));
  }

  void handle_did_open(const Json& params) {
    const Json* text_document = params.find("textDocument");
    if (text_document == nullptr || !text_document->is_object()) return;
    const auto uri = text_document->string_field("uri");
    const auto text = text_document->string_field("text");
    if (!uri || !text) return;
    auto document = std::make_unique<Document>();
    document->uri = *uri;
    document->text = *text;
    recompile(*document);
    Document* pointer = document.get();
    documents_.insert_or_assign(*uri, std::move(document));
    publish_diagnostics(*pointer);
  }

  void handle_did_change(const Json& params) {
    std::string uri;
    if (!extract_uri(params, uri)) return;
    Document* document = find_document(uri);
    if (document == nullptr) return;
    const Json* changes = params.find("contentChanges");
    if (changes == nullptr || !changes->is_array()) return;
    std::optional<std::string> new_text;
    for (const Json& change : changes->items()) {
      if (!change.is_object()) continue;
      const auto text = change.string_field("text");
      if (text) new_text = text;
    }
    if (!new_text) return;
    document->text = std::move(*new_text);
    recompile(*document);
    publish_diagnostics(*document);
  }

  void handle_did_close(const Json& params) {
    std::string uri;
    if (!extract_uri(params, uri)) return;
    documents_.erase(uri);
    publish_empty_diagnostics(uri);
  }

  // ------------------------------------------------------------------
  // hover / definition / references
  // ------------------------------------------------------------------

  std::string hover_markdown(const explain::ExplainReport& report) const {
    std::string out;
    if (report.symbol) {
      const explain::SymbolFact& symbol = *report.symbol;
      out += "### " + symbol.name + "\n\n";
      out += "- 种类：" + std::string(sym_kind_name(symbol.kind)) + "\n";
      out += "- 层次：" + std::to_string(symbol.level) + "\n";
      if (symbol.offset) out += "- 偏移：" + std::to_string(*symbol.offset) + "\n";
      if (symbol.value) out += "- 值：" + std::to_string(*symbol.value) + "\n";
      out += "- 声明：第 " + std::to_string(symbol.decl.begin.line) + " 行第 " +
             std::to_string(symbol.decl.begin.col) + " 列\n";
    }
    if (report.reference) {
      if (out.empty()) out = "### PL/0\n\n";
      out += "- 本次引用：" + report.reference->use + "（层差 " +
             std::to_string(report.reference->level_diff) + "）\n";
    }
    std::vector<const explain::QuadFact*> quads;
    for (const explain::QuadFact& quad : report.quads) {
      if (quad.relation == "direct") quads.push_back(&quad);
      if (quads.size() >= 5) break;
    }
    if (quads.empty()) {
      for (const explain::QuadFact& quad : report.quads) {
        quads.push_back(&quad);
        if (quads.size() >= 5) break;
      }
    }
    if (!quads.empty()) {
      out += "\n#### 直接相关四元式（前 5 条）\n";
      for (const explain::QuadFact* quad : quads) {
        out += "- s" + std::to_string(quad->proc) + " #" + std::to_string(quad->index) + " " +
               quad->text + "\n";
      }
    }
    if (!report.diags.empty()) {
      out += "\n#### 诊断\n";
      for (const Diag& diag : report.diags) {
        const auto entry = explain::explain_code(diag.code);
        out += "- **E" + std::to_string(diag.code);
        if (entry && !entry->title.empty()) out += " " + std::string(entry->title);
        out += "**：" + diag.message + "\n";
        if (entry) {
          out += "  - 百科：" + std::string(entry->hint) + "\n";
          out += "  - 示例：`" + std::string(entry->example) + "`\n";
        }
      }
    }
    return out;
  }

  void handle_hover(const Json& id, const Json& params) {
    std::string uri;
    Position position;
    if (!extract_uri(params, uri) || !extract_position(params, position)) {
      send_error(id, kInvalidParams, "hover 参数缺少 textDocument.uri 或 position");
      return;
    }
    Document* document = find_document(uri);
    if (document == nullptr) {
      send_response(id, Json::null());
      return;
    }
    const explain::ExplainReport report = explain_at_position(*document, position);
    const std::string markdown = hover_markdown(report);
    if (markdown.empty()) {
      send_response(id, Json::null());
      return;
    }
    Json contents = Json::object();
    contents.set("kind", Json::string("markdown"));
    contents.set("value", Json::string(markdown));
    Json result = Json::object();
    result.set("contents", std::move(contents));
    send_response(id, std::move(result));
  }

  void handle_definition(const Json& id, const Json& params) {
    std::string uri;
    Position position;
    if (!extract_uri(params, uri) || !extract_position(params, position)) {
      send_error(id, kInvalidParams, "definition 参数缺少 textDocument.uri 或 position");
      return;
    }
    Document* document = find_document(uri);
    if (document == nullptr) {
      send_response(id, Json::null());
      return;
    }
    const explain::ExplainReport report = explain_at_position(*document, position);
    if (!report.symbol) {
      send_response(id, Json::null());
      return;
    }
    send_response(id, location_json(uri, report.symbol->decl, document->text));
  }

  void handle_references(const Json& id, const Json& params) {
    std::string uri;
    Position position;
    if (!extract_uri(params, uri) || !extract_position(params, position)) {
      send_error(id, kInvalidParams, "references 参数缺少 textDocument.uri 或 position");
      return;
    }
    Document* document = find_document(uri);
    if (document == nullptr) {
      send_response(id, Json::array());
      return;
    }
    bool include_declaration = true;
    if (const Json* context = params.find("context"); context != nullptr && context->is_object()) {
      include_declaration = context->bool_field("includeDeclaration", true);
    }
    const explain::ExplainReport report = explain_at_position(*document, position);
    Json locations = Json::array();
    if (report.symbol) {
      const SymId symbol_id = report.symbol->id;
      const XrefEntry* entry = nullptr;
      for (const XrefEntry& item : document->result.xref) {
        if (item.symbol == symbol_id) {
          entry = &item;
          break;
        }
      }
      if (entry != nullptr) {
        if (include_declaration) {
          locations.push(location_json(uri, entry->decl, document->text));
        }
        for (const Reference& reference : entry->references) {
          locations.push(location_json(uri, reference.range, document->text));
        }
      } else if (include_declaration) {
        locations.push(location_json(uri, report.symbol->decl, document->text));
      }
    }
    send_response(id, std::move(locations));
  }

  // ------------------------------------------------------------------
  // prepareRename / rename
  // ------------------------------------------------------------------

  std::optional<SourceRange> token_range_at(const Document& document, const explain::ExplainReport& report,
                                           Position position) const {
    if (report.token && *report.token < document.result.tokens.size()) {
      return document.result.tokens[*report.token].range;
    }
    const auto source = lsp_to_source(document.text, position);
    if (!source) return std::nullopt;
    for (const Token& token : document.result.tokens) {
      if (token.kind == TokenKind::Eof) continue;
      if (source_pos_le(token.range.begin, *source) && !source_pos_le(token.range.end, *source)) {
        return token.range;
      }
    }
    return std::nullopt;
  }

  void handle_prepare_rename(const Json& id, const Json& params) {
    std::string uri;
    Position position;
    if (!extract_uri(params, uri) || !extract_position(params, position)) {
      send_error(id, kInvalidParams, "prepareRename 参数缺少 textDocument.uri 或 position");
      return;
    }
    Document* document = find_document(uri);
    if (document == nullptr) {
      send_response(id, Json::null());
      return;
    }
    const explain::ExplainReport report = explain_at_position(*document, position);
    if (!report.symbol) {
      send_response(id, Json::null());
      return;
    }
    const auto range = token_range_at(*document, report, position);
    if (!range) {
      send_response(id, Json::null());
      return;
    }
    Json result = Json::object();
    result.set("range", range_json(source_range_to_lsp(document->text, *range)));
    result.set("placeholder", Json::string(report.symbol->name));
    send_response(id, std::move(result));
  }

  bool rename_preserves_bindings(const Document& document, std::string_view renamed_source,
                                 const std::vector<RenameOffsetEdit>& edits) const {
    pipeline::CompileResult recompiled;
    try {
      parse::RecursiveDescentParser parser;
      pipeline::CompileOptions options;
      options.profile = Profile::Advanced;
      options.file = 0;
      recompiled = pipeline::compile_source(renamed_source, parser, options);
    } catch (const std::exception&) {
      return false;
    }
    if (error_diag_count(recompiled.diags) > error_diag_count(document.result.diags)) {
      return false;
    }
    const std::map<SiteKey, SymId> old_sites = binding_sites(document.result);
    const std::map<SiteKey, SymId> new_sites = binding_sites(recompiled);
    std::map<SiteKey, SymId> new_decl_sites;
    for (const Symbol& symbol : recompiled.symbols) {
      if (symbol.decl.end.offset > symbol.decl.begin.offset) {
        new_decl_sites.try_emplace({symbol.decl.begin.offset, symbol.decl.end.offset}, symbol.id);
      }
    }
    std::map<SymId, SymId> symbol_map;
    for (const Symbol& symbol : document.result.symbols) {
      if (symbol.decl.end.offset <= symbol.decl.begin.offset) continue;
      const auto mapped = mapped_range(symbol.decl, edits);
      const auto found = new_decl_sites.find({mapped.first, mapped.second});
      if (found == new_decl_sites.end()) return false;
      symbol_map.emplace(symbol.id, found->second);
    }
    for (const Token& token : document.result.tokens) {
      if (token.kind != TokenKind::Ident) continue;
      const SiteKey old_key{token.range.begin.offset, token.range.end.offset};
      const auto old_found = old_sites.find(old_key);
      const auto mapped = mapped_range(token.range, edits);
      const auto new_found = new_sites.find({mapped.first, mapped.second});
      const bool had_binding = old_found != old_sites.end();
      const bool has_binding = new_found != new_sites.end();
      if (!had_binding) {
        if (has_binding) return false;
        continue;
      }
      if (!has_binding) return false;
      const auto expected = symbol_map.find(old_found->second);
      if (expected == symbol_map.end()) return false;
      if (new_found->second != expected->second) return false;
    }
    return true;
  }

  void handle_rename(const Json& id, const Json& params) {
    std::string uri;
    Position position;
    if (!extract_uri(params, uri) || !extract_position(params, position)) {
      send_error(id, kInvalidParams, "rename 参数缺少 textDocument.uri 或 position");
      return;
    }
    const auto new_name = params.string_field("newName");
    if (!new_name) {
      send_error(id, kInvalidParams, "rename 参数缺少 newName");
      return;
    }
    if (!valid_identifier(*new_name)) {
      send_error(id, kInvalidParams, "新名称不是合法的 PL/0 标识符");
      return;
    }
    if (keyword_kind(*new_name).has_value()) {
      send_error(id, kInvalidParams, "新名称不能是 PL/0 关键字");
      return;
    }
    Document* document = find_document(uri);
    if (document == nullptr) {
      send_error(id, kInvalidParams, "文档尚未打开：" + uri);
      return;
    }
    const explain::ExplainReport report = explain_at_position(*document, position);
    if (!report.symbol) {
      send_error(id, kInvalidParams, "当前位置没有可重命名的符号");
      return;
    }
    const Symbol* target = nullptr;
    for (const Symbol& symbol : document->result.symbols) {
      if (symbol.id == report.symbol->id) {
        target = &symbol;
        break;
      }
    }
    if (target == nullptr) {
      send_error(id, kInvalidParams, "找不到待重命名符号");
      return;
    }
    for (const Symbol& symbol : document->result.symbols) {
      if (symbol.id != target->id && symbol.scope == target->scope && symbol.name == *new_name) {
        send_error(id, kInvalidParams, "同作用域已存在同名符号：" + *new_name);
        return;
      }
    }
    std::vector<RenameOffsetEdit> offset_edits;
    const auto add_edit = [&](const SourceRange& range) {
      if (range.end.offset <= range.begin.offset) return;
      for (const RenameOffsetEdit& existing : offset_edits) {
        if (existing.begin == range.begin.offset && existing.end == range.end.offset) return;
      }
      RenameOffsetEdit edit;
      edit.begin = range.begin.offset;
      edit.end = range.end.offset;
      edit.replacement = *new_name;
      offset_edits.push_back(std::move(edit));
    };
    add_edit(target->decl);
    for (const XrefEntry& entry : document->result.xref) {
      if (entry.symbol != target->id) continue;
      for (const Reference& reference : entry.references) add_edit(reference.range);
    }
    std::string renamed_source;
    if (!apply_rename_edits(document->text, offset_edits, renamed_source)) {
      send_error(id, kInvalidParams, "重命名范围无效或互相重叠，已拒绝");
      return;
    }
    if (!rename_preserves_bindings(*document, renamed_source, offset_edits)) {
      send_error(id, kInvalidParams, "重命名会改变名字绑定，已拒绝");
      return;
    }
    Json edits = Json::array();
    for (const RenameOffsetEdit& edit : offset_edits) {
      edits.push(text_edit_offsets(*document, edit.begin, edit.end, edit.replacement));
    }
    Json changes = Json::object();
    changes.set(uri, std::move(edits));
    Json workspace_edit = Json::object();
    workspace_edit.set("changes", std::move(changes));
    send_response(id, std::move(workspace_edit));
  }

  // ------------------------------------------------------------------
  // documentSymbol / foldingRange
  // ------------------------------------------------------------------

  Json symbol_node(const explain::Ast& ast, const Document& document, const explain::AstNode& node) {
    const explain::AstNode* name_node = nullptr;
    for (const explain::SyntaxId child : node.children) {
      if (child < ast.size() && ast[child].kind == explain::AstKind::Name) {
        name_node = &ast[child];
        break;
      }
    }
    const SourceRange range = node.range;
    const SourceRange selection = name_node != nullptr ? name_node->range : node.range;
    Json out = Json::object();
    out.set("name", Json::string(name_node != nullptr ? name_node->text : std::string()));
    std::string detail;
    int kind = 13;
    if (node.kind == explain::AstKind::Const) {
      detail = "const";
      kind = 14;
      if (const auto* number = child_with_kind(ast, node, explain::AstKind::Number)) {
        detail = "= " + number->text;
      }
    } else if (node.kind == explain::AstKind::Var) {
      detail = "var";
      kind = 13;
    } else if (node.kind == explain::AstKind::Proc) {
      detail = "procedure";
      kind = 12;
    }
    out.set("detail", Json::string(detail));
    out.set("kind", Json::integer(kind));
    out.set("range", range_json(source_range_to_lsp(document.text, range)));
    out.set("selectionRange", range_json(source_range_to_lsp(document.text, selection)));
    Json children = Json::array();
    if (node.kind == explain::AstKind::Proc) {
      if (const auto* block = child_with_kind(ast, node, explain::AstKind::Block)) {
        for (const explain::SyntaxId child : block->children) {
          if (child >= ast.size()) continue;
          const explain::AstNode& nested = ast[child];
          if (nested.kind == explain::AstKind::Const || nested.kind == explain::AstKind::Var ||
              nested.kind == explain::AstKind::Proc) {
            children.push(symbol_node(ast, document, nested));
          }
        }
      }
    }
    out.set("children", std::move(children));
    return out;
  }

  void handle_document_symbol(const Json& id, const Json& params) {
    std::string uri;
    if (!extract_uri(params, uri)) {
      send_error(id, kInvalidParams, "documentSymbol 参数缺少 textDocument.uri");
      return;
    }
    Document* document = find_document(uri);
    if (document == nullptr || !document->explain) {
      send_response(id, Json::array());
      return;
    }
    const explain::ParseTree& tree = document->explain->tree();
    if (tree.empty()) {
      send_response(id, Json::array());
      return;
    }
    std::vector<explain::NameBinding> bindings;
    for (const Symbol& symbol : document->result.symbols) {
      if (!symbol.name.empty()) bindings.push_back({symbol.decl, symbol.id});
    }
    for (const XrefEntry& entry : document->result.xref) {
      for (const Reference& reference : entry.references) {
        bindings.push_back({reference.range, entry.symbol});
      }
    }
    const explain::Ast ast = explain::build_ast(tree, bindings);
    Json result = Json::array();
    for (const explain::AstNode& node : ast) {
      if (node.parent.has_value() || node.kind != explain::AstKind::Program) continue;
      const explain::AstNode* name_node = child_with_kind(ast, node, explain::AstKind::Name);
      Json program = Json::object();
      program.set("name", Json::string(name_node != nullptr ? name_node->text : std::string("program")));
      program.set("detail", Json::string("program"));
      program.set("kind", Json::integer(2));
      program.set("range", range_json(source_range_to_lsp(document->text, node.range)));
      const SourceRange selection = name_node != nullptr ? name_node->range : node.range;
      program.set("selectionRange", range_json(source_range_to_lsp(document->text, selection)));
      Json children = Json::array();
      if (const auto* block = child_with_kind(ast, node, explain::AstKind::Block)) {
        for (const explain::SyntaxId child : block->children) {
          if (child >= ast.size()) continue;
          const explain::AstNode& nested = ast[child];
          if (nested.kind == explain::AstKind::Const || nested.kind == explain::AstKind::Var ||
              nested.kind == explain::AstKind::Proc) {
            children.push(symbol_node(ast, *document, nested));
          }
        }
      }
      program.set("children", std::move(children));
      result.push(std::move(program));
      break;
    }
    send_response(id, std::move(result));
  }

  void handle_folding_range(const Json& id, const Json& params) {
    std::string uri;
    if (!extract_uri(params, uri)) {
      send_error(id, kInvalidParams, "foldingRange 参数缺少 textDocument.uri");
      return;
    }
    Document* document = find_document(uri);
    Json result = Json::array();
    if (document != nullptr && document->explain) {
      for (const explain::ParseNode& node : document->explain->tree()) {
        if (node.kind != explain::ParseKind::Rule) continue;
        if (node.rule != NontermId::Body && node.rule != NontermId::ProcItem) continue;
        if (node.range.end.line <= node.range.begin.line) continue;
        Json range = Json::object();
        range.set("startLine", Json::integer(static_cast<std::int64_t>(node.range.begin.line) - 1));
        range.set("endLine", Json::integer(static_cast<std::int64_t>(node.range.end.line) - 1));
        result.push(std::move(range));
      }
    }
    send_response(id, std::move(result));
  }

  // ------------------------------------------------------------------
  // formatting / codeAction
  // ------------------------------------------------------------------

  void handle_formatting(const Json& id, const Json& params) {
    std::string uri;
    if (!extract_uri(params, uri)) {
      send_error(id, kInvalidParams, "formatting 参数缺少 textDocument.uri");
      return;
    }
    Document* document = find_document(uri);
    Json result = Json::array();
    if (document != nullptr) {
      std::vector<Diag> diags;
      const auto formatted = format::format_pl0(document->text, diags);
      if (formatted) {
        Range full;
        full.start = Position{0, 0};
        full.end = document_end(document->text);
        Json edit = Json::object();
        edit.set("range", range_json(full));
        edit.set("newText", Json::string(*formatted));
        result.push(std::move(edit));
      }
    }
    send_response(id, std::move(result));
  }

  Json text_edit_json(const Document& document, SourceRange range, std::string new_text) const {
    Json edit = Json::object();
    edit.set("range", range_json(source_range_to_lsp(document.text, range)));
    edit.set("newText", Json::string(std::move(new_text)));
    return edit;
  }

  Json text_edit_offsets(const Document& document, std::uint32_t begin, std::uint32_t end,
                         std::string new_text) const {
    Range range;
    range.start = offset_to_lsp(document.text, begin);
    range.end = offset_to_lsp(document.text, end);
    Json edit = Json::object();
    edit.set("range", range_json(range));
    edit.set("newText", Json::string(std::move(new_text)));
    return edit;
  }

  void handle_code_action(const Json& id, const Json& params) {
    std::string uri;
    Range requested;
    if (!extract_uri(params, uri) || !parse_range_json(params.find("range"), requested)) {
      send_error(id, kInvalidParams, "codeAction 参数缺少 textDocument.uri 或 range");
      return;
    }
    Document* document = find_document(uri);
    Json actions = Json::array();
    if (document == nullptr) {
      send_response(id, std::move(actions));
      return;
    }
    std::vector<const Diag*> matched;
    for (const Diag& diag : document->result.diags) {
      const Range diag_range = source_range_to_lsp(document->text, diag.range);
      if (ranges_overlap(diag_range, requested)) matched.push_back(&diag);
    }
    if (matched.empty()) {
      send_response(id, std::move(actions));
      return;
    }
    Json diagnostics = Json::array();
    for (const Diag* diag : matched) diagnostics.push(diagnostic_json(document->text, *diag));

    for (const Diag* diag : matched) {
      for (const FixIt& fix : diag->fixes) {
        Json action = Json::object();
        action.set("title", Json::string(fix.replacement.empty() ? "删除该片段"
                                                                 : "替换为 " + fix.replacement));
        action.set("kind", Json::string("quickfix"));
        Json action_diags = Json::array();
        action_diags.push(diagnostic_json(document->text, *diag));
        action.set("diagnostics", std::move(action_diags));
        Json edit = Json::object();
        Json changes = Json::object();
        Json edits = Json::array();
        edits.push(text_edit_json(*document, fix.range, fix.replacement));
        changes.set(uri, std::move(edits));
        edit.set("changes", std::move(changes));
        action.set("edit", std::move(edit));
        actions.push(std::move(action));
      }
    }

    const auto suggestions = parse::suggest_repairs(document->text);
    for (const parse::RepairSuggestion& suggestion : suggestions) {
      if (suggestion.edits.empty()) continue;
      Json action = Json::object();
      action.set("title", Json::string(suggestion.summary));
      action.set("kind", Json::string("quickfix"));
      action.set("diagnostics", diagnostics);
      Json edits = Json::array();
      for (const parse::RepairEdit& edit : suggestion.edits) {
        edits.push(text_edit_offsets(*document, edit.begin, edit.end, edit.text));
      }
      Json changes = Json::object();
      changes.set(uri, std::move(edits));
      Json workspace_edit = Json::object();
      workspace_edit.set("changes", std::move(changes));
      action.set("edit", std::move(workspace_edit));
      if (suggestion.remaining_errors == 0 && suggestion.cost <= 1) {
        action.set("isPreferred", Json::boolean(true));
      }
      actions.push(std::move(action));
    }
    send_response(id, std::move(actions));
  }

  // ------------------------------------------------------------------
  // 消息分派
  // ------------------------------------------------------------------

  void handle_message(const Json& message) {
    if (!message.is_object()) {
      send_error(Json::null(), kInvalidRequest, "Invalid Request");
      return;
    }
    // N1：method 非法时也尽量原样回传可读出的 id（整数/字符串均可）。
    const Json* id_value = message.find("id");
    const bool has_id = id_value != nullptr;
    const Json id = has_id ? *id_value : Json::null();
    const Json* method_value = message.find("method");
    if (method_value == nullptr) return;  // 客户端对服务端请求的响应：当前未发请求，忽略
    if (!method_value->is_string()) {
      send_error(id, kInvalidRequest, "Invalid Request: method must be a string");
      return;
    }
    const std::string method = method_value->as_string();
    const Json* params_value = message.find("params");
    const Json params = params_value != nullptr ? *params_value : Json::object();

    if (method == "exit") {
      exit_requested_ = true;
      exit_code_ = shutdown_received_ ? 0 : 1;
      return;
    }
    if (!has_id) {
      // 生命周期外的通知静默忽略（exit 已在上面处理）。
      if (!initialized_ || shutdown_received_) return;
      if (method == "$/cancelRequest" || method == "initialized") return;
      if (method == "textDocument/didOpen") handle_did_open(params);
      else if (method == "textDocument/didChange") handle_did_change(params);
      else if (method == "textDocument/didClose") handle_did_close(params);
      else if (method == "textDocument/didSave") {
        std::string uri;
        if (extract_uri(params, uri)) {
          if (Document* document = find_document(uri); document != nullptr) {
            const auto text = params.string_field("text");
            if (text) {
              document->text = *text;
              recompile(*document);
              publish_diagnostics(*document);
            }
          }
        }
      }
      return;
    }
    if (shutdown_received_) {
      send_error(id, kInvalidRequest, "Invalid Request: server is shutting down");
      return;
    }
    if (method == "initialize") {
      if (initialized_) {
        send_error(id, kInvalidRequest, "Invalid Request: already initialized");
        return;
      }
      initialized_ = true;
      handle_initialize(id);
      return;
    }
    if (!initialized_) {
      send_error(id, kServerNotInitialized, "Server not initialized");
      return;
    }
    if (method == "$/cancelRequest" || method == "initialized") return;
    if (method == "shutdown") {
      shutdown_received_ = true;
      send_response(id, Json::null());
      return;
    }
    if (method == "textDocument/hover") {
      handle_hover(id, params);
    } else if (method == "textDocument/definition") {
      handle_definition(id, params);
    } else if (method == "textDocument/references") {
      handle_references(id, params);
    } else if (method == "textDocument/prepareRename") {
      handle_prepare_rename(id, params);
    } else if (method == "textDocument/rename") {
      handle_rename(id, params);
    } else if (method == "textDocument/documentSymbol") {
      handle_document_symbol(id, params);
    } else if (method == "textDocument/foldingRange") {
      handle_folding_range(id, params);
    } else if (method == "textDocument/formatting") {
      handle_formatting(id, params);
    } else if (method == "textDocument/codeAction") {
      handle_code_action(id, params);
    } else {
      send_error(id, kMethodNotFound, "Method not found: " + method);
    }
  }

  std::istream& input_;
  std::ostream& output_;
  std::map<std::string, std::unique_ptr<Document>, std::less<>> documents_;
  bool initialized_ = false;
  bool shutdown_received_ = false;
  bool exit_requested_ = false;
  int exit_code_ = 0;
};

LspServer::LspServer(std::istream& input, std::ostream& output)
    : impl_(std::make_unique<Impl>(input, output)) {}

LspServer::~LspServer() = default;

int LspServer::run() { return impl_->run(); }

int run_lsp_command(const std::vector<std::string>& args) {
  for (const std::string& arg : args) {
    if (arg == "-h" || arg == "--help") {
      std::cout << "用法：pl0 lsp\n"
                << "  通过标准输入/输出提供 JSON-RPC 2.0 语言服务器（LSP）。\n";
      return 0;
    }
    std::cerr << "pl0 lsp：未知参数 " << arg << "\n";
    return 2;
  }
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  LspServer server(std::cin, std::cout);
  return server.run();
}

}  // namespace pl0::lsp
