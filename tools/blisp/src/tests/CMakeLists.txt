include(GoogleTest)

set(BLISP_CLI_DIR ${CMAKE_SOURCE_DIR}/tools/blisp/src)

# add_blisp_cli_test(x) builds test_x_command.cpp, cmd/x.c and their shared code
# into the executable x_command_test
function(add_blisp_cli_test command)
    set(name ${command}_command)
    add_executable(${name} test_${name}.cpp
            ${BLISP_CLI_DIR}/cmd/${command}.c
            ${BLISP_CLI_DIR}/common.c)
    set_target_properties(${name} PROPERTIES OUTPUT_NAME ${name}_test)
    target_compile_features(${name} PRIVATE cxx_std_17)
    target_compile_definitions(${name} PRIVATE
            "SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_include_directories(${name} PRIVATE
            ${BLISP_CLI_DIR})
    target_link_libraries(${name} PRIVATE
            blisp_fake_serial argtable3::argtable3 GTest::GTest)
    if(NOT BLISP_USE_SYSTEM_LIBRARIES)
        target_include_directories(${name} PRIVATE
                ${CMAKE_SOURCE_DIR}/vendor/argtable3/src)
    endif()
    gtest_discover_tests(${name})
    add_test(NAME cli_invalid_${command}
             COMMAND blisp ${command} --invalid-option)
    set_tests_properties(cli_invalid_${command} PROPERTIES WILL_FAIL TRUE)
endfunction()

# argtable3 is only available when the CLI is built
if(BLISP_BUILD_CLI)
    add_blisp_cli_test(write)
    add_blisp_cli_test(read)
    add_blisp_cli_test(iot)
endif()
