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

TEST_CASE("严格源码入口：真实扫描的七条事件流逐行对齐手算基准") {
  const auto cases = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases";
  for (const char* name : {"m0/arithmetic", "m0/branch_loop", "m0/nested_call", "m0/fact_recursive",
                           "m3/textbook_s23", "m3/nested_control", "m3/nested_control/extra"}) {
    const auto path = cases / name;
    const bool extra = path.filename() == "extra";
    const auto dir = extra ? path.parent_path() : path;
    pl0::backend::StrictParser parser;
    const auto result = pl0::pipeline::compile_source(
        read_case(dir / (extra ? "extra.pl0" : "prog.pl0")), parser,
        {.profile = pl0::Profile::Advanced, .record_events = true, .validate_events = true});
    CHECK(result.executable);
    CHECK(result.violations.empty());
    CHECK(result.bottom_up_equal);
    CHECK_EQ(result.events_text,
             read_case(dir / (extra ? "extra-events.txt" : "expected-events.txt")));
  }
}
}  // namespace
