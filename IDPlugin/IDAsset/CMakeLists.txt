cmake_minimum_required(VERSION 4.1.0)

project(IDAsset)

option(IDASSET_BUILD_SHARED "Build IDAsset as a shared library" OFF)

if(IDASSET_BUILD_SHARED)
    set(IDASSET_LIBRARY_TYPE SHARED)
else()
    set(IDASSET_LIBRARY_TYPE STATIC)
endif()

file(GLOB_RECURSE IDASSET_SRC_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

add_library(IDAsset ${IDASSET_LIBRARY_TYPE} ${IDASSET_SRC_FILES})

if(IDASSET_BUILD_SHARED)
    target_compile_definitions(IDAsset
        PRIVATE
            ID_ASSET_EXPORTS
    )
else()
    target_compile_definitions(IDAsset
        PUBLIC
            ID_ASSET_STATIC
    )
endif()
if(ID_ON_DEBUG)
    target_compile_definitions(IDAsset
        PRIVATE
            IDASSET_DEBUG
    )
endif()

target_compile_features(IDAsset
    PUBLIC
        cxx_std_20
)

if(IDASSET_BUILD_SHARED)
    set_target_properties(IDAsset PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        CXX_EXTENSIONS OFF
    )
else()
    set_target_properties(IDAsset PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
        CXX_EXTENSIONS OFF
    )
endif()

target_include_directories(IDAsset
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(IDAsset
    PUBLIC
        IDCommonHeaders
    PRIVATE
        IDLog
        IDJson
)
