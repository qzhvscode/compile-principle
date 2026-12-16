# ---------- C++ 单元测试 ----------
# tests/unit/ 下每个 test_*.cpp 自动加入 pl0_unit；用 TEST_CASE 宏注册即可，无需改本文件。
file(GLOB PL0_UNIT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/unit/*.cpp")
add_executable(pl0_unit ${PL0_UNIT_SOURCES})
target_link_libraries(pl0_unit PRIVATE pl0core)
add_test(NAME unit COMMAND pl0_unit)
add_test(NAME engines.baseline COMMAND pl0_unit engines.baseline)
set_tests_properties(engines.baseline PROPERTIES LABELS engines TIMEOUT 120)

# ---------- A 前端：随机程序对拍与变异抽样 ----------
# 大规模跑（1 万程序对拍、10 万变体）由 `pl0 fuzz check/mutate` 手动或定时任务执行，
# 这里只放抽样，保证 CI 每次都能发现「四引擎不一致 / 前端在噪声输入下崩溃」的回归。
add_test(NAME fuzz.random
         COMMAND $<TARGET_FILE:pl0> fuzz check --count=300 --seed=1
         WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
add_test(NAME fuzz.mutate
         COMMAND $<TARGET_FILE:pl0> fuzz mutate tests/cases/m0/arithmetic/prog.pl0 --rounds=3000 --seed=1
         WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

set_tests_properties(fuzz.random fuzz.mutate PROPERTIES TIMEOUT 120 LABELS fuzz)

# ---------- 用例测试（合规 / 回归 / 运行时 / 错误） ----------
# 由 tests/run_cases.py 驱动：编译并运行 tests/cases/**/meta.json 描述的每个用例。
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME engines.cases
           COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/cross_engine_check.py"
                   --pl0 $<TARGET_FILE:pl0>)
  set_tests_properties(engines.cases PROPERTIES LABELS engines TIMEOUT 600 ENVIRONMENT "PYTHONUTF8=1")
  add_test(NAME cases
           COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/run_cases.py"
                   --pl0 $<TARGET_FILE:pl0>)
  # 只跑合规红线（status=active 且带 C 编号的用例）
  add_test(NAME compliance
           COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/run_cases.py"
                   --pl0 $<TARGET_FILE:pl0> --compliance-only)
  # C 参考解释器：自身单元测试；核对全部用例期望，并与 pl0 run -O0/-O1/-O2 三方差分
  add_test(NAME oracle.unit
           COMMAND Python3::Interpreter -m unittest discover -s oracle/tests -t .
           WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  add_test(NAME oracle.cases
           COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/oracle/check_cases.py"
                   --pl0 $<TARGET_FILE:pl0>)
  # C 优化收益表：只跑 opt/ 下的用例，检查脚本本身（三档输出等于期望、trace 数出的步数等于 run 报告的步数）。
  # 报告用的完整表格由 python tools/opt/gain_table.py --pl0 <pl0> 重新生成，写到 docs/report/C/evidence/。
  add_test(NAME opt.gain
           COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/opt/gain_table.py"
                   --pl0 $<TARGET_FILE:pl0> -k opt/ --out-dir "${CMAKE_CURRENT_BINARY_DIR}/opt-gain")
  set_tests_properties(oracle.unit oracle.cases opt.gain PROPERTIES ENVIRONMENT "PYTHONUTF8=1")
  # A 语言服务器端到端冒烟（真实 stdio 管道）
  add_test(NAME lsp.smoke
           COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/lsp_smoke.py"
                   --pl0 $<TARGET_FILE:pl0>)
  set_tests_properties(lsp.smoke PROPERTIES LABELS lsp TIMEOUT 60 ENVIRONMENT "PYTHONUTF8=1")
else()
  message(WARNING "未找到 Python 3，跳过用例测试（cases / compliance / oracle）。")
endif()

# D 后端运行时回归。使用与命令行相同的核心库和仓库公共指令类型。
add_executable(pl0_vm_tests backend/vm_tests.cpp)
target_link_libraries(pl0_vm_tests PRIVATE pl0core)
add_test(NAME backend.vm COMMAND pl0_vm_tests)
if(Python3_Interpreter_FOUND)
  foreach(script IN ITEMS check ir_random pipeline_cli)
    add_test(NAME backend.${script} COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/backend/${script}.py" $<TARGET_FILE:pl0>)
  endforeach()
  find_program(PL0_NODE_EXECUTABLE node)
  if(PL0_NODE_EXECUTABLE)
    add_test(NAME backend.dap COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/backend/debug_protocol.py" $<TARGET_FILE:pl0>)
    # 同时检查正常输出、出错前的输出、成功读入数和错误位置。LLVM 可用 --llvm 单独复测。
    add_test(NAME backend.differential COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/backend/differential.py" $<TARGET_FILE:pl0>)
    set_tests_properties(backend.differential PROPERTIES TIMEOUT 600 ENVIRONMENT "PYTHONUTF8=1")
    # LLVM 导出的 opaque pointers 需要较新的 Clang，用脚本在对应工具链复测。
    if(UNIX)
      find_program(PL0_CLANG_EXECUTABLE clang)
      if(PL0_CLANG_EXECUTABLE)
        execute_process(COMMAND "${PL0_CLANG_EXECUTABLE}" --version OUTPUT_VARIABLE clang_info)
        if(clang_info MATCHES "clang version ([0-9]+)" AND CMAKE_MATCH_1 GREATER_EQUAL 17)
          add_test(NAME backend.targets COMMAND Python3::Interpreter
                   "${CMAKE_CURRENT_SOURCE_DIR}/backend/targets_check.py" $<TARGET_FILE:pl0>)
        endif()
      endif()
    endif()
  endif()
  set_tests_properties(backend.check backend.ir_random backend.pipeline_cli PROPERTIES ENVIRONMENT "PYTHONUTF8=1")
  if(TEST backend.dap)
    set_tests_properties(backend.dap PROPERTIES ENVIRONMENT "PYTHONUTF8=1")
  endif()
  add_test(NAME cminus.cli COMMAND Python3::Interpreter
           "${CMAKE_CURRENT_SOURCE_DIR}/cminus_cli.py" $<TARGET_FILE:pl0>)
  set_tests_properties(cminus.cli PROPERTIES ENVIRONMENT "PYTHONUTF8=1")
endif()

# ---------- C 在线工作台 ----------
# web.server：本地服务的接口（编译、逐步轨迹、示例列表，静态文件不能跳出 web/）。
# web.vm：工作台里的 JS 解释器和 D 的虚拟机逐步核对 P、B、T 和输出（全部运行用例，-O0 和 -O2）。
if(Python3_Interpreter_FOUND)
  add_test(NAME web.server COMMAND Python3::Interpreter
           "${PROJECT_SOURCE_DIR}/web/tests/test_server.py" $<TARGET_FILE:pl0>)
  set_tests_properties(web.server PROPERTIES TIMEOUT 120 ENVIRONMENT "PYTHONUTF8=1")
endif()
find_program(PL0_NODE_EXECUTABLE node)
if(PL0_NODE_EXECUTABLE)
  add_test(NAME web.vm COMMAND "${PL0_NODE_EXECUTABLE}"
           "${PROJECT_SOURCE_DIR}/web/tests/check_vm.js" $<TARGET_FILE:pl0> --levels=0,2)
  set_tests_properties(web.vm PROPERTIES TIMEOUT 600)
  add_test(NAME web.stack COMMAND "${PL0_NODE_EXECUTABLE}"
           "${PROJECT_SOURCE_DIR}/web/tests/check_stack.js" $<TARGET_FILE:pl0>)
  set_tests_properties(web.stack PROPERTIES TIMEOUT 120)
endif()
