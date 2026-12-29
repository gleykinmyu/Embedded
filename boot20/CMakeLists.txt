cmake_minimum_required(VERSION 3.16)
project(Boot20 VERSION 0.1.0 LANGUAGES CXX)

add_library(boot20 INTERFACE)
add_library(Boot20::boot20 ALIAS boot20)
target_compile_features(boot20 INTERFACE cxx_std_20)
target_include_directories(boot20 INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../io20/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../misc20/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../modbus20/include")

option(BOOT20_TESTS "Build the standalone host fixtures" OFF)
if(BOOT20_TESTS)
    enable_testing()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    include(tests/host.cmake)
endif()
