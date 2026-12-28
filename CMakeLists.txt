cmake_minimum_required(VERSION 3.16)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
# set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
project(blisp C)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 11)

option(BLISP_BUILD_CLI "Build CLI Tool" OFF)
option(BLISP_USE_SYSTEM_LIBRARIES "Use system-installed libraries" "${CMAKE_USE_SYSTEM_LIBRARIES}")
option(COMPILE_TESTS "Compile the tests" OFF)

# Library sources without libserialport, which lib/tests replaces with a fake
set(BLISP_CORE_SOURCES
        ${CMAKE_SOURCE_DIR}/lib/blisp.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_context.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_easy.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_firmware.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_flash_info.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_flash_program.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_flash_read.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_ports.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_session.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_sha256.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_util.c
        ${CMAKE_SOURCE_DIR}/lib/blisp_verify.c
        ${CMAKE_SOURCE_DIR}/lib/chip/bl808_flash.c
        ${CMAKE_SOURCE_DIR}/lib/chip/bl808_flash_table.c
        ${CMAKE_SOURCE_DIR}/lib/chip/blisp_chip_bl60x.c
        ${CMAKE_SOURCE_DIR}/lib/chip/blisp_chip_bl70x.c
        ${CMAKE_SOURCE_DIR}/lib/chip/blisp_chip_bl808.c)

# Internal to the library and the CLI
set(BLISP_FIRMWARE_SOURCES
        ${CMAKE_SOURCE_DIR}/lib/firmware/bin_file.c
        ${CMAKE_SOURCE_DIR}/lib/firmware/dfu_file.c
        ${CMAKE_SOURCE_DIR}/lib/firmware/flash_config_file.c
        ${CMAKE_SOURCE_DIR}/lib/firmware/flash_layout.c
        ${CMAKE_SOURCE_DIR}/lib/firmware/get_file_contents.c
        ${CMAKE_SOURCE_DIR}/lib/firmware/hex_file.c
        ${CMAKE_SOURCE_DIR}/lib/firmware/parse_file.c)
list(APPEND BLISP_CORE_SOURCES ${BLISP_FIRMWARE_SOURCES})
if (NOT CMAKE_C_COMPILER_ID MATCHES "MSVC")
  # Keep generic names such as get_file_contents out of the shared library's ABI.
  set_source_files_properties(${BLISP_FIRMWARE_SOURCES} PROPERTIES
          COMPILE_OPTIONS -fvisibility=hidden)
endif()

add_library(libblisp_obj OBJECT ${BLISP_CORE_SOURCES})

target_include_directories(libblisp_obj PRIVATE ${CMAKE_SOURCE_DIR}/include/)
if (NOT CMAKE_C_COMPILER_ID MATCHES "MSVC")
  target_compile_options(libblisp_obj PRIVATE -Wall -Wextra -Wpedantic)
else()
  # MSVC does not support 'extra' and 'pedantic' levels to warnings.
  # `/Wall` seems to generate way too many non-actionable output marked as warnings.
  # We settle for `/W4`.
  # https://learn.microsoft.com/en-us/cpp/build/reference/compiler-option-warning-level?view=msvc-170
  target_compile_options(libblisp_obj PRIVATE -W4)
endif()

set_property(TARGET libblisp_obj PROPERTY POSITION_INDEPENDENT_CODE 1)

add_library(libblisp SHARED $<TARGET_OBJECTS:libblisp_obj>)
add_library(libblisp_static STATIC $<TARGET_OBJECTS:libblisp_obj>)

set(BLISP_PUBLIC_HEADERS
    include/blisp.h
    include/error_codes.h
    include/blisp_callbacks.h
    include/blisp_firmware.h
    include/blisp_session.h
    include/blisp_easy.h
    include/blisp_chip.h
    include/blisp_struct.h
    include/blisp_util.h
    include/blisp_bl808_flash.h)

set_target_properties(libblisp PROPERTIES
        PUBLIC_HEADER "${BLISP_PUBLIC_HEADERS}"
        VERSION 2.0.0
        SOVERSION 2
        LIBRARY_OUTPUT_DIRECTORY "shared"
        OUTPUT_NAME "blisp")

set_target_properties(libblisp_static PROPERTIES
        PUBLIC_HEADER "${BLISP_PUBLIC_HEADERS}"
        VERSION 2.0.0
        SOVERSION 2
        ARCHIVE_OUTPUT_DIRECTORY "static"
        OUTPUT_NAME "blisp")

# libserialport includes the config.h its autotools build generates. Compile
# definitions replace its contents here, so the file only has to exist.
function(blisp_generate_libserialport_config)
    set(config_dir ${CMAKE_BINARY_DIR}/libserialport)
    file(GENERATE OUTPUT ${config_dir}/config.h CONTENT
            "// Configured by compile definitions in CMakeLists.txt.\n")
    target_include_directories(libblisp_obj BEFORE PRIVATE ${config_dir})
endfunction()

if(BLISP_USE_SYSTEM_LIBRARIES)
    find_package(Libserialport REQUIRED)
    target_link_libraries(libblisp PUBLIC Libserialport::Libserialport)
    target_link_libraries(libblisp_static PUBLIC Libserialport::Libserialport)
    target_include_directories(libblisp_obj PUBLIC ${Libserialport_INCLUDE_DIRS})
else()
    if(NOT ${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD")
        target_sources(libblisp_obj PRIVATE
        ${CMAKE_SOURCE_DIR}/vendor/libserialport/serialport.c
        ${CMAKE_SOURCE_DIR}/vendor/libserialport/timing.c)

        target_include_directories(libblisp_obj PRIVATE ${CMAKE_SOURCE_DIR}/vendor/libserialport)
    endif()

    if(WIN32)
        target_link_libraries(libblisp PRIVATE Setupapi.lib)
        target_link_libraries(libblisp_static PRIVATE Setupapi.lib)
        target_compile_definitions(libblisp_obj PRIVATE LIBSERIALPORT_MSBUILD)
        target_sources(libblisp_obj PRIVATE
                ${CMAKE_SOURCE_DIR}/vendor/libserialport/windows.c)
    elseif(UNIX AND NOT APPLE AND NOT ${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD")
        target_sources(libblisp_obj PRIVATE
                ${CMAKE_SOURCE_DIR}/vendor/libserialport/linux.c
                ${CMAKE_SOURCE_DIR}/vendor/libserialport/linux_termios.c)
        target_compile_definitions(libblisp_obj PRIVATE
                LIBSERIALPORT_ATBUILD
                HAVE_TERMIOS2_SPEED
                HAVE_STRUCT_TERMIOS2
                HAVE_DECL_BOTHER
                "SP_API=__attribute__((visibility(\"default\")))"
                "SP_PRIV=__attribute__((visibility(\"hidden\")))")
        blisp_generate_libserialport_config()
    elseif(UNIX AND ${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD")
        target_include_directories(libblisp_obj PRIVATE /usr/local/include/)
        target_link_libraries(libblisp PRIVATE -L/usr/local/lib usb serialport)
        target_link_libraries(libblisp_static PRIVATE -L/usr/local/lib usb serialport)
    elseif(APPLE)
        target_sources(libblisp_obj PRIVATE
                ${CMAKE_SOURCE_DIR}/vendor/libserialport/macosx.c)
        target_link_libraries(libblisp PRIVATE "-framework IOKit" "-framework CoreFoundation")
        target_compile_definitions(libblisp_obj PRIVATE
                LIBSERIALPORT_ATBUILD
                "SP_PRIV=__attribute__((visibility(\"hidden\")))"
                "SP_API=__attribute__((visibility(\"default\")))")
        target_include_directories(libblisp_obj PRIVATE ${CMAKE_SOURCE_DIR}/vendor/libserialport)
        blisp_generate_libserialport_config()
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS libblisp libblisp_static
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

if(BLISP_BUILD_CLI)
    add_subdirectory(tools/blisp)
endif()


if(COMPILE_TESTS)
    # Bring in googletest & C++
    enable_language(CXX)
    enable_testing()
    include(FetchContent)


    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.17.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(googletest)
    add_library(GTest::GTest INTERFACE IMPORTED)
    target_link_libraries(GTest::GTest INTERFACE gtest_main)

    add_subdirectory(lib/tests)
    add_subdirectory(tools/blisp/src/tests)
endif(COMPILE_TESTS)
