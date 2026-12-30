include(GoogleTest)

set(BLISP_CLI_DIR ${CMAKE_SOURCE_DIR}/tools/blisp/src)

# add_blisp_cli_test(x sources...) builds test_x.cpp and the sources into the
# executable x_test
function(add_blisp_cli_test name)
    add_executable(${name} test_${name}.cpp ${ARGN})
    set_target_properties(${name} PROPERTIES OUTPUT_NAME ${name}_test)
    target_include_directories(${name} PRIVATE
            ${BLISP_CLI_DIR})
    target_link_libraries(${name} PRIVATE blisp_fake_serial GTest::GTest)
    gtest_discover_tests(${name})
endfunction()

# blisp_common_prepare_flash only needs the declarations of argtable3
add_blisp_cli_test(prepare_flash ${BLISP_CLI_DIR}/common.c)
target_compile_definitions(prepare_flash PRIVATE
        "SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
if(NOT BLISP_USE_SYSTEM_LIBRARIES)
    target_include_directories(prepare_flash PRIVATE
            ${CMAKE_SOURCE_DIR}/vendor/argtable3/src)
endif()

# argtable3 is only available when the CLI is built
if(BLISP_BUILD_CLI)
    add_blisp_cli_test(write_command ${BLISP_CLI_DIR}/cmd/write.c)
    add_blisp_cli_test(read_command ${BLISP_CLI_DIR}/cmd/read.c)
    target_compile_features(read_command PRIVATE cxx_std_17)
    add_blisp_cli_test(iot_command ${BLISP_CLI_DIR}/cmd/iot.c)
    foreach(command IN ITEMS write read iot)
        target_link_libraries(${command}_command PRIVATE argtable3::argtable3)
        if(NOT BLISP_USE_SYSTEM_LIBRARIES)
            target_include_directories(${command}_command PRIVATE
                    ${CMAKE_SOURCE_DIR}/vendor/argtable3/src)
        endif()
        add_test(NAME cli_invalid_${command}
                 COMMAND blisp ${command} --invalid-option)
        set_tests_properties(cli_invalid_${command} PROPERTIES WILL_FAIL TRUE)
    endforeach()
endif()
