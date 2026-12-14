#include <array>
#include <locale>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/explain/prov_registry.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::explain;

SourceRange span_at(std::uint32_t line, std::uint32_t offset = 0) {
  return {0, {line, 2, offset}, {line, 3, offset + 1}};
}

void rejects(auto operation, std::string_view detail) {
  try {
    operation();
    CHECK(false);
  } catch (const std::logic_error& error) {
    CHECK(std::string_view{error.what()}.find(detail) != std::string_view::npos);
  }
}

TEST_CASE("溯源：连续编号、访问边界和父节点去重") {
  ProvRegistry registry;
  CHECK(!registry.contains(0));
  CHECK(!registry.contains(1));
  CHECK(registry.records().empty());
  CHECK_EQ(registry.add(Stage::Source, span_at(1)), 1U);
  CHECK_EQ(registry.add(Stage::Token, span_at(2), std::array<ProvId, 1>{1}), 2U);
  CHECK_EQ(registry.add(Stage::Parse, std::nullopt, std::array<ProvId, 4>{2, 1, 2, 1}), 3U);
  const auto& record = registry.at(3);
  CHECK_EQ(record.id, 3U);
  CHECK(record.stage == Stage::Parse);
  CHECK(!record.range);
  CHECK((record.parents == std::vector<ProvId>{2, 1}));
  CHECK(registry.contains(1));
  CHECK(registry.contains(3));
  CHECK(!registry.contains(4));
  CHECK_EQ(registry.size(), 3U);
  CHECK_EQ(registry.records().size(), 3U);
  CHECK_EQ(registry.records()[0].id, 1U);
  rejects([&] { registry.at(0); }, "未知溯源");
  rejects([&] { registry.ancestors(4); }, "未知溯源");
  rejects([&] { registry.source_of(0); }, "未知溯源");
}

TEST_CASE("溯源：非法父节点不改变记录或后继编号") {
  ProvRegistry registry;
  registry.add(Stage::Token, span_at(1));
  const auto before = prov_json(registry);
  rejects([&] { registry.add(Stage::Parse, std::nullopt, std::array<ProvId, 2>{1, 0}); },
          "不能为 0");
  rejects([&] { registry.add(Stage::Parse, std::nullopt, std::array<ProvId, 2>{1, 2}); },
          "尚未登记");
  rejects([&] { registry.add(static_cast<Stage>(255), std::nullopt); }, "未知溯源阶段");
  CHECK_EQ(registry.size(), 1U);
  CHECK_EQ(prov_json(registry), before);
  CHECK_EQ(registry.add(Stage::Quad, std::nullopt), 2U);
}

TEST_CASE("溯源：祖先升序去重，位置搜索采用广度及父节点顺序") {
  ProvRegistry registry;
  const auto old = registry.add(Stage::Token, span_at(4, 100));
  const auto far = registry.add(Stage::Parse, std::nullopt, std::array{old});
  const auto left = registry.add(Stage::Quad, span_at(8, 200), std::array{far});
  const auto right = registry.add(Stage::Quad, span_at(9, 300), std::array{far});
  const auto tie = registry.add(Stage::Opt, std::nullopt, std::array{right, left});
  const auto near = registry.add(Stage::Opt, std::nullopt, std::array{far, left});
  const auto empty = registry.add(Stage::Source, std::nullopt);
  const auto empty_child = registry.add(Stage::Run, std::nullopt, std::array{empty});
  CHECK((registry.ancestors(tie) == std::vector<ProvId>{old, far, left, right}));
  CHECK(registry.ancestors(empty).empty());
  const auto from_left = registry.source_of(left);
  CHECK(from_left.has_value());
  if (from_left) CHECK_EQ(from_left->begin.offset, 200U);
  const auto from_tie = registry.source_of(tie);
  CHECK(from_tie.has_value());
  if (from_tie) CHECK_EQ(from_tie->begin.offset, 300U);
  const auto from_near = registry.source_of(near);
  CHECK(from_near.has_value());
  if (from_near) CHECK_EQ(from_near->begin.offset, 200U);
  CHECK(!registry.source_of(empty_child));
  const auto map = registry.source_map();
  CHECK_EQ(map.size(), 3U);
  CHECK_EQ(map.at(old).begin.line, 4U);
  CHECK(!map.contains(tie));
}

TEST_CASE("溯源：移动构造和赋值保留 DAG 并继续连续编号") {
  ProvRegistry first;
  first.add(Stage::Source, span_at(1));
  ProvRegistry second(std::move(first));
  CHECK_EQ(second.add(Stage::Token, span_at(2), std::array<ProvId, 1>{1}), 2U);
  ProvRegistry third;
  third.add(Stage::Wasm, std::nullopt);
  third = std::move(second);
  CHECK_EQ(third.at(1).id, 1U);
  CHECK(third.at(1).stage == Stage::Source);
  CHECK((third.ancestors(2) == std::vector<ProvId>{1}));
  CHECK_EQ(third.add(Stage::PCode, std::nullopt, std::array<ProvId, 1>{2}), 3U);
}

class GroupedDigits final : public std::numpunct<char> {
  char do_thousands_sep() const override { return ','; }
  std::string do_grouping() const override { return "\3"; }
};

TEST_CASE("溯源：JSON 快照包含位置、空值、多父节点和固定数字格式") {
  struct RestoreLocale {
    std::locale saved = std::locale();
    ~RestoreLocale() { std::locale::global(saved); }
  } restore;
  std::locale::global(std::locale(std::locale::classic(), new GroupedDigits));
  ProvRegistry registry;
  CHECK_EQ(prov_json(registry), "[]");
  registry.add(Stage::Token, span_at(1234, 2345));
  registry.add(Stage::Parse, std::nullopt, std::array<ProvId, 1>{1});
  registry.add(Stage::Quad, std::nullopt, std::array<ProvId, 2>{2, 1});
  CHECK_EQ(
      prov_json(registry),
      R"([{"id":1,"stage":"token","range":{"file":0,"begin":{"line":1234,"col":2,"offset":2345},)"
      R"("end":{"line":1234,"col":3,"offset":2346}},"parents":[]},)"
      R"({"id":2,"stage":"parse","range":null,"parents":[1]},)"
      R"({"id":3,"stage":"quad","range":null,"parents":[2,1]}])");
}

}  // namespace
