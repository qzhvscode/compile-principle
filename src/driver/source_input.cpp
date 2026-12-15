#include "source_input.hpp"

#include <iterator>
#include <memory>
#include <stdexcept>

#include "../backend/strict_parser.hpp"
#include "../parse/ll1_parser.hpp"
#include "../parse/opg_parser.hpp"
#include "../parse/recursive_descent.hpp"
#include "../parse/slr_parser.hpp"

namespace pl0::driver {
pipeline::CompileResult compile_input(std::istream& in, std::string_view engine, Profile profile,
                                      bool record_events, std::vector<Token>* scanned) {
  std::unique_ptr<ParserEngine> parser;
  if (engine == "strict")
    parser = std::make_unique<backend::StrictParser>(scanned);
  else if (engine == "rd-a")
    parser = std::make_unique<parse::RecursiveDescentParser>(scanned);
  else if (engine == "ll1-a")
    parser = std::make_unique<parse::LL1Parser>(scanned);
  else if (engine == "slr-a")
    parser = std::make_unique<parse::SLRParser>(scanned);
  else if (engine == "opg-a")
    parser = std::make_unique<parse::OPGParser>(scanned);
  else
    throw std::invalid_argument("公共管线可选 strict、rd-a、ll1-a、slr-a 或 opg-a");
  const std::string source{std::istreambuf_iterator<char>(in), {}};
  auto result = pipeline::compile_source(source, *parser,
                                         {.profile = profile, .record_events = record_events});
  if (result.executable && profile == Profile::Advanced && !result.bottom_up_equal)
    throw std::runtime_error(result.violations.empty() ? "两种翻译生成的中间代码不一致"
                                                       : result.violations.front().message);
  return result;
}
}  // namespace pl0::driver
