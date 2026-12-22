#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

/**
 *  加载选项与 Manager 配置（纯数据载体：只有字段与默认值，不做运行期校验；
 *  取值合法性由 `AssetManager::configure` / `load` / `load_memory` 在入口检查）。
 */

namespace ID::Asset
{
    // 未配置时的默认字节预算：单次来源上限与全部驻留修订的总字节上限
    inline constexpr std::size_t kDefaultMaxSourceBytes   = 64u * 1024u * 1024u;
    inline constexpr std::size_t kDefaultMaxResidentBytes = 256u * 1024u * 1024u;

    /**
     *  单次加载的选项。
     */
    struct LoadOptions
    {
        // 单次来源字节上限；0 表示只使用 Manager 配置的上限，非 0 时与 Manager 上限取较小值；
        // 同时作为本次加载请求传给 AssetBuilder 的单次载荷字节上限（先限额再分配）
        std::size_t max_bytes = 0;
    };

    static_assert(std::is_trivially_copyable_v<LoadOptions>, "LoadOptions 必须可平凡复制");
    static_assert(std::is_standard_layout_v<LoadOptions>, "LoadOptions 必须标准布局");
    static_assert(sizeof(LoadOptions) == sizeof(std::size_t), "LoadOptions 只含一个 size_t 字段");

    /**
     *  Manager 配置上限：全部字段为 0 表示使用编码上限或默认预算，非 0 时不得高于编码上限。
     *  这些上限由同一分配算法与预算检查直接执行（不是测试后门：不提供伪造句柄或把代数计数
     *  重置为小值的接口），用于容量/代数耗尽的可重复验证与产品预算。
     */
    struct ManagerConfig
    {
        // 每类型槽容量：0 = 编码上限 16,777,216；否则 1..16,777,216
        std::uint32_t   max_slots_per_type  = 0;

        // 槽代数上限：0 = 编码上限 268,435,455；否则 1..268,435,455；达到上限的槽卸载后永久退役
        std::uint32_t   max_generation      = 0;

        // 单次来源字节上限：0 = kDefaultMaxSourceBytes；同时作为 AssetWriter 单次输出字节上限
        std::size_t     max_source_bytes    = 0;

        // 全部驻留修订的总字节上限：0 = kDefaultMaxResidentBytes
        std::size_t     max_resident_bytes  = 0;
        // 描述符允许尾部填充：它不参与逐字节搬运与 ABI 布局契约，因此不断言 sizeof
    };

    static_assert(std::is_trivially_copyable_v<ManagerConfig>, "ManagerConfig 必须可平凡复制");
    static_assert(std::is_standard_layout_v<ManagerConfig>, "ManagerConfig 必须标准布局");
} // namespace ID::Asset
