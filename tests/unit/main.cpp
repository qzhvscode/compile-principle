#include <cstring>

#include "check.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
#endif
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int run = 0;
  for (const auto& c : check::registry()) {
    if (filter != nullptr && c.name.find(filter) == std::string::npos) continue;
    const int before = check::failures();
    c.fn();
    ++run;
    std::cout << (check::failures() == before ? "[通过] " : "[失败] ") << c.name << "\n";
  }
  std::cout << "\n共 " << run << " 个用例，失败断言 " << check::failures() << " 处。\n";
  return check::failures() == 0 ? 0 : 1;
}
