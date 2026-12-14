# ---------- C++ 单元测试 ----------
# tests/unit/ 下每个 test_*.cpp 自动加入 pl0_unit；用 TEST_CASE 宏注册即可，无需改本文件。
file(GLOB PL0_UNIT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/unit/*.cpp")
add_executable(pl0_unit ${PL0_UNIT_SOURCES})
target_link_libraries(pl0_unit PRIVATE pl0core)
add_test(NAME unit COMMAND pl0_unit)

# ---------- 用例测试（合规 / 回归 / 运行时 / 错误） ----------
# 由 tests/run_cases.py 驱动：编译并运行 tests/cases/**/meta.json 描述的每个用例。
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME cases
           COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/run_cases.py"
                   --pl0 $<TARGET_FILE:pl0>)
  # 只跑合规红线（status=active 且带 C 编号的用例）
  add_test(NAME compliance
           COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/run_cases.py"
                   --pl0 $<TARGET_FILE:pl0> --compliance-only)
else()
  message(WARNING "未找到 Python 3，跳过用例测试（cases / compliance）。")
endif()
