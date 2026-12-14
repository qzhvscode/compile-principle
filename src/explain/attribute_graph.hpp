#pragma once

#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "syntax_tree.hpp"

namespace pl0::explain {

using AttrId = std::size_t;

struct AttrInstance {
  AttrId id;
  SyntaxId node;
  std::string name;
  std::string value;
};

struct BackpatchLink {
  std::size_t seq;
  SymId proc;
  std::uint32_t target;
  std::vector<std::uint32_t> sites;
};

struct AttrEdge {
  AttrId from;
  AttrId to;
  std::string rule;
  bool is_backpatch;
  std::optional<BackpatchLink> patch;
};

/// 实例按求值顺序登记，边仅从已计算属性指向后续属性。
class AttributeGraph {
 public:
  AttrId add(SyntaxId node, std::string_view name, std::string value);
  std::optional<AttrId> find(SyntaxId node, std::string_view name) const;
  void connect(AttrId from, AttrId to, std::string_view rule,
               std::optional<BackpatchLink> patch = {});

  std::span<const AttrInstance> attributes() const noexcept { return attributes_; }
  std::span<const AttrEdge> edges() const noexcept { return edges_; }

 private:
  std::vector<AttrInstance> attributes_;
  std::vector<AttrEdge> edges_;
  std::map<std::pair<SyntaxId, std::string>, AttrId> ids_;
};

std::string annotated_tree_json(const ParseTree& tree, const AttributeGraph& graph);
std::string annotated_tree_dot(const ParseTree& tree, const AttributeGraph& graph);
std::string annotated_tree_text(const ParseTree& tree, const AttributeGraph& graph);
std::string attribute_graph_json(const AttributeGraph& graph);
std::string attribute_graph_dot(const AttributeGraph& graph);
std::string attribute_graph_text(const AttributeGraph& graph);

}  // namespace pl0::explain
