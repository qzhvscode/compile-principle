#include "pipeline.hpp"

#include <unordered_map>
#include <utility>

#include "../ir/translator.hpp"
#include "../lex/lexer.hpp"
#include "../lex/name_table.hpp"

namespace pl0::pipeline {
namespace {

class LexerTokenStream final : public TokenStream {
 public:
  LexerTokenStream(std::string_view source, NameTable& names, DiagSink& diags,
                   std::uint32_t file, explain::ProvRegistry& registry, std::vector<Token>& tokens)
      : lexer_(source, names, diags, file), registry_(registry), tokens_(tokens) {}

  Token next() override {
    if (!tokens_.empty() && tokens_.back().kind == TokenKind::Eof) return tokens_.back();
    auto token = lexer_.next();
    token.prov = registry_.add(Stage::Token, token.range);
    indices_.emplace(token.prov, tokens_.size());
    tokens_.push_back(token);
    return token;
  }

  std::optional<std::size_t> index(const Token& token) const {
    const auto it = indices_.find(token.prov);
    if (it == indices_.end()) return std::nullopt;
    return it->second;
  }

 private:
  Lexer lexer_;
  explain::ProvRegistry& registry_;
  std::unordered_map<ProvId, std::size_t> indices_;
  std::vector<Token>& tokens_;
};

class CollectedDiags final : public DiagSink {
 public:
  explicit CollectedDiags(std::vector<Diag>& diags) : diags_(diags) {}
  void report(Diag diag) override { diags_.push_back(std::move(diag)); }

 private:
  std::vector<Diag>& diags_;
};

}  // namespace

void record_ir_comparison(CompileResult& result, const Module& reduced) {
  result.bottom_up_equal = false;
  if (!result.module) return;
  const auto difference = ir::first_ir_difference(*result.module, reduced);
  result.bottom_up_equal = !difference;
  if (difference) {
    const auto source = result.sources.find(difference->prov);
    const auto range = source == result.sources.end() ? difference->range : source->second;
    result.violations.push_back({result.recorded_events.size(), range,
                                 "双路径翻译差异：" + difference->message});
  }
}

CompileResult compile_source(std::string_view source, ParserEngine& parser,
                             const CompileOptions& options) {
  CompileResult result;
  result.profile = options.profile;
  NameTable names;
  CollectedDiags diags(result.diags);
  ir::Translator translator(names, diags, result.registry);
  LexerTokenStream tokens(source, names, translator.diagnostics(), options.file, result.registry,
                          result.tokens);

  EventSink* sink = &translator;
  std::optional<ir::BottomUpTranslator> bottom_up;
  std::optional<explain::TeeEventSink> parallel;
  if (options.profile == Profile::Advanced) {
    if (options.record_events) result.attribute_graph.emplace();
    bottom_up.emplace(names, result.attribute_graph ? &*result.attribute_graph : nullptr);
    parallel.emplace(*sink, *bottom_up);
    sink = &*parallel;
  }
  std::optional<explain::EventRecorder> recorder;
  if (options.record_events) {
    recorder.emplace(sink, [&tokens](const Token& token) { return tokens.index(token); });
    sink = &*recorder;
  }
  std::optional<explain::EventValidator> validator;
  std::optional<explain::TeeEventSink> validated;
  if (options.validate_events) {
    validator.emplace(source, explain::EventValidationOptions{true, options.file});
    validated.emplace(*validator, *sink);
    sink = &*validated;
  }

  parser.parse(tokens, *sink, translator.diagnostics());
  auto translation = translator.finish();
  result.executable = translation.executable;
  result.module = std::move(translation.module);
  result.sources = translator.sources();
  result.ledger = translator.ledger();
  result.symbols = translator.symbols().symbols();
  result.xref = translator.symbols().xref();
  result.hidden.reserve(result.symbols.size());
  for (const auto& symbol : result.symbols) {
    result.hidden.push_back(translator.symbols().hidden(symbol.id));
  }
  if (recorder) {
    result.events_recorded = true;
    result.events_text = recorder->text();
    result.recorded_events = recorder->events();
  }
  if (validator) result.violations = validator->finish();
  bool bottom_up_finished = false;
  if (bottom_up && result.module) {
    if (const auto reduced = bottom_up->finish(); reduced) {
      bottom_up_finished = true;
      record_ir_comparison(result, *reduced);
      result.bottom_up_ledger = bottom_up->ledger();
      result.reductions = bottom_up->reductions();
    } else {
      const auto& problems = bottom_up->violations();
      result.violations.insert(result.violations.end(), problems.begin(), problems.end());
    }
  }
  if (!bottom_up_finished) result.attribute_graph.reset();
  return result;
}

}  // namespace pl0::pipeline
