add_library(w25q16 STATIC EXCLUDE_FROM_ALL src/w25q16.cpp)
target_include_directories(w25q16 PUBLIC include)
target_link_libraries(w25q16 PUBLIC io20 time20 misc20)
