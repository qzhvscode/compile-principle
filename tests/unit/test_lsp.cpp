// tests/unit/test_lsp.cpp —— PL/0 语言服务器（src/lsp）进程内单元测试。
//
// 覆盖：JSON 编解码与帧读写、UTF-8/UTF-16 位置换算（含中文与代理对）、
// initialize/shutdown/exit、文档同步与诊断推送、hover/definition/references/
// prepareRename/rename/documentSymbol/foldingRange/formatting/codeAction，
// 以及畸形帧、非法 JSON、未知方法等异常路径。

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/lsp/convert.hpp"
#include "../../src/lsp/json.hpp"
#include "../../src/lsp/server.hpp"
#include "check.hpp"

namespace {

using namespace pl0;

std::filesystem::path repo_root() {
  const auto relative = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  std::error_code ec;
  const auto absolute = std::filesystem::absolute(relative, ec);
  if (ec) {
    CHECK(false);
    return relative;
  }
  return absolute;
}

std::string read_text(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::ostringstream out;
  out << input.rdbuf();
  return out.str();
}

lsp::Json make_message(std::optional<int> id, std::string_view method, lsp::Json params) {
  lsp::Json message = lsp::Json::object();
  message.set("jsonrpc", lsp::Json::string("2.0"));
  if (id) message.set("id", lsp::Json::integer(*id));
  message.set("method", lsp::Json::string(std::string(method)));
  message.set("params", std::move(params));
  return message;
}

void append_message(std::string& input, const lsp::Json& message) {
  std::ostringstream out;
  lsp::write_frame(out, message);
  input += out.str();
}

lsp::Json text_document_params(std::string_view uri) {
  lsp::Json params = lsp::Json::object();
  lsp::Json text_document = lsp::Json::object();
  text_document.set("uri", lsp::Json::string(std::string(uri)));
  params.set("textDocument", std::move(text_document));
  return params;
}

lsp::Json position_params(std::string_view uri, int line, int character) {
  lsp::Json params = text_document_params(uri);
  lsp::Json position = lsp::Json::object();
  position.set("line", lsp::Json::integer(line));
  position.set("character", lsp::Json::integer(character));
  params.set("position", std::move(position));
  return params;
}

std::vector<lsp::Json> parse_output(const std::string& output) {
  std::istringstream input(output);
  std::vector<lsp::Json> messages;
  while (true) {
    lsp::FrameRead frame = lsp::read_frame(input);
    if (frame.status != lsp::FrameRead::Status::Ok) break;
    auto parsed = lsp::parse_json(frame.payload);
    CHECK(parsed.has_value());
    if (parsed) messages.push_back(std::move(*parsed));
  }
  return messages;
}

const lsp::Json* find_response(const std::vector<lsp::Json>& messages, int id) {
  for (const lsp::Json& message : messages) {
    if (message.find("method") != nullptr) continue;
    const lsp::Json* value = message.find("id");
    if (value != nullptr && value->is_number() && value->as_int(-1) == id) return &message;
  }
  return nullptr;
}

std::vector<const lsp::Json*> notifications(const std::vector<lsp::Json>& messages,
                                            std::string_view method) {
  std::vector<const lsp::Json*> out;
  for (const lsp::Json& message : messages) {
    const auto value = message.string_field("method");
    if (value && *value == method) out.push_back(&message);
  }
  return out;
}

bool same_position(lsp::Position left, lsp::Position right) {
  return left.line == right.line && left.character == right.character;
}

int error_code(const lsp::Json& response) {
  const lsp::Json* error = response.find("error");
  if (error == nullptr) return 0;
  return static_cast<int>(error->int_field("code", 0));
}

void collect_symbol_names(const lsp::Json& symbol, std::vector<std::string>& names,
                          std::vector<std::pair<std::string, int>>& kinds) {
  names.push_back(symbol.string_field("name").value_or(""));
  kinds.emplace_back(symbol.string_field("name").value_or(""),
                     static_cast<int>(symbol.int_field("kind", 0)));
  if (const lsp::Json* children = symbol.find("children"); children != nullptr) {
    for (const lsp::Json& child : children->items()) collect_symbol_names(child, names, kinds);
  }
}

}  // namespace

TEST_CASE("LSP：JSON 编解码、帧读写与 UTF-16 位置换算") {
  // JSON 字符串转义、Unicode 代理对、数字/布尔/null 数组对象。
  const std::string text =
      "{\"a\":\"中\\u4e2d\\ud83d\\ude42\\n\\\"x\\\"\",\"n\":[1,-2.5,true,false,null],\"o\":{}}";
  std::string error;
  const auto parsed = lsp::parse_json(text, &error);
  CHECK(parsed.has_value());
  CHECK(error.empty());
  if (parsed) {
    const auto a = parsed->string_field("a");
    CHECK(a.has_value());
    if (a) CHECK_EQ(*a, std::string("中中🙂\n\"x\""));
    const lsp::Json* numbers = parsed->find("n");
    CHECK(numbers != nullptr && numbers->is_array());
    if (numbers != nullptr) {
      CHECK_EQ(numbers->items().size(), std::size_t{5});
      CHECK_EQ(numbers->items().at(0).as_int(), std::int64_t{1});
      CHECK(numbers->items().at(1).as_number() == -2.5);
      CHECK(numbers->items().at(2).as_bool());
      CHECK(!numbers->items().at(3).as_bool());
      CHECK(numbers->items().at(4).is_null());
    }
    const std::string dumped = lsp::dump_json(*parsed);
    const auto reparsed = lsp::parse_json(dumped);
    CHECK(reparsed.has_value());
    if (reparsed) {
      const auto again = reparsed->string_field("a");
      CHECK(again.has_value());
      if (again) CHECK_EQ(*again, *a);
    }
  }
  std::string invalid_error;
  CHECK(!lsp::parse_json("{bad}", &invalid_error).has_value());
  CHECK(!invalid_error.empty());
  CHECK(!lsp::parse_json("{\"a\":1} trailing").has_value());

  // 帧读写与错误分支。
  std::ostringstream framed;
  lsp::Json payload = lsp::Json::object();
  payload.set("hello", lsp::Json::string("世界"));
  CHECK(lsp::write_frame(framed, payload));
  std::istringstream input(framed.str());
  const lsp::FrameRead ok = lsp::read_frame(input);
  CHECK(ok.status == lsp::FrameRead::Status::Ok);
  const auto decoded = lsp::parse_json(ok.payload);
  CHECK(decoded.has_value());
  if (decoded) CHECK_EQ(decoded->string_field("hello").value_or(""), std::string("世界"));
  CHECK(lsp::read_frame(input).status == lsp::FrameRead::Status::EndOfInput);

  std::istringstream missing("X-Test: 1\r\n\r\n{}");
  CHECK(lsp::read_frame(missing).status == lsp::FrameRead::Status::Error);
  std::istringstream malformed("no colon here\r\n\r\n");
  CHECK(lsp::read_frame(malformed).status == lsp::FrameRead::Status::Error);
  std::istringstream short_body("Content-Length: 10\r\n\r\n{}");
  CHECK(lsp::read_frame(short_body).status == lsp::FrameRead::Status::Error);
  std::istringstream extra_header("Content-Type: application/vscode-jsonrpc\r\nContent-Length: 2\r\n\r\n{}");
  const lsp::FrameRead with_header = lsp::read_frame(extra_header);
  CHECK(with_header.status == lsp::FrameRead::Status::Ok);
  CHECK_EQ(with_header.payload, std::string("{}"));

  // UTF-8 字节列 ↔ LSP UTF-16 码元列：含 3 字节中文与 4 字节代理对。
  const std::string source = "a中b🙂c\n第二行x";
  struct Case {
    SourcePos source;
    lsp::Position lsp;
  };
  const Case cases[] = {
      {{1, 1, 0}, {0, 0}},  {{1, 2, 1}, {0, 1}},  {{1, 5, 4}, {0, 2}},
      {{1, 6, 5}, {0, 3}},  {{1, 10, 9}, {0, 5}}, {{1, 11, 10}, {0, 6}},
      {{2, 1, 11}, {1, 0}}, {{2, 4, 14}, {1, 1}}, {{2, 7, 17}, {1, 2}},
      {{2, 10, 20}, {1, 3}}, {{2, 11, 21}, {1, 4}},
  };
  for (const Case& item : cases) {
    const lsp::Position forward = lsp::source_to_lsp(source, item.source);
    CHECK(same_position(forward, item.lsp));
    const auto backward = lsp::lsp_to_source(source, item.lsp);
    CHECK(backward.has_value());
    if (backward) {
      CHECK_EQ(backward->line, item.source.line);
      CHECK_EQ(backward->col, item.source.col);
    }
  }
  const SourceRange range{0, {1, 1, 0}, {1, 11, 10}};
  const lsp::Range lsp_range = lsp::source_range_to_lsp(source, range);
  CHECK(same_position(lsp_range.start, lsp::Position{0, 0}));
  CHECK(same_position(lsp_range.end, lsp::Position{0, 6}));
  CHECK(same_position(lsp::offset_to_lsp(source, 11), lsp::Position{1, 0}));
  CHECK(same_position(lsp::offset_to_lsp(source, 14), lsp::Position{1, 1}));
  CHECK(same_position(lsp::document_end(source), lsp::Position{1, 4}));

  // 中文源码里非法字符的诊断范围：字节列 1 个中文字符 = UTF-16 1 码元。
  const std::string chinese_source = "write(x中)";
  const SourceRange invalid_char{0, {1, 9, 8}, {1, 12, 11}};
  const lsp::Range invalid_lsp = lsp::source_range_to_lsp(chinese_source, invalid_char);
  CHECK(same_position(invalid_lsp.start, lsp::Position{0, 8}));
  CHECK(same_position(invalid_lsp.end, lsp::Position{0, 9}));
}

TEST_CASE("LSP：进程内全能力、文档同步与 JSON-RPC 错误") {
  const std::string fact_path = (repo_root() / "tests" / "cases" / "m0" / "fact_recursive" /
                                 "prog.pl0").string();
  const std::string fact_source = read_text(fact_path);
  const std::string fact_uri = "file:///fact_recursive.pl0";
  const std::string sync_uri = "file:///sync.pl0";
  const std::string bad_uri = "file:///bad.pl0";
  const std::string sync_source = "program p;\nvar x\nbegin\n  x := 1;\n  write(x)\nend\n";
  const std::string changed_source = "program p;\nvar x\nbegin\n  x := 1;\n  write(y)\nend\n";
  const std::string bad_source =
      "program bad;\nvar x\nbegin\n  x := 1\n  write(x)\nend\n";

  std::string input;
  append_message(input, make_message(1, "initialize", lsp::Json::object()));
  append_message(input, make_message(std::nullopt, "initialized", lsp::Json::object()));
  lsp::Json cancel_params = lsp::Json::object();
  cancel_params.set("id", lsp::Json::integer(999));
  append_message(input, make_message(std::nullopt, "$/cancelRequest", std::move(cancel_params)));

  {
    lsp::Json params = text_document_params(fact_uri);
    lsp::Json document = lsp::Json::object();
    document.set("uri", lsp::Json::string(fact_uri));
    document.set("languageId", lsp::Json::string("pl0"));
    document.set("version", lsp::Json::integer(1));
    document.set("text", lsp::Json::string(fact_source));
    params.set("textDocument", std::move(document));
    append_message(input, make_message(std::nullopt, "textDocument/didOpen", std::move(params)));
  }
  const int hover_line = 10;
  const int hover_character = 10;
  append_message(input, make_message(2, "textDocument/hover",
                                     position_params(fact_uri, hover_line, hover_character)));
  append_message(input, make_message(3, "textDocument/definition",
                                     position_params(fact_uri, hover_line, hover_character)));
  {
    lsp::Json params = position_params(fact_uri, hover_line, hover_character);
    lsp::Json context = lsp::Json::object();
    context.set("includeDeclaration", lsp::Json::boolean(true));
    params.set("context", std::move(context));
    append_message(input, make_message(4, "textDocument/references", std::move(params)));
  }
  {
    lsp::Json params = position_params(fact_uri, hover_line, hover_character);
    lsp::Json context = lsp::Json::object();
    context.set("includeDeclaration", lsp::Json::boolean(false));
    params.set("context", std::move(context));
    append_message(input, make_message(5, "textDocument/references", std::move(params)));
  }
  append_message(input, make_message(6, "textDocument/prepareRename",
                                     position_params(fact_uri, hover_line, hover_character)));
  {
    lsp::Json params = position_params(fact_uri, hover_line, hover_character);
    params.set("newName", lsp::Json::string("limit"));
    append_message(input, make_message(7, "textDocument/rename", std::move(params)));
  }
  for (const auto& [request_id, new_name] : {std::pair{8, "begin"}, std::pair{9, "n"}, std::pair{10, "1bad"}}) {
    lsp::Json params = position_params(fact_uri, hover_line, hover_character);
    params.set("newName", lsp::Json::string(new_name));
    append_message(input, make_message(request_id, "textDocument/rename", std::move(params)));
  }
  append_message(input, make_message(11, "textDocument/documentSymbol", text_document_params(fact_uri)));
  append_message(input, make_message(12, "textDocument/foldingRange", text_document_params(fact_uri)));
  append_message(input, make_message(13, "textDocument/formatting", text_document_params(fact_uri)));

  // didOpen → didChange → didClose 文档同步。
  {
    lsp::Json params = lsp::Json::object();
    lsp::Json document = lsp::Json::object();
    document.set("uri", lsp::Json::string(sync_uri));
    document.set("languageId", lsp::Json::string("pl0"));
    document.set("version", lsp::Json::integer(1));
    document.set("text", lsp::Json::string(sync_source));
    params.set("textDocument", std::move(document));
    append_message(input, make_message(std::nullopt, "textDocument/didOpen", std::move(params)));
  }
  {
    lsp::Json params = lsp::Json::object();
    lsp::Json document = lsp::Json::object();
    document.set("uri", lsp::Json::string(sync_uri));
    params.set("textDocument", std::move(document));
    lsp::Json change = lsp::Json::object();
    change.set("text", lsp::Json::string(changed_source));
    lsp::Json changes = lsp::Json::array();
    changes.push(std::move(change));
    params.set("contentChanges", std::move(changes));
    append_message(input, make_message(std::nullopt, "textDocument/didChange", std::move(params)));
  }
  append_message(input, make_message(std::nullopt, "textDocument/didClose", text_document_params(sync_uri)));

  // 错误文档：诊断、错误位置的 hover、格式化返回空数组、codeAction 快速修复。
  {
    lsp::Json params = lsp::Json::object();
    lsp::Json document = lsp::Json::object();
    document.set("uri", lsp::Json::string(bad_uri));
    document.set("languageId", lsp::Json::string("pl0"));
    document.set("version", lsp::Json::integer(1));
    document.set("text", lsp::Json::string(bad_source));
    params.set("textDocument", std::move(document));
    append_message(input, make_message(std::nullopt, "textDocument/didOpen", std::move(params)));
  }
  append_message(input, make_message(14, "textDocument/formatting", text_document_params(bad_uri)));
  append_message(input, make_message(15, "textDocument/hover", position_params(bad_uri, 4, 2)));
  {
    lsp::Json params = text_document_params(bad_uri);
    lsp::Json range = lsp::Json::object();
    lsp::Json start = lsp::Json::object();
    start.set("line", lsp::Json::integer(4));
    start.set("character", lsp::Json::integer(0));
    lsp::Json end = lsp::Json::object();
    end.set("line", lsp::Json::integer(5));
    end.set("character", lsp::Json::integer(0));
    range.set("start", std::move(start));
    range.set("end", std::move(end));
    params.set("range", std::move(range));
    append_message(input, make_message(16, "textDocument/codeAction", std::move(params)));
  }
  append_message(input, make_message(17, "workspace/unknownMethod", lsp::Json::object()));
  append_message(input, make_message(18, "shutdown", lsp::Json::object()));
  append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));

  std::istringstream stream(input);
  std::ostringstream output;
  lsp::LspServer server(stream, output);
  const int exit_code = server.run();
  CHECK_EQ(exit_code, 0);
  const std::vector<lsp::Json> messages = parse_output(output.str());

  // initialize
  const lsp::Json* initialize = find_response(messages, 1);
  CHECK(initialize != nullptr);
  if (initialize != nullptr) {
    const lsp::Json* result = initialize->find("result");
    const lsp::Json* capabilities = result != nullptr ? result->find("capabilities") : nullptr;
    CHECK(capabilities != nullptr);
    if (capabilities != nullptr) {
      CHECK_EQ(capabilities->int_field("textDocumentSync", 0), std::int64_t{1});
      CHECK(capabilities->bool_field("hoverProvider"));
      CHECK(capabilities->bool_field("definitionProvider"));
      CHECK(capabilities->bool_field("referencesProvider"));
      CHECK(capabilities->bool_field("documentSymbolProvider"));
      CHECK(capabilities->bool_field("foldingRangeProvider"));
      CHECK(capabilities->bool_field("documentFormattingProvider"));
      CHECK(capabilities->bool_field("codeActionProvider"));
      const lsp::Json* rename = capabilities->find("renameProvider");
      CHECK(rename != nullptr && rename->bool_field("prepareProvider"));
    }
  }

  // hover
  const lsp::Json* hover = find_response(messages, 2);
  CHECK(hover != nullptr);
  if (hover != nullptr) {
    const lsp::Json* result = hover->find("result");
    const lsp::Json* contents = result != nullptr ? result->find("contents") : nullptr;
    CHECK(contents != nullptr);
    if (contents != nullptr) {
      CHECK_EQ(contents->string_field("kind").value_or(""), std::string("markdown"));
      const std::string value = contents->string_field("value").value_or("");
      CHECK(value.find("max") != std::string::npos);
      CHECK(value.find("Const") != std::string::npos);
      CHECK(value.find("10") != std::string::npos);
      CHECK(value.find("四元式") != std::string::npos);
    }
  }

  // definition
  const lsp::Json* definition = find_response(messages, 3);
  CHECK(definition != nullptr);
  if (definition != nullptr) {
    const lsp::Json* result = definition->find("result");
    CHECK(result != nullptr && result->is_object());
    if (result != nullptr) {
      CHECK_EQ(result->string_field("uri").value_or(""), fact_uri);
      const lsp::Json* range = result->find("range");
      const lsp::Json* start = range != nullptr ? range->find("start") : nullptr;
      CHECK(start != nullptr);
      if (start != nullptr) CHECK_EQ(start->int_field("line", -1), std::int64_t{1});
    }
  }

  // references (includeDeclaration true/false)
  const lsp::Json* references = find_response(messages, 4);
  CHECK(references != nullptr);
  if (references != nullptr) {
    const lsp::Json* result = references->find("result");
    CHECK(result != nullptr && result->is_array());
    if (result != nullptr) CHECK_EQ(result->items().size(), std::size_t{2});
  }
  const lsp::Json* references_no_decl = find_response(messages, 5);
  CHECK(references_no_decl != nullptr);
  if (references_no_decl != nullptr) {
    const lsp::Json* result = references_no_decl->find("result");
    CHECK(result != nullptr && result->is_array());
    if (result != nullptr) CHECK_EQ(result->items().size(), std::size_t{1});
  }

  // prepareRename
  const lsp::Json* prepare = find_response(messages, 6);
  CHECK(prepare != nullptr);
  if (prepare != nullptr) {
    const lsp::Json* result = prepare->find("result");
    CHECK(result != nullptr && result->is_object());
    if (result != nullptr) {
      CHECK_EQ(result->string_field("placeholder").value_or(""), std::string("max"));
      CHECK(result->find("range") != nullptr);
    }
  }

  // rename valid & invalid
  const lsp::Json* rename = find_response(messages, 7);
  CHECK(rename != nullptr);
  if (rename != nullptr) {
    const lsp::Json* result = rename->find("result");
    const lsp::Json* changes = result != nullptr ? result->find("changes") : nullptr;
    const lsp::Json* edits = changes != nullptr ? changes->find(fact_uri) : nullptr;
    CHECK(edits != nullptr && edits->is_array());
    if (edits != nullptr) {
      CHECK_EQ(edits->items().size(), std::size_t{2});
      for (const lsp::Json& edit : edits->items()) {
        CHECK_EQ(edit.string_field("newText").value_or(""), std::string("limit"));
        CHECK(edit.find("range") != nullptr);
      }
    }
  }
  for (const int invalid_id : {8, 9, 10}) {
    const lsp::Json* invalid = find_response(messages, invalid_id);
    CHECK(invalid != nullptr);
    if (invalid != nullptr) CHECK_EQ(error_code(*invalid), -32602);
  }

  // documentSymbol
  const lsp::Json* symbols = find_response(messages, 11);
  CHECK(symbols != nullptr);
  if (symbols != nullptr) {
    const lsp::Json* result = symbols->find("result");
    CHECK(result != nullptr && result->is_array());
    if (result != nullptr && !result->items().empty()) {
      const lsp::Json& root = result->items().front();
      CHECK_EQ(root.string_field("name").value_or(""), std::string("demo"));
      CHECK_EQ(root.int_field("kind", 0), std::int64_t{2});
      std::vector<std::string> names;
      std::vector<std::pair<std::string, int>> kinds;
      collect_symbol_names(root, names, kinds);
      for (const std::string_view expected : {"max", "n", "r", "fact"}) {
        CHECK(std::ranges::find(names, std::string(expected)) != names.end());
      }
      const auto max_kind = std::ranges::find(kinds, std::pair<std::string, int>{"max", 14});
      const auto var_kind = std::ranges::find(kinds, std::pair<std::string, int>{"n", 13});
      const auto proc_kind = std::ranges::find(kinds, std::pair<std::string, int>{"fact", 12});
      CHECK(max_kind != kinds.end());
      CHECK(var_kind != kinds.end());
      CHECK(proc_kind != kinds.end());
    }
  }

  // foldingRange
  const lsp::Json* folding = find_response(messages, 12);
  CHECK(folding != nullptr);
  if (folding != nullptr) {
    const lsp::Json* result = folding->find("result");
    CHECK(result != nullptr && result->is_array());
    if (result != nullptr) {
      CHECK(!result->items().empty());
      for (const lsp::Json& item : result->items()) {
        const std::int64_t start = item.int_field("startLine", -1);
        const std::int64_t end = item.int_field("endLine", -1);
        CHECK(start >= 0 && end > start);
      }
    }
  }

  // formatting fact & bad
  const lsp::Json* formatting = find_response(messages, 13);
  CHECK(formatting != nullptr);
  if (formatting != nullptr) {
    const lsp::Json* result = formatting->find("result");
    CHECK(result != nullptr && result->is_array());
    if (result != nullptr) {
      CHECK_EQ(result->items().size(), std::size_t{1});
      if (!result->items().empty()) {
        const std::string new_text = result->items().front().string_field("newText").value_or("");
        CHECK(new_text.find("if k <= 1 then\n") != std::string::npos);
      }
    }
  }
  const lsp::Json* bad_formatting = find_response(messages, 14);
  CHECK(bad_formatting != nullptr);
  if (bad_formatting != nullptr) {
    const lsp::Json* result = bad_formatting->find("result");
    CHECK(result != nullptr && result->is_array());
    if (result != nullptr) CHECK(result->items().empty());
  }

  // didOpen/didChange/didClose diagnostics
  const auto diagnostics_notifications = notifications(messages, "textDocument/publishDiagnostics");
  std::vector<const lsp::Json*> sync_diagnostics;
  std::vector<const lsp::Json*> fact_diagnostics;
  std::vector<const lsp::Json*> bad_diagnostics;
  for (const lsp::Json* message : diagnostics_notifications) {
    const lsp::Json* params = message->find("params");
    if (params == nullptr) continue;
    const std::string uri = params->string_field("uri").value_or("");
    if (uri == sync_uri) sync_diagnostics.push_back(params);
    else if (uri == fact_uri) fact_diagnostics.push_back(params);
    else if (uri == bad_uri) bad_diagnostics.push_back(params);
  }
  CHECK(!fact_diagnostics.empty());
  if (!fact_diagnostics.empty()) {
    const lsp::Json* list = fact_diagnostics.front()->find("diagnostics");
    CHECK(list != nullptr && list->is_array());
    if (list != nullptr) CHECK(list->items().empty());
  }
  CHECK_EQ(sync_diagnostics.size(), std::size_t{3});
  if (sync_diagnostics.size() == 3) {
    const lsp::Json* first = sync_diagnostics[0]->find("diagnostics");
    const lsp::Json* second = sync_diagnostics[1]->find("diagnostics");
    const lsp::Json* third = sync_diagnostics[2]->find("diagnostics");
    CHECK(first != nullptr && first->items().empty());
    CHECK(second != nullptr && second->is_array());
    if (second != nullptr && !second->items().empty()) {
      const lsp::Json& diag = second->items().front();
      CHECK_EQ(diag.string_field("code").value_or(""), std::string("E3001"));
      CHECK_EQ(diag.int_field("severity", 0), std::int64_t{1});
      CHECK_EQ(diag.string_field("source").value_or(""), std::string("pl0"));
      CHECK(!diag.string_field("message").value_or("").empty());
    }
    CHECK(third != nullptr && third->items().empty());
  }
  CHECK(!bad_diagnostics.empty());
  if (!bad_diagnostics.empty()) {
    const lsp::Json* list = bad_diagnostics.front()->find("diagnostics");
    CHECK(list != nullptr && !list->items().empty());
    if (list != nullptr && !list->items().empty()) {
      CHECK_EQ(list->items().front().string_field("code").value_or(""), std::string("E2007"));
    }
  }

  // 错误位置 hover 带 diag_catalog 百科说明
  const lsp::Json* bad_hover = find_response(messages, 15);
  CHECK(bad_hover != nullptr);
  if (bad_hover != nullptr) {
    const lsp::Json* result = bad_hover->find("result");
    const lsp::Json* contents = result != nullptr ? result->find("contents") : nullptr;
    CHECK(contents != nullptr);
    if (contents != nullptr) {
      const std::string value = contents->string_field("value").value_or("");
      CHECK(value.find("E2007") != std::string::npos);
      CHECK(value.find("百科") != std::string::npos);
    }
  }

  // codeAction 快速修复
  const lsp::Json* code_actions = find_response(messages, 16);
  CHECK(code_actions != nullptr);
  if (code_actions != nullptr) {
    const lsp::Json* result = code_actions->find("result");
    CHECK(result != nullptr && result->is_array());
    if (result != nullptr) {
      CHECK(!result->items().empty());
      bool has_quickfix = false;
      bool has_semicolon_edit = false;
      for (const lsp::Json& action : result->items()) {
        if (action.string_field("kind").value_or("") == "quickfix") has_quickfix = true;
        const lsp::Json* edit = action.find("edit");
        const lsp::Json* changes = edit != nullptr ? edit->find("changes") : nullptr;
        const lsp::Json* edits = changes != nullptr ? changes->find(bad_uri) : nullptr;
        if (edits != nullptr) {
          for (const lsp::Json& text_edit : edits->items()) {
            if (text_edit.string_field("newText").value_or("").find(';') != std::string::npos) {
              has_semicolon_edit = true;
            }
          }
        }
      }
      CHECK(has_quickfix);
      CHECK(has_semicolon_edit);
    }
  }

  // unknown method -> -32601
  const lsp::Json* unknown = find_response(messages, 17);
  CHECK(unknown != nullptr);
  if (unknown != nullptr) CHECK_EQ(error_code(*unknown), -32601);

  // shutdown -> result null
  const lsp::Json* shutdown = find_response(messages, 18);
  CHECK(shutdown != nullptr);
  if (shutdown != nullptr) {
    const lsp::Json* result = shutdown->find("result");
    CHECK(result != nullptr && result->is_null());
  }
}

TEST_CASE("LSP：嵌套过程 documentSymbol 层级大纲") {
  const std::string uri = "file:///nested.pl0";
  const std::string source =
      "program outer;\n"
      "var g\n"
      "procedure p(a);\n"
      "  var x\n"
      "  procedure q;\n"
      "  begin\n"
      "    x := a\n"
      "  end\n"
      "begin\n"
      "  call q\n"
      "end\n"
      "begin\n"
      "  call p(1)\n"
      "end\n";
  std::string input;
  append_message(input, make_message(1, "initialize", lsp::Json::object()));
  {
    lsp::Json params = lsp::Json::object();
    lsp::Json document = lsp::Json::object();
    document.set("uri", lsp::Json::string(uri));
    document.set("languageId", lsp::Json::string("pl0"));
    document.set("version", lsp::Json::integer(1));
    document.set("text", lsp::Json::string(source));
    params.set("textDocument", std::move(document));
    append_message(input, make_message(std::nullopt, "textDocument/didOpen", std::move(params)));
  }
  append_message(input, make_message(2, "textDocument/documentSymbol", text_document_params(uri)));
  append_message(input, make_message(3, "shutdown", lsp::Json::object()));
  append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));

  std::istringstream stream(input);
  std::ostringstream output;
  lsp::LspServer server(stream, output);
  CHECK_EQ(server.run(), 0);
  const std::vector<lsp::Json> messages = parse_output(output.str());
  const lsp::Json* response = find_response(messages, 2);
  CHECK(response != nullptr);
  if (response == nullptr) return;
  const lsp::Json* result = response->find("result");
  CHECK(result != nullptr && result->is_array());
  if (result == nullptr || result->items().empty()) return;
  const lsp::Json& root = result->items().front();
  CHECK_EQ(root.string_field("name").value_or(""), std::string("outer"));
  const lsp::Json* root_children = root.find("children");
  CHECK(root_children != nullptr);
  if (root_children == nullptr) return;
  const lsp::Json* procedure = nullptr;
  for (const lsp::Json& child : root_children->items()) {
    if (child.string_field("name").value_or("") == "p") procedure = &child;
  }
  CHECK(procedure != nullptr);
  if (procedure == nullptr) return;
  CHECK_EQ(procedure->int_field("kind", 0), std::int64_t{12});
  const lsp::Json* proc_children = procedure->find("children");
  CHECK(proc_children != nullptr);
  if (proc_children == nullptr) return;
  std::vector<std::string> names;
  std::vector<std::pair<std::string, int>> kinds;
  for (const lsp::Json& child : proc_children->items()) collect_symbol_names(child, names, kinds);
  CHECK(std::ranges::find(names, std::string("x")) != names.end());
  CHECK(std::ranges::find(names, std::string("q")) != names.end());
  CHECK(std::ranges::find(kinds, std::pair<std::string, int>{"q", 12}) != kinds.end());
}

TEST_CASE("LSP：rename 防止跨作用域名字捕获并保留合法重命名") {
  const std::string uri = "file:///capture.pl0";
  const std::string source =
      "program t;\n"
      "var x, y\n"
      "procedure p(k);\n"
      "  var z\n"
      "  begin z := x + k; x := z + 1 end\n"
      "begin\n"
      "  x := 1; call p(2); write(x); y := x; write(y)\n"
      "end\n";
  std::string input;
  append_message(input, make_message(1, "initialize", lsp::Json::object()));
  {
    lsp::Json params = lsp::Json::object();
    lsp::Json document = lsp::Json::object();
    document.set("uri", lsp::Json::string(uri));
    document.set("languageId", lsp::Json::string("pl0"));
    document.set("version", lsp::Json::integer(1));
    document.set("text", lsp::Json::string(source));
    params.set("textDocument", std::move(document));
    append_message(input, make_message(std::nullopt, "textDocument/didOpen", std::move(params)));
  }
  const auto rename_params = [&](int line, int character, std::string_view new_name) {
    lsp::Json params = position_params(uri, line, character);
    params.set("newName", lsp::Json::string(std::string(new_name)));
    return params;
  };
  // 全局 x → z、局部 z → x、形参 k → x 都会造成跨作用域名字捕获，必须拒绝。
  append_message(input, make_message(2, "textDocument/rename", rename_params(1, 4, "z")));
  append_message(input, make_message(3, "textDocument/rename", rename_params(3, 6, "x")));
  append_message(input, make_message(4, "textDocument/rename", rename_params(2, 12, "x")));
  // 不冲突的合法重命名仍然通过。
  append_message(input, make_message(5, "textDocument/rename", rename_params(1, 4, "limit")));
  append_message(input, make_message(6, "shutdown", lsp::Json::object()));
  append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));

  std::istringstream stream(input);
  std::ostringstream output;
  lsp::LspServer server(stream, output);
  CHECK_EQ(server.run(), 0);
  const std::vector<lsp::Json> messages = parse_output(output.str());
  for (const int request_id : {2, 3, 4}) {
    const lsp::Json* response = find_response(messages, request_id);
    CHECK(response != nullptr);
    if (response == nullptr) continue;
    CHECK_EQ(error_code(*response), -32602);
    const lsp::Json* error = response->find("error");
    const std::string message = error != nullptr ? error->string_field("message").value_or("") : "";
    CHECK(message.find("重命名会改变名字绑定") != std::string::npos);
  }
  const lsp::Json* legal = find_response(messages, 5);
  CHECK(legal != nullptr);
  if (legal != nullptr) {
    const lsp::Json* result = legal->find("result");
    const lsp::Json* changes = result != nullptr ? result->find("changes") : nullptr;
    const lsp::Json* edits = changes != nullptr ? changes->find(uri) : nullptr;
    CHECK(edits != nullptr && edits->is_array());
    if (edits != nullptr) {
      CHECK_EQ(edits->items().size(), std::size_t{6});
      for (const lsp::Json& edit : edits->items()) {
        CHECK_EQ(edit.string_field("newText").value_or(""), std::string("limit"));
      }
    }
  }
  const lsp::Json* shutdown = find_response(messages, 6);
  CHECK(shutdown != nullptr);
  if (shutdown != nullptr) {
    const lsp::Json* result = shutdown->find("result");
    CHECK(result != nullptr && result->is_null());
  }
}

TEST_CASE("LSP：超大 Content-Length 返回 ParseError 且服务继续存活") {
  const std::array<std::string_view, 2> lengths = {"99999999999999999", "18446744073709551615"};
  for (const std::string_view length : lengths) {
    std::string input = "Content-Length: " + std::string(length) + "\r\n\r\n";
    append_message(input, make_message(1, "initialize", lsp::Json::object()));
    append_message(input, make_message(2, "shutdown", lsp::Json::object()));
    append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));
    std::istringstream stream(input);
    std::ostringstream output;
    lsp::LspServer server(stream, output);
    CHECK_EQ(server.run(), 0);
    const std::vector<lsp::Json> messages = parse_output(output.str());
    CHECK(!messages.empty());
    if (!messages.empty()) {
      const lsp::Json* error = messages.front().find("error");
      CHECK(error != nullptr);
      if (error != nullptr) CHECK_EQ(error->int_field("code", 0), std::int64_t{-32700});
      const lsp::Json* id = messages.front().find("id");
      CHECK(id != nullptr && id->is_null());
    }
    const lsp::Json* initialize = find_response(messages, 1);
    CHECK(initialize != nullptr);
    if (initialize != nullptr) CHECK(initialize->find("result") != nullptr);
    const lsp::Json* shutdown = find_response(messages, 2);
    CHECK(shutdown != nullptr);
    if (shutdown != nullptr) {
      const lsp::Json* result = shutdown->find("result");
      CHECK(result != nullptr && result->is_null());
    }
  }
}

TEST_CASE("LSP：生命周期校验与非法 method 回传 id") {
  const std::string uri = "file:///life.pl0";
  std::string input;
  // initialize 之前：shutdown 与 hover 请求均返回 -32002。
  append_message(input, make_message(0, "shutdown", lsp::Json::object()));
  append_message(input, make_message(1, "textDocument/hover", position_params(uri, 0, 0)));
  append_message(input, make_message(2, "initialize", lsp::Json::object()));
  // N1：method 不是字符串，但 id 为整数 18 / 字符串 "req-x"，错误响应必须原样回传 id。
  {
    lsp::Json bad = lsp::Json::object();
    bad.set("jsonrpc", lsp::Json::string("2.0"));
    bad.set("id", lsp::Json::integer(18));
    bad.set("method", lsp::Json::integer(123));
    bad.set("params", lsp::Json::object());
    append_message(input, bad);
  }
  {
    lsp::Json bad = lsp::Json::object();
    bad.set("jsonrpc", lsp::Json::string("2.0"));
    bad.set("id", lsp::Json::string("req-x"));
    bad.set("method", lsp::Json::boolean(true));
    bad.set("params", lsp::Json::object());
    append_message(input, bad);
  }
  append_message(input, make_message(3, "shutdown", lsp::Json::object()));
  // shutdown 之后：非 exit 请求返回 -32600。
  append_message(input, make_message(4, "textDocument/hover", position_params(uri, 0, 0)));
  append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));

  std::istringstream stream(input);
  std::ostringstream output;
  lsp::LspServer server(stream, output);
  CHECK_EQ(server.run(), 0);
  const std::vector<lsp::Json> messages = parse_output(output.str());

  const lsp::Json* before_shutdown = find_response(messages, 0);
  const lsp::Json* before_hover = find_response(messages, 1);
  CHECK(before_shutdown != nullptr && before_hover != nullptr);
  if (before_shutdown != nullptr) CHECK_EQ(error_code(*before_shutdown), -32002);
  if (before_hover != nullptr) CHECK_EQ(error_code(*before_hover), -32002);

  const lsp::Json* initialize = find_response(messages, 2);
  CHECK(initialize != nullptr);
  if (initialize != nullptr) CHECK(initialize->find("result") != nullptr);

  const lsp::Json* integer_id_response = find_response(messages, 18);
  CHECK(integer_id_response != nullptr);
  if (integer_id_response != nullptr) {
    CHECK_EQ(error_code(*integer_id_response), -32600);
    const lsp::Json* id = integer_id_response->find("id");
    CHECK(id != nullptr && id->is_number() && id->as_int(-1) == 18);
  }
  const lsp::Json* string_id_response = nullptr;
  for (const lsp::Json& message : messages) {
    if (message.find("method") != nullptr) continue;
    const lsp::Json* id = message.find("id");
    if (id != nullptr && id->is_string() && id->as_string() == "req-x") {
      string_id_response = &message;
      break;
    }
  }
  CHECK(string_id_response != nullptr);
  if (string_id_response != nullptr) CHECK_EQ(error_code(*string_id_response), -32600);

  const lsp::Json* shutdown = find_response(messages, 3);
  CHECK(shutdown != nullptr);
  if (shutdown != nullptr) {
    const lsp::Json* result = shutdown->find("result");
    CHECK(result != nullptr && result->is_null());
  }
  const lsp::Json* after_shutdown = find_response(messages, 4);
  CHECK(after_shutdown != nullptr);
  if (after_shutdown != nullptr) CHECK_EQ(error_code(*after_shutdown), -32600);
}

TEST_CASE("LSP：畸形帧与非法 JSON 优雅报错不崩溃") {
  {
    const std::string body = "{not json";
    std::string input = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    append_message(input, make_message(1, "initialize", lsp::Json::object()));
    append_message(input, make_message(2, "shutdown", lsp::Json::object()));
    append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));
    std::istringstream stream(input);
    std::ostringstream output;
    lsp::LspServer server(stream, output);
    const int exit_code = server.run();
    CHECK_EQ(exit_code, 0);
    const std::vector<lsp::Json> messages = parse_output(output.str());
    CHECK(!messages.empty());
    if (!messages.empty()) {
      const lsp::Json* error = messages.front().find("error");
      CHECK(error != nullptr);
      if (error != nullptr) CHECK_EQ(error->int_field("code", 0), std::int64_t{-32700});
      CHECK(messages.front().find("id") != nullptr && messages.front().find("id")->is_null());
    }
    const lsp::Json* shutdown = find_response(messages, 2);
    CHECK(shutdown != nullptr);
    if (shutdown != nullptr) {
      const lsp::Json* result = shutdown->find("result");
      CHECK(result != nullptr && result->is_null());
    }
  }
  {
    // 缺 Content-Length 帧头：报 Parse error 而不崩溃。
    const std::string input = "X-Test: 1\r\n\r\n{}";
    std::istringstream stream(input);
    std::ostringstream output;
    lsp::LspServer server(stream, output);
    const int exit_code = server.run();
    CHECK_EQ(exit_code, 0);
    const std::vector<lsp::Json> messages = parse_output(output.str());
    CHECK(!messages.empty());
    if (!messages.empty()) {
      const lsp::Json* error = messages.front().find("error");
      CHECK(error != nullptr);
      if (error != nullptr) CHECK_EQ(error->int_field("code", 0), std::int64_t{-32700});
    }
  }
  {
    // N4：非法 Content-Length 帧头后先读到空行，不残留空行污染下一帧。
    std::string input = "Content-Length: abc\r\nX-Extra: 1\r\n\r\n";
    append_message(input, make_message(1, "initialize", lsp::Json::object()));
    append_message(input, make_message(2, "shutdown", lsp::Json::object()));
    append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));
    std::istringstream stream(input);
    std::ostringstream output;
    lsp::LspServer server(stream, output);
    CHECK_EQ(server.run(), 0);
    const std::vector<lsp::Json> messages = parse_output(output.str());
    CHECK_EQ(messages.size(), std::size_t{3});
    if (messages.size() == 3) {
      const lsp::Json* error = messages.front().find("error");
      CHECK(error != nullptr);
      if (error != nullptr) CHECK_EQ(error->int_field("code", 0), std::int64_t{-32700});
      CHECK(find_response(messages, 1) != nullptr);
      CHECK(find_response(messages, 2) != nullptr);
    }
  }
  {
    // 非法请求对象（缺少 method 且不是响应）：忽略；exit 未 shutdown 返回 1。
    std::string input;
    append_message(input, lsp::Json::array());
    append_message(input, make_message(std::nullopt, "exit", lsp::Json::object()));
    std::istringstream stream(input);
    std::ostringstream output;
    lsp::LspServer server(stream, output);
    const int exit_code = server.run();
    CHECK_EQ(exit_code, 1);
    const std::vector<lsp::Json> messages = parse_output(output.str());
    CHECK(!messages.empty());
    if (!messages.empty()) {
      const lsp::Json* error = messages.front().find("error");
      CHECK(error != nullptr);
      if (error != nullptr) CHECK_EQ(error->int_field("code", 0), std::int64_t{-32600});
    }
  }
}
