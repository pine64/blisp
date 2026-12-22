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
