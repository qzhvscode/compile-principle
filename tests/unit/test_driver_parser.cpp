#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "../../src/backend/strict_parser.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "check.hpp"

namespace {
std::string read_case(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("无法打开基准文件 " + path.string());
  return {std::istreambuf_iterator<char>{in}, {}};
}

TEST_CASE("严格源码入口：真实扫描的事件流逐行对齐手算基准") {
  const auto cases = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases";
  int checked = 0;
  for (const auto& file : std::filesystem::recursive_directory_iterator(cases)) {
    const auto& path = file.path();
    const auto chapter = path.lexically_relative(cases).begin()->string();
    if (chapter != "m0" && chapter != "m3" && chapter != "m6") continue;
    const bool extra = path.filename() == "extra-events.txt";
    if (!extra && path.filename() != "expected-events.txt") continue;
    pl0::backend::StrictParser parser;
    const auto result = pl0::pipeline::compile_source(
        read_case(path.parent_path() / (extra ? "extra.pl0" : "prog.pl0")), parser,
        {.profile = pl0::Profile::Advanced, .record_events = true, .validate_events = true});
    CHECK(result.executable);
    CHECK(result.violations.empty());
    CHECK(result.bottom_up_equal);
    CHECK_EQ(result.events_text, read_case(path));
    ++checked;
  }
  CHECK(checked >= 7);
}
}  // namespace
