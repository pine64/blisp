include(GoogleTest)

set(BLISP_CLI_DIR ${CMAKE_SOURCE_DIR}/tools/blisp/src)
set(FILE_PARSERS_DIR ${BLISP_CLI_DIR}/file_parsers)
set(FILE_PARSER_SOURCES
        ${FILE_PARSERS_DIR}/bin/bin_file.c
        ${FILE_PARSERS_DIR}/dfu/dfu_file.c
        ${FILE_PARSERS_DIR}/dfu/dfu_crc.c
        ${FILE_PARSERS_DIR}/hex/hex_file.c
        ${FILE_PARSERS_DIR}/parse_file.c
        ${FILE_PARSERS_DIR}/get_file_contents.c)

# add_blisp_cli_test(x sources...) builds test_x.cpp and the sources into the
# executable x_test
function(add_blisp_cli_test name)
    add_executable(${name} test_${name}.cpp ${ARGN})
    set_target_properties(${name} PROPERTIES OUTPUT_NAME ${name}_test)
    target_include_directories(${name} PRIVATE
            ${BLISP_CLI_DIR}
            ${FILE_PARSERS_DIR}
            ${FILE_PARSERS_DIR}/bin
            ${FILE_PARSERS_DIR}/dfu
            ${FILE_PARSERS_DIR}/hex)
    target_link_libraries(${name} PRIVATE blisp_fake_serial GTest::GTest)
    gtest_discover_tests(${name})
endfunction()

add_blisp_cli_test(parse_file ${FILE_PARSER_SOURCES})
add_blisp_cli_test(flash_layout ${BLISP_CLI_DIR}/flash_layout.c)

# argtable3 is only available when the CLI is built
if(BLISP_BUILD_CLI)
    add_blisp_cli_test(write_command
            ${BLISP_CLI_DIR}/cmd/write.c
            ${BLISP_CLI_DIR}/flash_layout.c
            ${FILE_PARSER_SOURCES})
    add_blisp_cli_test(read_command ${BLISP_CLI_DIR}/cmd/read.c)
    target_compile_features(read_command PRIVATE cxx_std_17)
    add_blisp_cli_test(iot_command ${BLISP_CLI_DIR}/cmd/iot.c
            ${FILE_PARSERS_DIR}/get_file_contents.c)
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
