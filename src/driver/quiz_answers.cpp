#include "quiz_answers.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <utility>

namespace pl0::driver {
namespace {
class AnswersReader {
 public:
  explicit AnswersReader(std::string_view text) : rest(text) {}

  std::map<std::string, std::vector<std::string>> read() {
    std::map<std::string, std::vector<std::string>> answers;
    expect('{');
    if (!take('}')) {
      do {
        auto id = string();
        expect(':');
        std::vector<std::string> values;
        if (take('[')) {
          if (!take(']')) {
            do {
              values.push_back(string());
            } while (take(','));
            expect(']');
          }
        } else {
          values.push_back(string());
        }
        if (!answers.emplace(id, std::move(values)).second)
          throw std::invalid_argument("重复的作答题号 " + id);
      } while (take(','));
      expect('}');
    }
    if (rest.find_first_not_of(" \t\r\n") != rest.npos) invalid();
    return answers;
  }

 private:
  std::string_view rest;

  [[noreturn]] static void invalid() {
    throw std::invalid_argument("作答 JSON 应为 {\"题号\":[\"答案\"]}");
  }
  bool take(char expected) {
    rest.remove_prefix(std::min(rest.find_first_not_of(" \t\r\n"), rest.size()));
    if (rest.empty() || rest.front() != expected) return false;
    rest.remove_prefix(1);
    return true;
  }
  void expect(char c) {
    if (!take(c)) invalid();
  }
  unsigned hex4() {
    if (rest.size() < 4) invalid();
    unsigned code = 0;
    const auto [end, ec] = std::from_chars(rest.data(), rest.data() + 4, code, 16);
    if (ec != std::errc{} || end != rest.data() + 4) invalid();
    rest.remove_prefix(4);
    return code;
  }
  void unicode(std::string& out) {
    auto c = hex4();
    if (c >= 0xd800 && c <= 0xdbff) {
      if (!rest.starts_with("\\u")) invalid();
      rest.remove_prefix(2);
      const auto low = hex4();
      if (low < 0xdc00 || low > 0xdfff) invalid();
      c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
    } else if (c >= 0xdc00 && c <= 0xdfff) {
      invalid();
    }
    if (c < 0x80) {
      out += static_cast<char>(c);
      return;
    }
    const auto shift = c < 0x800 ? 6 : c < 0x10000 ? 12 : 18;
    const unsigned lead = shift == 6 ? 0xc0 : shift == 12 ? 0xe0 : 0xf0;
    out += static_cast<char>(lead | (c >> shift));
    for (int i = shift - 6; i >= 0; i -= 6) out += static_cast<char>(0x80 | ((c >> i) & 0x3f));
  }
  std::string string() {
    expect('"');
    std::string out;
    while (!rest.empty()) {
      char c = rest.front();
      rest.remove_prefix(1);
      if (c == '"') return out;
      if (static_cast<unsigned char>(c) < 0x20) invalid();
      if (c == '\\') {
        if (rest.empty()) invalid();
        c = rest.front();
        rest.remove_prefix(1);
        switch (c) {
          case '"':
          case '\\':
          case '/': break;
          case 'b': c = '\b'; break;
          case 'f': c = '\f'; break;
          case 'n': c = '\n'; break;
          case 'r': c = '\r'; break;
          case 't': c = '\t'; break;
          case 'u': unicode(out); continue;
          default: invalid();
        }
      }
      out += c;
    }
    invalid();
  }
};
}  // namespace

std::map<std::string, std::vector<std::string>> read_quiz_answers(std::string_view text) {
  if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
  return AnswersReader(text).read();
}
}  // namespace pl0::driver
