cmake_minimum_required(VERSION 4.1.0)

project(IDRendererOpenGL)

file(GLOB_RECURSE IDRENDEREROPENGL_SRC_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_library(IDRendererOpenGL STATIC ${IDRENDEREROPENGL_SRC_FILES})

target_compile_definitions(IDRendererOpenGL
    PUBLIC
        ID_RENDEREROPENGL_STATIC
)
if(ID_ON_DEBUG)
    target_compile_definitions(IDRendererOpenGL
        PRIVATE
            IDRENDEREROPENGL_DEBUG
    )
endif()

target_compile_features(IDRendererOpenGL
    PUBLIC
        cxx_std_20
)

set_target_properties(IDRendererOpenGL PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    CXX_EXTENSIONS OFF
)

target_include_directories(IDRendererOpenGL
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(IDRendererOpenGL
    PUBLIC
        IDCommonHeaders
    PRIVATE
        IDLog
        IDMath
        IDWindow
)
