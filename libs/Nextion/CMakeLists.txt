cmake_minimum_required(VERSION 3.16)
project(Nextion LANGUAGES CXX)

include(CTest)
option(NEXTION_BUILD_SERVICE "Build exclusive transfer services" ON)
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

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_library(nextion_linux STATIC linux/nexPosixSerial.cpp)
    target_link_libraries(nextion_linux PUBLIC Nextion::Event)
    set_target_properties(nextion_linux PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    add_library(Nextion::Linux ALIAS nextion_linux)
    if(BUILD_TESTING)
        add_executable(nextion_serial_tests tests/serial.cpp)
        target_link_libraries(nextion_serial_tests PRIVATE Nextion::Linux)
        add_test(NAME nextion.serial COMMAND nextion_serial_tests)
        set_tests_properties(nextion.serial PROPERTIES TIMEOUT 5)
    endif()
endif()

set(NEXTION_HMI_INPUT "" CACHE FILEPATH "Optional HMI to generate into the build directory")
if(NEXTION_HMI_INPUT)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_target(nextion_hmi
        COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1 ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/syncHMI/hmi2config.py"
                -i "${NEXTION_HMI_INPUT}" -o "${CMAKE_CURRENT_BINARY_DIR}/nexHmiConfig.hpp"
        VERBATIM)
endif()

if(NEXTION_BUILD_SERVICE)
    file(GLOB nextion_service_sources CONFIGURE_DEPENDS service/*.cpp)
    add_library(nextion_service STATIC ${nextion_service_sources})
    target_link_libraries(nextion_service PUBLIC Nextion::Event)
    set_target_properties(nextion_service PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    add_library(Nextion::Service ALIAS nextion_service)
    if(BUILD_TESTING)
        add_executable(nextion_service_tests tests/service.cpp)
        target_link_libraries(nextion_service_tests PRIVATE Nextion::Service)
        add_test(NAME nextion.service COMMAND nextion_service_tests)
    endif()
endif()
