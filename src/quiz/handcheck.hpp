#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "quiz.hpp"

namespace pl0::quiz {

enum class CheckStatus { Ok, Mismatch, Missing, Extra };

struct HandcheckItem {
  std::string item;
  CheckStatus status;
  std::string expected;
  std::string given;
  std::string explanation;
  std::vector<Evidence> evidence;
};

struct HandcheckReport {
  Profile profile = Profile::Basic;
  std::size_t total = 0;
  std::size_t ok_count = 0;
  bool passed = false;
  std::optional<std::string> first_error;
  std::vector<HandcheckItem> items;
};

struct HandcheckOptions {
  std::optional<std::uint32_t> base;
  bool bottom_up = false;
};

struct Checker {
  std::string name;
  std::function<HandcheckReport(std::string_view answer, const pipeline::CompileResult&)> check;
};

class CheckerRegistry {
 public:
  explicit CheckerRegistry(const HandcheckOptions& options = {});
  void register_checker(Checker checker);
  const Checker* find_checker(std::string_view name) const;
  std::vector<std::string> list_checkers() const;
  HandcheckReport check(std::string_view name, std::string_view answer,
                         const pipeline::CompileResult& result) const;

 private:
  std::map<std::string, Checker, std::less<>> checkers_;
};

HandcheckReport handcheck(std::string_view what, std::string_view answer,
                          const pipeline::CompileResult& result, const HandcheckOptions& options = {});
std::string handcheck_json(const HandcheckReport& report);
std::string handcheck_text(const HandcheckReport& report);

}  // namespace pl0::quiz
