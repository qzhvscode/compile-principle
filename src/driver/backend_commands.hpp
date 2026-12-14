#pragma once
#include <string>
#include <string_view>
#include <vector>
int run_backend_command(std::string_view command, const std::vector<std::string>& args);
