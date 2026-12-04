cmake_minimum_required(VERSION 3.16)
project(Nextion LANGUAGES CXX)

include(CTest)
option(NEX_CMD_STRING "Build the optional NIS string commands" OFF)

# Match the library source directories used by PlatformIO.
file(GLOB nextion_sources CONFIGURE_DEPENDS
    app/*.cpp comp/*.cpp core/*.cpp smartApp/*.cpp overlay/*.cpp overlay/comp/*.cpp)
add_library(nextion STATIC ${nextion_sources})
target_compile_features(nextion PUBLIC cxx_std_17)
set_target_properties(nextion PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_compile_definitions(nextion PUBLIC NEX_CMD_STRING=$<BOOL:${NEX_CMD_STRING}>)
target_include_directories(nextion PUBLIC . .. ../Interfaces ../mem ../debug)
target_compile_options(nextion PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-pedantic-errors>)

if(BUILD_TESTING)
    add_executable(nextion_native_tests tests/native.cpp)
    target_link_libraries(nextion_native_tests PRIVATE nextion)
    set_target_properties(nextion_native_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    add_test(NAME nextion.native COMMAND nextion_native_tests)
endif()
