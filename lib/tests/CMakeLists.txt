include(GoogleTest)

# The library built against fake_serial_port instead of libserialport
add_library(blisp_fake_serial STATIC ${BLISP_CORE_SOURCES} fake_serial_port.cpp)
target_include_directories(blisp_fake_serial PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/lib
        ${CMAKE_SOURCE_DIR}/include
        $<TARGET_PROPERTY:libblisp_obj,INCLUDE_DIRECTORIES>)

function(add_blisp_lib_test name)
    add_executable(${name} test_${name}.cpp)
    set_target_properties(${name} PROPERTIES OUTPUT_NAME ${name}_test)
    target_link_libraries(${name} PRIVATE blisp_fake_serial GTest::GTest)
    gtest_discover_tests(${name})
endfunction()

# add_blisp_lib_test(x) builds test_x.cpp into the executable x_test
add_blisp_lib_test(blisp_protocol)
