cmake_minimum_required(VERSION 3.16)
project(Nextion LANGUAGES CXX)

include(CTest)
option(NEXTION_BUILD_FULL "Build the typed request profile" ON)

# Match the library source directories used by PlatformIO.
file(GLOB nextion_sources CONFIGURE_DEPENDS
    app/*.cpp comp/*.cpp core/*.cpp overlay/*.cpp overlay/comp/*.cpp)
add_library(nextion STATIC ${nextion_sources})
target_compile_features(nextion PUBLIC cxx_std_17)
set_target_properties(nextion PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_include_directories(nextion PUBLIC . .. ../Interfaces ../mem ../debug)
target_compile_options(nextion PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-pedantic-errors>)

add_library(Nextion::Event ALIAS nextion)

if(NEXTION_BUILD_FULL)
    file(GLOB nextion_full_sources CONFIGURE_DEPENDS full/*.cpp)
    add_library(nextion_full STATIC ${nextion_full_sources})
    target_link_libraries(nextion_full PUBLIC nextion)
    set_target_properties(nextion_full PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_compile_options(nextion_full PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-pedantic-errors>)
    add_library(Nextion::Full ALIAS nextion_full)
endif()

if(BUILD_TESTING)
    add_executable(nextion_event_tests tests/event.cpp)
    target_link_libraries(nextion_event_tests PRIVATE Nextion::Event)
    add_test(NAME nextion.event COMMAND nextion_event_tests)
endif()

if(BUILD_TESTING AND NEXTION_BUILD_FULL)
    add_executable(nextion_native_tests tests/native.cpp)
    target_link_libraries(nextion_native_tests PRIVATE Nextion::Full)
    set_target_properties(nextion_native_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    add_test(NAME nextion.native COMMAND nextion_native_tests)
endif()
