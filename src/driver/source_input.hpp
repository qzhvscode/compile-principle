#pragma once

#include <filesystem>
#include <istream>
#include <memory>

#include "../pipeline/pipeline.hpp"

namespace pl0::driver {
inline std::filesystem::path input_path(std::string_view path) {
  return std::filesystem::path(std::u8string(path.begin(), path.end()));
}

inline constexpr std::string_view kDefaultParser = "rd";
std::unique_ptr<ParserEngine> make_parser(std::string_view name = kDefaultParser);

// 运行、讲解和手算共用同一次词法扫描的解析入口。
pipeline::CompileResult compile_input(std::istream& in, ParserEngine& parser, Profile profile,
                                      bool record_events, bool complete_tokens = false);
pipeline::CompileResult compile_input(std::istream& in, std::string_view engine, Profile profile,
                                      bool record_events);
void report_diags(const std::vector<Diag>& diags, bool json);
}  // namespace pl0::driver
