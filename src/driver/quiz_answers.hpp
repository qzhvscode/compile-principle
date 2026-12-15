#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pl0::driver {
// 提交格式是题号到答案数组的 JSON 对象；单项答案也可直接写字符串。
std::map<std::string, std::vector<std::string>> read_quiz_answers(std::string_view text);
}  // namespace pl0::driver
