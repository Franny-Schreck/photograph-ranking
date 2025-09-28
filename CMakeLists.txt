cmake_minimum_required(VERSION 3.22)

project(Fotograding)

add_executable(fotograding
    main.cpp
)

target_compile_features(fotograding PRIVATE
    cxx_std_17
)

target_link_options(fotograding PRIVATE
    "$<$<NOT:$<CONFIG:Debug>>:/DEBUG>"
    "$<$<NOT:$<CONFIG:Debug>>:/OPT:REF>"
    "$<$<NOT:$<CONFIG:Debug>>:/OPT:ICF>"
)

target_compile_options(fotograding PRIVATE
    /W4
)

set_target_properties(fotograding PROPERTIES
    WIN32_EXECUTABLE
    true
)