cmake_minimum_required(VERSION 3.16)
project(re2_filter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statically link re2 and absl into re2_filter.dll / re2_filter.so
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(FetchContent)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ABSL_PROPAGATE_CXX_STD ON)
set(ABSL_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(RE2_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(RE2_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    absl
    GIT_REPOSITORY "https://github.com/abseil/abseil-cpp"
    GIT_TAG        20260817.0
    GIT_SHALLOW    TRUE
)

FetchContent_Declare(
    re2
    GIT_REPOSITORY "https://github.com/google/re2"
    GIT_TAG        2026-12-08
    GIT_SHALLOW    TRUE
)

FetchContent_MakeAvailable(absl re2)

add_library(re2_filter SHARED
    src/re2_filter.cpp
    src/aho_corasick.hpp
)

target_include_directories(re2_filter
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

set_target_properties(re2_filter PROPERTIES
    OUTPUT_NAME "re2_filter"
    PREFIX ""
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

target_link_libraries(re2_filter
    PRIVATE
        re2::re2
        absl::string_view
)
