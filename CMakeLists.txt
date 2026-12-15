cmake_minimum_required(VERSION 3.20)

project(pl0-lens
  VERSION 0.0.1
  DESCRIPTION "PL/0 Lens: 可解释、可验证、可交互的 PL/0 编译系统"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# 所有可执行文件统一输出到 build/bin（$<0:> 阻止多配置生成器再追加 Debug/Release 子目录）
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<0:>")

option(PL0_WERROR      "把警告当错误（CI 打开）"            OFF)
option(PL0_SANITIZE    "启用 AddressSanitizer + UBSan（GCC/Clang）" OFF)
option(PL0_BUILD_TESTS "构建单元测试与用例测试"              ON)
option(PL0_FLEX_BISON  "构建 Flex/Bison 对照前端（Linux CI）" OFF)

# ---------- 公共编译选项 ----------
add_library(pl0_options INTERFACE)
if(MSVC)
  target_compile_options(pl0_options INTERFACE /W4 /utf-8 /permissive-)
  if(PL0_WERROR)
    target_compile_options(pl0_options INTERFACE /WX)
  endif()
else()
  target_compile_options(pl0_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow)
  if(PL0_WERROR)
    target_compile_options(pl0_options INTERFACE -Werror)
  endif()
  if(PL0_SANITIZE)
    target_compile_options(pl0_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(pl0_options INTERFACE -fsanitize=address,undefined)
  endif()
endif()

# ---------- libpl0：编译器核心（所有阶段） ----------
# src/ 下除 driver/ 以外的所有 .cpp 自动进入 libpl0。
# 新增源文件不需要改这个文件，避免四个人同时改 CMakeLists 产生冲突。
file(GLOB_RECURSE PL0_CORE_SOURCES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/*.cpp")
list(FILTER PL0_CORE_SOURCES EXCLUDE REGEX "/src/driver/")

add_library(pl0core STATIC ${PL0_CORE_SOURCES})
target_include_directories(pl0core PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_compile_definitions(pl0core PUBLIC PL0_VERSION="${PROJECT_VERSION}")
target_link_libraries(pl0core PUBLIC pl0_options)

# ---------- pl0：命令行总入口 ----------
file(GLOB_RECURSE PL0_DRIVER_SOURCES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/driver/*.cpp")
add_executable(pl0 ${PL0_DRIVER_SOURCES})
target_link_libraries(pl0 PRIVATE pl0core)
if(WIN32)
  target_link_libraries(pl0 PRIVATE shell32)  # 读取 Windows 的 Unicode 命令行
endif()

# ---------- 测试 ----------
if(PL0_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(PL0_FLEX_BISON)
  add_subdirectory(tools/flexbison)
endif()
