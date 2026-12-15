enable_language(C)
find_package(BISON REQUIRED)
find_package(FLEX REQUIRED)

BISON_TARGET(Pl0Parser
  "${CMAKE_CURRENT_SOURCE_DIR}/pl0.y"
  "${CMAKE_CURRENT_BINARY_DIR}/pl0.tab.c"
  DEFINES_FILE "${CMAKE_CURRENT_BINARY_DIR}/pl0.tab.h")
FLEX_TARGET(Pl0Scanner
  "${CMAKE_CURRENT_SOURCE_DIR}/pl0.l"
  "${CMAKE_CURRENT_BINARY_DIR}/pl0.yy.c")
ADD_FLEX_BISON_DEPENDENCY(Pl0Scanner Pl0Parser)

add_executable(pl0_flexbison
  main.c
  ${BISON_Pl0Parser_OUTPUTS}
  ${FLEX_Pl0Scanner_OUTPUTS})
target_include_directories(pl0_flexbison PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

if(PL0_BUILD_TESTS)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME flexbison.compare
             COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/compare.py"
                     --pl0 $<TARGET_FILE:pl0> --flexbison $<TARGET_FILE:pl0_flexbison>)
    set_tests_properties(flexbison.compare PROPERTIES LABELS flexbison TIMEOUT 300)
  endif()
endif()
