include(GoogleTest)

add_executable(flash_config_file_test
        test_flash_config_file.cpp
        ../flash_config_file.c)
target_link_libraries(flash_config_file_test PRIVATE GTest::GTest)
target_include_directories(flash_config_file_test PRIVATE
        ..
        ${CMAKE_SOURCE_DIR}/include)
target_compile_definitions(flash_config_file_test PRIVATE
        "SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
gtest_discover_tests(flash_config_file_test)

# blisp_common_prepare_flash with the fake serial port of lib/tests
add_executable(prepare_flash_test
        test_prepare_flash.cpp
        ../flash_config_file.c
        ${CMAKE_SOURCE_DIR}/tools/blisp/src/common.c)
target_link_libraries(prepare_flash_test PRIVATE blisp_fake_serial GTest::GTest)
target_include_directories(prepare_flash_test PRIVATE
        ..
        ${CMAKE_SOURCE_DIR}/tools/blisp/src)
if(NOT BLISP_USE_SYSTEM_LIBRARIES)
    target_include_directories(prepare_flash_test PRIVATE
            ${CMAKE_SOURCE_DIR}/vendor/argtable3/src)
endif()
target_compile_definitions(prepare_flash_test PRIVATE
        "SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
gtest_discover_tests(prepare_flash_test)
