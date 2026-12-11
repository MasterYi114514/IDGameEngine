cmake_minimum_required(VERSION 4.1.0)

project(IDMath)

file(GLOB_RECURSE IDMATH_SRC_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_library(IDMath STATIC ${IDMATH_SRC_FILES})

target_compile_definitions(IDMath
    PUBLIC
        ID_MATH_STATIC
)

target_compile_features(IDMath
    PUBLIC
        cxx_std_20
)

set_target_properties(IDMath PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    CXX_EXTENSIONS OFF
)

target_include_directories(IDMath
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(IDMath
    PUBLIC
        IDCommonHeaders
)
