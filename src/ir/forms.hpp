#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/quad.hpp"

namespace pl0::ir {

struct FormArg {
  enum class Kind { None, Const, Sym, Ref, Target } kind = Kind::None;
  std::int64_t value = 0;
  auto operator<=>(const FormArg&) const = default;
};

struct Triple {
  std::string_view op;
  std::array<FormArg, 2> args;
  std::size_t quad;
  std::optional<std::int64_t> temp;
};

struct TripleOrigin {
  std::size_t quad;
  std::optional<std::int64_t> temp;
  std::array<std::optional<std::int64_t>, 2> refs;
};

struct IndirectCode {
  std::vector<Triple> table;
  std::vector<std::size_t> order;
  std::vector<TripleOrigin> origins;
};

struct PostfixWord {
  FormArg arg;
  std::string_view op;
};

struct PostfixGroup {
  std::size_t quad;
  std::vector<PostfixWord> words;
};

template <typename Code>
struct FormFunction {
  SymId proc;
  std::int32_t level;
  Code code;
};

using Triples = std::vector<FormFunction<std::vector<Triple>>>;
using IndirectTriples = std::vector<FormFunction<IndirectCode>>;
using Postfix = std::vector<FormFunction<std::vector<PostfixGroup>>>;

/// 三种转换均接收 B 侧未优化 Module，操作数不含 C 侧引入的 Label。
Triples to_triples(const Module& module);
IndirectTriples to_indirect(const Module& module);
Postfix to_postfix(const Module& module);

std::string triples_text(const Triples& functions);
std::string indirect_triples_text(const IndirectTriples& functions);
std::string postfix_text(const Postfix& functions);

std::string triples_json(const Module& module);
std::string indirect_triples_json(const Module& module);
std::string postfix_json(const Module& module);

}  // namespace pl0::ir
