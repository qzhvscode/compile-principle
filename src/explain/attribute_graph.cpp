#include "attribute_graph.hpp"

#include <stdexcept>
#include <utility>

#include "json_text.hpp"

namespace pl0::explain {
namespace {

std::string label(const AttrInstance& attr) { return attr.name + " = " + attr.value; }

std::vector<std::string> annotations(const ParseTree& tree, const AttributeGraph& graph) {
  std::vector<std::string> result(tree.size());
  for (const auto& attr : graph.attributes()) {
    auto& note = result.at(attr.node);
    if (!note.empty()) note += '\n';
    note += label(attr);
  }
  return result;
}

void write_attributes(std::ostream& out, const AttributeGraph& graph) {
  out << '[';
  for (const auto& attr : graph.attributes()) {
    if (attr.id != 0) out << ',';
    out << "{\"id\":" << attr.id << ",\"node\":" << attr.node << ",\"name\":";
    json_text::write_string(out, attr.name);
    out << ",\"value\":";
    json_text::write_string(out, attr.value);
    out << '}';
  }
  out << ']';
}

void write_patch(std::ostream& out, const std::optional<BackpatchLink>& patch) {
  if (!patch) {
    out << "null";
    return;
  }
  out << "{\"seq\":" << patch->seq << ",\"proc\":" << patch->proc << ",\"target\":" << patch->target
      << ",\"sites\":[";
  for (std::size_t i = 0; i < patch->sites.size(); ++i) {
    if (i != 0) out << ',';
    out << patch->sites[i];
  }
  out << "]}";
}

void write_annotated(std::ostream& out, const ParseTree& tree, std::span<const std::string> labels,
                     SyntaxId id, std::size_t depth) {
  const auto& node = tree.at(id);
  out << std::string(depth * 2, ' ') << parse_label(node) << '\n';
  std::istringstream attrs(labels[id]);
  for (std::string line; std::getline(attrs, line);) {
    out << std::string(depth * 2 + 2, ' ') << ". " << line << '\n';
  }
  for (const auto child : node.children) write_annotated(out, tree, labels, child, depth + 1);
}

}  // namespace

AttrId AttributeGraph::add(SyntaxId node, std::string_view name, std::string value) {
  const auto id = attributes_.size();
  attributes_.push_back({id, node, std::string(name), std::move(value)});
  ids_.insert_or_assign({node, std::string(name)}, id);
  return id;
}

std::optional<AttrId> AttributeGraph::find(SyntaxId node, std::string_view name) const {
  const auto it = ids_.find({node, std::string(name)});
  return it == ids_.end() ? std::nullopt : std::optional{it->second};
}

void AttributeGraph::connect(AttrId from, AttrId to, std::string_view rule,
                             std::optional<BackpatchLink> patch) {
  if (from >= to || to >= attributes_.size()) throw std::invalid_argument("属性依赖不符合求值顺序");
  edges_.push_back({from, to, std::string(rule), patch.has_value(), std::move(patch)});
}

std::string annotated_tree_json(const ParseTree& tree, const AttributeGraph& graph) {
  if (tree.empty()) return "[]";
  auto out = json_text::stream();
  out << "{\"nodes\":" << parse_tree_json(tree) << ",\"attributes\":";
  write_attributes(out, graph);
  out << '}';
  return out.str();
}

std::string annotated_tree_dot(const ParseTree& tree, const AttributeGraph& graph) {
  return parse_tree_dot(tree, annotations(tree, graph));
}

std::string annotated_tree_text(const ParseTree& tree, const AttributeGraph& graph) {
  auto out = json_text::stream();
  if (!tree.empty()) write_annotated(out, tree, annotations(tree, graph), 0, 0);
  return out.str();
}

std::string attribute_graph_json(const AttributeGraph& graph) {
  auto out = json_text::stream();
  out << "{\"attributes\":";
  write_attributes(out, graph);
  out << ",\"edges\":[";
  bool first = true;
  for (const auto& edge : graph.edges()) {
    if (!first) out << ',';
    first = false;
    out << "{\"from\":" << edge.from << ",\"to\":" << edge.to << ",\"rule\":";
    json_text::write_string(out, edge.rule);
    out << ",\"is_backpatch\":" << std::boolalpha << edge.is_backpatch << ",\"patch\":";
    write_patch(out, edge.patch);
    out << '}';
  }
  out << "]}";
  return out.str();
}

std::string attribute_graph_dot(const AttributeGraph& graph) {
  auto out = json_text::stream();
  out << "digraph {\n";
  for (const auto& attr : graph.attributes()) {
    out << "  a" << attr.id << " [label=";
    write_dot_label(out, "n" + std::to_string(attr.node) + "." + label(attr));
    out << "];\n";
  }
  for (const auto& edge : graph.edges()) {
    out << "  a" << edge.from << " -> a" << edge.to << " [label=";
    write_dot_label(out, edge.rule);
    if (edge.is_backpatch) out << ",style=dashed";
    out << "];\n";
  }
  out << "}\n";
  return out.str();
}

std::string attribute_graph_text(const AttributeGraph& graph) {
  auto out = json_text::stream();
  for (const auto& attr : graph.attributes()) {
    out << 'a' << attr.id << " n" << attr.node << '.' << label(attr) << '\n';
  }
  for (const auto& edge : graph.edges()) {
    out << 'a' << edge.from << " -> a" << edge.to << ' ' << edge.rule << '\n';
  }
  return out.str();
}

}  // namespace pl0::explain
