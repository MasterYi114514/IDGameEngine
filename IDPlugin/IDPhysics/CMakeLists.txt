cmake_minimum_required(VERSION 4.1.0)

project(IDPhysics)

option(IDPHYSICS_BUILD_SHARED "Build IDPhysics as a shared library" OFF)

if(IDPHYSICS_BUILD_SHARED)
    set(IDPHYSICS_LIBRARY_TYPE SHARED)
else()
    set(IDPHYSICS_LIBRARY_TYPE STATIC)
endif()

file(GLOB_RECURSE IDPHYSICS_SRC_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_library(IDPhysics ${IDPHYSICS_LIBRARY_TYPE} ${IDPHYSICS_SRC_FILES})

if(IDPHYSICS_BUILD_SHARED)
    target_compile_definitions(IDPhysics
        PRIVATE
            ID_PHYSICS_EXPORTS
    )
else()
    target_compile_definitions(IDPhysics
        PUBLIC
            ID_PHYSICS_STATIC
    )
endif()
if(ID_ON_DEBUG)
    target_compile_definitions(IDPhysics
        PRIVATE
            IDPHYSICS_DEBUG
    )
endif()

target_compile_features(IDPhysics
    PUBLIC
        cxx_std_20
)

if(IDPHYSICS_BUILD_SHARED)
    set_target_properties(IDPhysics PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        CXX_EXTENSIONS OFF
    )
else()
    set_target_properties(IDPhysics PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        CXX_EXTENSIONS OFF
    )
endif()

target_include_directories(IDPhysics
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(IDPhysics
    PUBLIC
        IDCommonHeaders
    PRIVATE
        IDMath
        IDLog
)
