cmake_minimum_required(VERSION 4.1.0)

project(IDPhysicsPublicFixture)

option(ID_ON_DEBUG "Compile IDPhysics with its debug-only assertion path (IDPHYSICS_DEBUG)" ON)

# 引擎根必须显式给出（工作台配置 Paths.IDPath 解析出的父目录），不从目录名或环境变量推断
set(ID_ENGINE_ROOT "" CACHE PATH "IDGameEngine 工程根：含 IDPlugin 的目录，必须显式给出")
if(NOT ID_ENGINE_ROOT)
    message(FATAL_ERROR "缺少 -DID_ENGINE_ROOT=<引擎根>：本夹具按显式外部引擎根消费真实插件目标")
endif()
if(NOT IS_ABSOLUTE "${ID_ENGINE_ROOT}")
    message(FATAL_ERROR "ID_ENGINE_ROOT 必须是绝对路径：${ID_ENGINE_ROOT}")
endif()

set(ID_ENGINE_PLUGIN_ROOT "${ID_ENGINE_ROOT}/IDPlugin")
set(IDFIXTURE_PRODUCTS_DIR "${CMAKE_BINARY_DIR}/bin")

# 构造期存在性检查：三个真实上游插件与 Common 复用头必须就位，缺一即失败，不回退到空目标
foreach(required_upstream IN ITEMS
    "${ID_ENGINE_PLUGIN_ROOT}/IDLog/CMakeLists.txt"
    "${ID_ENGINE_PLUGIN_ROOT}/IDMath/CMakeLists.txt"
    "${ID_ENGINE_PLUGIN_ROOT}/IDPhysics/CMakeLists.txt"
)
    if(NOT EXISTS "${required_upstream}")
        message(FATAL_ERROR "引擎根下缺少上游插件构建清单：${required_upstream}")
    endif()
endforeach()
if(NOT EXISTS "${ID_ENGINE_PLUGIN_ROOT}/Common/Core/Core.hpp")
    message(FATAL_ERROR "引擎根下缺少 Common 复用头：${ID_ENGINE_PLUGIN_ROOT}/Common/Core/Core.hpp")
endif()

file(GLOB_RECURSE IDPHYSICSTESTS_SRC_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

if(NOT IDPHYSICSTESTS_SRC_FILES)
    message(FATAL_ERROR "本夹具的消费入口源缺失：${CMAKE_CURRENT_SOURCE_DIR}/src 下没有 .hpp/.cpp，不生成空目标")
endif()

# IDPlugin 聚合构建清单会把窗口与渲染插件一并接入，无头消费不经过它，因此在这里
# 按聚合清单同一取值声明 Common 的 INTERFACE 目标与 ID_ON_DEBUG 开关。
add_library(IDCommonHeaders INTERFACE)
add_executable(IDPhysicsTests ${IDPHYSICSTESTS_SRC_FILES})

target_compile_features(IDPhysicsTests
    PRIVATE
        cxx_std_20
)

set_target_properties(IDPhysicsTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
    CXX_EXTENSIONS OFF
)

target_include_directories(IDCommonHeaders
    INTERFACE
        "${ID_ENGINE_PLUGIN_ROOT}/Common"
)

# 消费者只显式链接这两个目标：IDPhysics 的公开 include 与 Common 头路径由它自己 PUBLIC 传递，
# IDMath 因公开头使用其类型而显式链接；IDPhysics 对 IDMath/IDLog 仍是 PRIVATE 上游。
target_link_libraries(IDPhysicsTests
    PRIVATE
        IDPhysics
        IDMath
)

if(TARGET IDPhysics OR TARGET IDMath OR TARGET IDLog)
    message(FATAL_ERROR "上游目标已存在：本夹具只能作为独立工程配置，不能挂进已有引擎构建树")
endif()

add_subdirectory("${ID_ENGINE_PLUGIN_ROOT}/IDLog" "${CMAKE_BINARY_DIR}/upstream/IDLog" EXCLUDE_FROM_ALL)
add_subdirectory("${ID_ENGINE_PLUGIN_ROOT}/IDMath" "${CMAKE_BINARY_DIR}/upstream/IDMath" EXCLUDE_FROM_ALL)
add_subdirectory("${ID_ENGINE_PLUGIN_ROOT}/IDPhysics" "${CMAKE_BINARY_DIR}/upstream/IDPhysics" EXCLUDE_FROM_ALL)

enable_testing()

add_test(NAME IDPhysicsPublicConsumption COMMAND IDPhysicsTests)

# 上游插件把产物落在 ${CMAKE_SOURCE_DIR}/bin；本夹具的 CMAKE_SOURCE_DIR 是源码目录，
# 因此仅在本夹具范围内把三个真实上游目标的输出属性重定位到本变体构建树，上游清单本身不改。
set_target_properties(IDLog PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
)
set_target_properties(IDMath PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
)
if(IDPHYSICS_BUILD_SHARED)
    set_target_properties(IDPhysics PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
    )
else()
    set_target_properties(IDPhysics PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY "${IDFIXTURE_PRODUCTS_DIR}"
    )
endif()
