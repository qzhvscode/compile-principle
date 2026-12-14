// 将 A 组的前端接入 lower_source 后，原语料和有界执行器可以继续复用。
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <stdexcept>

#include "../../src/backend/backend.hpp"
#include "../../src/backend/strict_source.hpp"
#include "../../src/vm/vm.hpp"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size > 4096) return 0;
  std::string text(reinterpret_cast<const char*>(data), size);
  std::istringstream source(text);
  try {
    std::istringstream ir(pl0::backend::lower_source(source));
    auto program = pl0::backend::compile_ir(ir);
    std::istringstream stdinData("0 1 -1 3");
    pl0::backend::VMOptions opts;
    opts.maxSteps = 512;
    opts.maxStack = 512;
    pl0::backend::VM vm(program, stdinData, opts);
    while (!vm.halted()) vm.step();
  } catch (const std::runtime_error&) {
    // 非法程序、运行时除零、限额属于可预期诊断。
  }
  return 0;
}
