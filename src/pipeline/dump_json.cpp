#include "dump_json.hpp"

#include <set>
#include <stdexcept>

#include "../explain/json_text.hpp"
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

}  // namespace

std::string dump_json(const CompileResult& result, std::span<const std::string_view> views) {
  auto out = json_text::stream();
  out << "{\"version\":1,\"profile\":";
  json_text::write_string(out, profile_name(result.profile));
  std::set<std::string_view> emitted;
  for (const auto view : views) {
    if (!emitted.insert(view).second) continue;
    out << ',';
    json_text::write_string(out, view);
    out << ':';
    if (view == "events") {
      if (!result.events_recorded) throw std::invalid_argument("events 需要开启 record_events");
      write_events(out, result.recorded_events);
    } else if (view == "symtab")
      out << sema::symtab_json(result.symbols, result.hidden);
    else if (view == "xref")
      out << sema::xref_json(result.xref);
    else if (view == "quad")
      out << (result.module ? ir::quad_json(*result.module) : "[]");
    else if (view == "backpatch")
      out << (result.module ? ir::backpatch_json(result.ledger) : "[]");
    else if (view == "prov")
      out << explain::prov_json(result.registry);
    else
      throw std::invalid_argument("未知导出视图：" + std::string(view));
  }
  out << '}';
  return out.str();
}

}  // namespace pl0::pipeline
