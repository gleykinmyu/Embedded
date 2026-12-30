# Keep the fixtures active in optimized builds: assert also drives the test actions.
foreach(unit IN ITEMS indicator single_slot compact heatshrink zlib modbus)
    set(name boot_${unit})
    set(src ${unit})
    if(unit STREQUAL "zlib")
        set(src zlib_update)
    endif()
    add_executable(${name} "${CMAKE_CURRENT_LIST_DIR}/${src}.cpp")
    target_link_libraries(${name} PRIVATE boot20)
    if(MSVC)
        target_compile_options(${name} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${name} PRIVATE -UNDEBUG)
    endif()
    if(NOT unit STREQUAL "modbus")
        add_test(NAME ${name} COMMAND ${name})
    endif()
endforeach()
target_include_directories(boot_zlib PRIVATE "${CMAKE_CURRENT_LIST_DIR}/mock")
target_include_directories(boot_modbus PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../modbus20/include")
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME boot_resume COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/resume.py")
    add_test(NAME boot_recovery COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/recovery.py")
    add_test(NAME boot_compression COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/compression.py" $<TARGET_FILE:boot_heatshrink>)
    add_test(NAME boot_interop COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/interop.py" $<TARGET_FILE:boot_compact>)
    add_test(NAME boot_modbus_interop COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/interop.py" $<TARGET_FILE:boot_modbus> --modbus)
    add_test(NAME boot_tcp_interop COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/interop.py" $<TARGET_FILE:boot_compact> --tcp)
    add_test(NAME boot_window_interop COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/interop.py" $<TARGET_FILE:boot_modbus> --modbus --window)
    add_test(NAME boot_window_gap COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_LIST_DIR}/interop.py" $<TARGET_FILE:boot_modbus> --modbus --window --gap)
    set_tests_properties(boot_interop boot_modbus_interop boot_window_interop boot_window_gap boot_tcp_interop PROPERTIES TIMEOUT 15)
endif()
