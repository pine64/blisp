include(GoogleTest)

# The library built against fake_serial_port instead of libserialport
add_library(blisp_fake_serial STATIC ${BLISP_CORE_SOURCES} fake_serial_port.cpp)
target_include_directories(blisp_fake_serial PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/lib
        ${CMAKE_SOURCE_DIR}/lib/firmware
        ${CMAKE_SOURCE_DIR}/include
        $<TARGET_PROPERTY:libblisp_obj,INCLUDE_DIRECTORIES>)

# Redirect sleeping and the clock only in the test build of blisp.c.
set_source_files_properties(${CMAKE_SOURCE_DIR}/lib/blisp.c PROPERTIES
        COMPILE_DEFINITIONS
        "sleep_ms=fake_sleep_ms;blisp_monotonic_ms=fake_monotonic_ms")

function(add_blisp_lib_test name)
    add_executable(${name} test_${name}.cpp)
    set_target_properties(${name} PROPERTIES OUTPUT_NAME ${name}_test)
    target_link_libraries(${name} PRIVATE blisp_fake_serial GTest::GTest)
    target_compile_definitions(${name} PRIVATE
            "SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    gtest_discover_tests(${name})
endfunction()

# add_blisp_lib_test(x) builds test_x.cpp into the executable x_test
add_blisp_lib_test(bin_file)
add_blisp_lib_test(bl808_flash)
add_blisp_lib_test(blisp_protocol)
add_blisp_lib_test(dfu_file)
add_blisp_lib_test(firmware)
add_blisp_lib_test(flash_config_file)
add_blisp_lib_test(flash_layout)
add_blisp_lib_test(flash_program)
add_blisp_lib_test(flash_read)
add_blisp_lib_test(hex_file)
add_blisp_lib_test(parse_file)
add_blisp_lib_test(ports)
add_blisp_lib_test(session)
add_blisp_lib_test(session_firmware)
add_test(NAME session_firmware_suite COMMAND session_firmware
        --gtest_repeat=2 --gtest_shuffle --gtest_random_seed=1)
add_blisp_lib_test(sha256)
add_blisp_lib_test(verify)
add_blisp_lib_test(public_headers)
