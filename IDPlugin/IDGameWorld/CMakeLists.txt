cmake_minimum_required(VERSION 4.1.0)

project(IDGameWorld)

option(IDGAMEWORLD_ENABLE_IDRENDERERRHI "Enable IDRendererRHI for IDGameWorld" ON)
option(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL "Enable IDRendererOpenGL for IDGameWorld" ON)

if(NOT IDGAMEWORLD_ENABLE_IDRENDERERRHI AND NOT IDGAMEWORLD_ENABLE_IDRENDEREROPENGL)
    message(FATAL_ERROR "IDGameWorld 的渲染依赖组没有启用任何成员：IDGAMEWORLD_ENABLE_IDRENDERERRHI 与 IDGAMEWORLD_ENABLE_IDRENDEREROPENGL 不能同时为 OFF，不生成没有渲染后端的库")
endif()
if(IDGAMEWORLD_ENABLE_IDRENDERERRHI AND NOT TARGET IDRendererRHI)
    message(FATAL_ERROR "IDGAMEWORLD_ENABLE_IDRENDERERRHI 为 ON，但目标 IDRendererRHI 不存在：IDRendererRHI 必须由上层构建先接入")
endif()
if(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL AND NOT TARGET IDRendererOpenGL)
    message(FATAL_ERROR "IDGAMEWORLD_ENABLE_IDRENDEREROPENGL 为 ON，但目标 IDRendererOpenGL 不存在：IDRendererOpenGL 必须由上层构建先接入")
endif()

file(GLOB_RECURSE IDGAMEWORLD_SRC_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_library(IDGameWorld STATIC ${IDGAMEWORLD_SRC_FILES})

target_compile_definitions(IDGameWorld
    PUBLIC
        ID_GAMEWORLD_STATIC
)
if(IDGAMEWORLD_ENABLE_IDRENDERERRHI)
    target_compile_definitions(IDGameWorld
        PRIVATE
            ID_GAMEWORLD_ENABLE_IDRENDERERRHI=1
    )
else()
    target_compile_definitions(IDGameWorld
        PRIVATE
            ID_GAMEWORLD_ENABLE_IDRENDERERRHI=0
    )
endif()
if(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL)
    target_compile_definitions(IDGameWorld
        PRIVATE
            ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL=1
    )
else()
    target_compile_definitions(IDGameWorld
        PRIVATE
            ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL=0
    )
endif()
if(ID_ON_DEBUG)
    target_compile_definitions(IDGameWorld
        PRIVATE
            IDGAMEWORLD_DEBUG
    )
endif()

target_compile_features(IDGameWorld
    PUBLIC
        cxx_std_20
)

set_target_properties(IDGameWorld PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    CXX_EXTENSIONS OFF
)

target_include_directories(IDGameWorld
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(IDGameWorld
    PUBLIC
        IDCommonHeaders
    PRIVATE
        IDLog
        IDMath
        IDPhysics
        IDWindow
        IDAsset
)
if(IDGAMEWORLD_ENABLE_IDRENDERERRHI)
    target_link_libraries(IDGameWorld
        PRIVATE
            IDRendererRHI
    )
endif()
if(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL)
    target_link_libraries(IDGameWorld
        PRIVATE
            IDRendererOpenGL
    )
endif()
