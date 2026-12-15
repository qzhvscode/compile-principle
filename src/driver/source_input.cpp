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
namespace {

// tokens 视图需要词法全文。解析提前结束时，继续读取原流以保留单一溯源编号。
class CompleteTokens final : public ParserEngine {
 public:
  explicit CompleteTokens(ParserEngine& parser) : parser_(parser) {}

  void parse(TokenStream& stream, EventSink& sink, DiagSink& diags) override {
    parser_.parse(stream, sink, diags);
    while (stream.next().kind != TokenKind::Eof) {}
  }

 private:
  ParserEngine& parser_;
};

}  // namespace

SourceLang detect_lang(std::string_view path, std::string_view flag) {
  if (!flag.empty()) {
    if (flag == "cminus") return SourceLang::CMinus;
    if (flag == "pl0") return SourceLang::Pl0;
    throw std::invalid_argument("未知语言 " + std::string(flag) + "，可选 pl0 或 cminus");
  }
  return input_path(path).extension() == ".cm" ? SourceLang::CMinus : SourceLang::Pl0;
}

std::unique_ptr<ParserEngine> make_parser(std::string_view name) {
  if (name == "rd" || name == "rd-a") return std::make_unique<parse::RecursiveDescentParser>();
  if (name == "ll1" || name == "ll1-a") return std::make_unique<parse::LL1Parser>();
  if (name == "slr" || name == "slr-a") return std::make_unique<parse::SLRParser>();
  if (name == "opg" || name == "opg-a") return std::make_unique<parse::OPGParser>();
  if (name == "strict") return std::make_unique<backend::StrictParser>();
  if (name == "demo") throw std::invalid_argument("demo 独立演示不提供公共前端视图");
  throw std::invalid_argument("未知解析器 " + std::string(name) +
      "。可选 rd、ll1、slr、opg、strict、rd-a、ll1-a、slr-a、opg-a，独立演示使用 demo");
}

pipeline::CompileResult compile_input(std::istream& in, ParserEngine& parser, Profile profile,
                                      bool record_events, bool complete_tokens) {
  const std::string source{std::istreambuf_iterator<char>(in), {}};
  CompleteTokens complete(parser);
  ParserEngine& engine = complete_tokens ? complete : parser;
  auto result = pipeline::compile_source(source, engine,
                                         {.profile = profile, .record_events = record_events});
  if (result.executable && profile == Profile::Advanced && !result.bottom_up_equal)
    throw std::runtime_error(result.violations.empty() ? "两种翻译生成的中间代码不一致"
                                                       : result.violations.front().message);
  return result;
}

pipeline::CompileResult compile_input(std::istream& in, std::string_view engine, Profile profile,
                                      bool record_events) {
  auto parser = make_parser(engine);
  return compile_input(in, *parser, profile, record_events);
}

pipeline::CompileResult compile_cminus_input(std::istream& in,
                                             const pipeline::CompileOptions& options) {
  const std::string source{std::istreambuf_iterator<char>(in), {}};
  return pipeline::compile_cminus(source, options);
}

}  // namespace pl0::driver
