#include "dump_json.hpp"

#include <set>
#include <stdexcept>

#include "../explain/json_text.hpp"
#include "../explain/syntax_tree.hpp"
#include "../ir/forms.hpp"
#include "../ir/ir_json.hpp"
#include "../sema/sema_json.hpp"

namespace pl0::pipeline {
namespace {

namespace json_text = explain::json_text;

std::string_view event_name(EventKind kind) {
  switch (kind) {
    case EventKind::Token: return "Token";
    case EventKind::Enter: return "Enter";
    case EventKind::Exit: return "Exit";
    case EventKind::Action: return "Action";
    case EventKind::Error: return "Error";
  }
  throw std::invalid_argument("未知事件种类");
}

void write_events(std::ostream& out, std::span<const RecordedEvent> events) {
  out << '[';
  for (std::size_t i = 0; i < events.size(); ++i) {
    if (i != 0) out << ',';
    const auto& event = events[i];
    out << "{\"seq\":" << i << ",\"kind\":\"" << event_name(event.kind)
        << "\",\"id\":" << event.id << ",\"token\":";
    json_text::write_nullable(out, event.token);
    out << ",\"range\":";
    json_text::write_range(out, event.range);
    out << ",\"prov\":" << event.prov << '}';
  }
  out << ']';
}

std::vector<explain::NameBinding> name_bindings(const CompileResult& result) {
  std::vector<explain::NameBinding> bindings;
  for (const auto& symbol : result.symbols) {
    if (symbol.name_id != kNoName) bindings.push_back({symbol.decl, symbol.id});
  }
  for (const auto& entry : result.xref) {
    for (const auto& ref : entry.references) bindings.push_back({ref.range, entry.symbol});
  }
  return bindings;
}

void write_reductions(std::ostream& out, std::span<const ir::Reduction> reductions) {
  out << '[';
  for (std::size_t i = 0; i < reductions.size(); ++i) {
    if (i != 0) out << ',';
    const auto& item = reductions[i];
    out << "{\"seq\":" << i << ",\"rule\":";
    json_text::write_string(out, nonterm_name(item.rule));
    out << ",\"stack_before\":" << item.before << ",\"stack_after\":" << item.after
        << ",\"actions\":[";
    for (std::size_t j = 0; j < item.actions.size(); ++j) {
      if (j != 0) out << ',';
      json_text::write_string(out, action_name(item.actions[j]));
    }
    out << "],\"range\":";
    json_text::write_range(out, item.range);
    out << '}';
  }
  out << ']';
}

}  // namespace

std::string dump_json(const CompileResult& result, std::span<const std::string_view> views) {
  auto out = json_text::stream();
  out << "{\"version\":1,\"profile\":";
  json_text::write_string(out, profile_name(result.profile));
  std::set<std::string_view> emitted;
  std::optional<explain::ParseTree> tree;
  for (const auto view : views) {
    if (!emitted.insert(view).second) continue;
    out << ',';
    json_text::write_string(out, view);
    out << ':';
    if (view == "events") {
      if (!result.events_recorded) throw std::invalid_argument("events 需要开启 record_events");
      write_events(out, result.recorded_events);
    } else if (view == "parse_tree" || view == "ast" || view == "annotated_tree" ||
               view == "attribute_graph") {
      const bool attributes = view == "annotated_tree" || view == "attribute_graph";
      if (attributes && result.profile != Profile::Advanced) {
        throw std::invalid_argument(std::string(view) + " 需要 advanced 档位");
      }
      if (!result.events_recorded) {
        throw std::invalid_argument(std::string(view) + " 需要开启 record_events");
      }
      if (!tree) tree = explain::build_parse_tree(result.recorded_events, result.tokens);
      if (view == "parse_tree")
        out << explain::parse_tree_json(*tree);
      else if (view == "ast")
        out << explain::ast_json(explain::build_ast(*tree, name_bindings(result)));
      else if (tree->empty() || !result.attribute_graph)
        out << "[]";
      else if (view == "annotated_tree")
        out << explain::annotated_tree_json(*tree, *result.attribute_graph);
      else
        out << explain::attribute_graph_json(*result.attribute_graph);
    } else if (view == "symtab")
      out << sema::symtab_json(result.symbols, result.hidden);
    else if (view == "xref")
      out << sema::xref_json(result.xref);
    else if (view == "quad")
      out << (result.module ? ir::quad_json(*result.module) : "[]");
    else if (view == "backpatch")
      out << (result.module ? ir::backpatch_json(result.ledger) : "[]");
    else if (view == "postfix")
      out << (result.module ? ir::postfix_json(*result.module) : "[]");
    else if (view == "triples")
      out << (result.module ? ir::triples_json(*result.module) : "[]");
    else if (view == "indirect_triples")
      out << (result.module ? ir::indirect_triples_json(*result.module) : "[]");
    else if (view == "backpatch_bottom_up" || view == "reductions") {
      if (result.profile != Profile::Advanced) {
        throw std::invalid_argument(std::string(view) + " 需要 advanced 档位");
      }
      if (view == "backpatch_bottom_up")
        out << (result.module ? ir::backpatch_json(result.bottom_up_ledger) : "[]");
      else
        write_reductions(out, result.reductions);
    } else if (view == "prov")
      out << explain::prov_json(result.registry);
    else
      throw std::invalid_argument("未知导出视图：" + std::string(view));
  }
  out << '}';
  return out.str();
}

}  // namespace pl0::pipeline
