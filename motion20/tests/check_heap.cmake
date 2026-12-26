# Also usable on cross-compiled probe.cpp objects with cmake -P.
if(NOT NM OR NOT EXISTS "${OBJECT}")
    message(FATAL_ERROR "Pass -DNM=<nm tool> and -DOBJECT=<heap_probe object>")
endif()
execute_process(COMMAND "${NM}" -C "${OBJECT}"
                RESULT_VARIABLE status OUTPUT_VARIABLE symbols ERROR_VARIABLE errors)
if(NOT status STREQUAL "0" OR NOT symbols MATCHES "motion20_probe")
    message(FATAL_ERROR "Cannot inspect motion20_probe with ${NM}: ${errors}")
endif()
string(REPLACE "\n" ";" lines "${symbols}")
foreach(line IN LISTS lines)
    if(line MATCHES "(^|[ \t])(U|w|v)[ \t]+" AND
       line MATCHES "operator (new|delete)|_Z(nw|na|dl|da)|[ \t_](malloc|calloc|realloc|free|aligned_alloc|posix_memalign|sbrk)(_r)?($|[@ \r])")
        message(FATAL_ERROR "Heap dependency in ${OBJECT}: ${line}")
    endif()
endforeach()
message(STATUS "No heap references in ${OBJECT}")
