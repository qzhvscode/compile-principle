execute_process(COMMAND "${PL0}" run "${SOURCE}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE diagnostic
    OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT status EQUAL 0 OR NOT output STREQUAL "7" OR NOT diagnostic STREQUAL "")
    message(FATAL_ERROR "Expected stdout 7 and no diagnostics. Got '${output}' with status '${status}': ${diagnostic}")
endif()
