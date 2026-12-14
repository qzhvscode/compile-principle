#include "quiz.hpp"

#include "../pipeline/explain.hpp"

namespace pl0::quiz {
namespace {

namespace json = explain::json_text;

template <typename Range, typename Write>
void array(std::ostream& out, const Range& range, Write write) {
  out << '[';
  bool first = true;
  for (const auto& value : range) {
    if (!first) out << ',';
    first = false;
    write(out, value);
  }
  out << ']';
}

void strings(std::ostream& out, const std::vector<std::string>& values) {
  array(out, values, json::write_string);
}

void proof_json(std::ostream& out, const Evidence& proof) {
  out << "{\"view\":";
  json::write_string(out, proof.view);
  out << ",\"keys\":";
  strings(out, proof.keys);
  out << ",\"ranges\":";
  array(out, proof.ranges, [](std::ostream& stream, const SourceRange& range) {
    json::write_range(stream, range);
  });
  out << ",\"prov\":";
  array(out, proof.prov, [](std::ostream& stream, ProvId id) { stream << id; });
  out << '}';
}

void question_json(std::ostream& out, const Question& question) {
  out << "{\"id\":";
  json::write_string(out, question.id);
  out << ",\"kind\":";
  json::write_string(out, kind_name(question.kind));
  out << ",\"chapter\":";
  json::write_string(out, question.chapter);
  out << ",\"difficulty\":" << question.difficulty << ",\"prompt\":";
  json::write_string(out, question.prompt);
  out << ",\"excerpt\":";
  json::write_string(out, question.excerpt);
  out << ",\"form\":";
  json::write_string(out, form_name(question.form));
  out << ",\"choices\":";
  array(out, question.choices, [](std::ostream& stream, const Choice& choice) {
    stream << "{\"id\":";
    json::write_string(stream, choice.id);
    stream << ",\"text\":";
    json::write_string(stream, choice.text);
    stream << '}';
  });
  out << ",\"evidence\":";
  array(out, question.evidence, proof_json);
  out << '}';
}

}  // namespace

std::string quiz_json(const Quiz& quiz, bool include_answers) {
  auto out = json::stream();
  out << "{\"version\":1,\"profile\":\"" << profile_name(quiz.profile)
      << "\",\"quiz\":{\"seed\":" << quiz.seed << ",\"questions\":";
  array(out, quiz.questions, question_json);
  if (include_answers) {
    out << ",\"keys\":";
    array(out, quiz.keys, [](std::ostream& stream, const AnswerKey& key) {
      stream << "{\"question\":";
      json::write_string(stream, key.question);
      stream << ",\"answer\":";
      strings(stream, key.answer);
      stream << ",\"explanation\":";
      json::write_string(stream, key.explanation);
      stream << '}';
    });
  }
  out << "}}";
  return out.str();
}

std::string grade_json(const std::vector<Verdict>& verdicts, Profile profile) {
  auto out = json::stream();
  out << "{\"version\":1,\"profile\":\"" << profile_name(profile) << "\",\"grade\":";
  array(out, verdicts, [](std::ostream& stream, const Verdict& verdict) {
    stream << "{\"question\":";
    json::write_string(stream, verdict.question);
    stream << ",\"correct\":" << std::boolalpha << verdict.correct << ",\"expected\":";
    strings(stream, verdict.expected);
    stream << ",\"given\":";
    strings(stream, verdict.given);
    stream << ",\"first_mismatch\":";
    json::write_nullable(stream, verdict.first_mismatch);
    stream << ",\"explanation\":";
    json::write_string(stream, verdict.explanation);
    stream << ",\"evidence\":";
    array(stream, verdict.evidence, proof_json);
    stream << '}';
  });
  out << '}';
  return out.str();
}

std::string quiz_text(const Quiz& quiz, bool include_answers) {
  auto out = json::stream();
  for (std::size_t i = 0; i < quiz.questions.size(); ++i) {
    const auto& question = quiz.questions[i];
    out << i + 1 << ". " << question.prompt << '\n';
    if (!question.excerpt.empty()) out << question.excerpt << '\n';
    for (const auto& choice : question.choices) out << choice.id << ". " << choice.text << '\n';
    out << '\n';
  }
  if (include_answers) {
    out << "答案与解析\n";
    for (std::size_t i = 0; i < quiz.keys.size(); ++i) {
      const auto& key = quiz.keys[i];
      out << i + 1 << '.';
      for (const auto& part : key.answer) out << ' ' << part;
      out << '\n' << key.explanation << '\n';
    }
  }
  return out.str();
}

}  // namespace pl0::quiz
