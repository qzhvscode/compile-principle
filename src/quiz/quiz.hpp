#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/profile.hpp"
#include "pl0/prov.hpp"
#include "pl0/source.hpp"

namespace pl0::pipeline {
struct CompileResult;
}

namespace pl0::quiz {

enum class QuestionKind {
  LevelDiff,
  FrameLayout,
  BackpatchTarget,
  BackpatchOrder,
  Postfix,
  Triples,
  IndirectOrder,
  SemanticRule,
  AttributeValue,
  AttributeDependency,
  ExplainChain,
};
enum class AnswerForm { Single, Multiple, Integer, Sequence, Text };

struct Choice { std::string id; std::string text; };

struct Evidence {
  std::string view;
  std::vector<std::string> keys;
  std::vector<SourceRange> ranges;
  std::vector<ProvId> prov;
};

struct Question {
  std::string id;
  QuestionKind kind;
  std::string chapter;
  int difficulty = 1;
  std::string prompt;
  std::string excerpt;
  AnswerForm form;
  std::vector<Choice> choices;
  std::vector<Evidence> evidence;
};

struct AnswerKey {
  std::string question;
  std::vector<std::string> answer;
  std::string explanation;
  // 只供文本判题使用，不序列化到题面。
  std::map<std::string, std::string> aliases;
};

struct Quiz {
  std::uint64_t seed = 1;
  Profile profile = Profile::Basic;
  std::vector<Question> questions;
  std::vector<AnswerKey> keys;
};

struct QuizOptions {
  std::uint64_t seed = 1;
  std::size_t count = 10;
  std::vector<QuestionKind> kinds;
  int min_difficulty = 1;
  int max_difficulty = 3;
};

struct Verdict {
  std::string question;
  bool correct = false;
  std::vector<std::string> expected;
  std::vector<std::string> given;
  std::optional<std::size_t> first_mismatch;
  std::string explanation;
  std::vector<Evidence> evidence;
};

std::string_view kind_name(QuestionKind kind);
std::string_view form_name(AnswerForm form);
Quiz generate_quiz(const pipeline::CompileResult& result, const QuizOptions& options = {});
std::vector<Verdict> grade(const Quiz& quiz,
                           const std::map<std::string, std::vector<std::string>>& answers);
std::string quiz_json(const Quiz& quiz, bool include_answers = false);
std::string grade_json(const std::vector<Verdict>& verdicts, Profile profile = Profile::Basic);
std::string quiz_text(const Quiz& quiz, bool include_answers = true);

}  // namespace pl0::quiz
