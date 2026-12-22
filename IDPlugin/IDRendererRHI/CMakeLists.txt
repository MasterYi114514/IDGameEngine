cmake_minimum_required(VERSION 4.1.0)

project(IDRendererRHI)

file(GLOB_RECURSE IDRENDERERRHI_SRC_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_library(IDRendererRHI STATIC ${IDRENDERERRHI_SRC_FILES})

target_compile_definitions(IDRendererRHI
    PUBLIC
        ID_RENDERERRHI_STATIC
)
if(ID_ON_DEBUG)
    target_compile_definitions(IDRendererRHI
        PRIVATE
            IDRENDERERRHI_DEBUG
    )
endif()

target_compile_features(IDRendererRHI
    PUBLIC
        cxx_std_20
)

set_target_properties(IDRendererRHI PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    CXX_EXTENSIONS OFF
)

target_include_directories(IDRendererRHI
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(IDRendererRHI
    PUBLIC
        IDCommonHeaders
    PRIVATE
        IDLog
        IDMath
        IDWindow
)
