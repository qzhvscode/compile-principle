#pragma once

#include <filesystem>
#include <istream>
#include <memory>

#include "../pipeline/cminus.hpp"
#include "../pipeline/pipeline.hpp"

namespace pl0::driver {
inline std::filesystem::path input_path(std::string_view path) {
  return std::filesystem::path(std::u8string(path.begin(), path.end()));
}

enum class SourceLang { Pl0, CMinus };
/// 按 --lang 优先、否则按扩展名（.cm 为 C−，其余为 PL/0）识别源语言；非法 --lang 抛 std::invalid_argument。
SourceLang detect_lang(std::string_view path, std::string_view flag = {});

inline constexpr std::string_view kDefaultParser = "rd";
std::unique_ptr<ParserEngine> make_parser(std::string_view name = kDefaultParser);

// 运行、讲解和手算共用同一次词法扫描的解析入口。
pipeline::CompileResult compile_input(std::istream& in, ParserEngine& parser, Profile profile,
                                      bool record_events, bool complete_tokens = false);
pipeline::CompileResult compile_input(std::istream& in, std::string_view engine, Profile profile,
                                      bool record_events);
pipeline::CompileResult compile_cminus_input(std::istream& in,
                                             const pipeline::CompileOptions& options = {});
void report_diags(const std::vector<Diag>& diags, bool json);
}  // namespace pl0::driver
