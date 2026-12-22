#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "Import/Gltf/GltfCommon.hpp"
#include "Import/Mesh/ImportCommon.hpp"

namespace ID::Asset::Detail
{
    struct GltfDocument;

    /**
     *  IDAsset 内部：glTF buffer 的按需解析与缓存（不进公开 include 路径）。
     *
     *  - 内嵌来源：GLB 的 BIN chunk（仅 buffer 0，字节数允许因 4 字节填充比 byteLength 多 1..3 字节）与
     *    `data:...;base64,...` URI（解码字节数必须精确等于 byteLength）；
     *  - 外链来源：只经 `MeshExternalReader` 在已挂载根内读取，路径先做 URI 百分号解码，再按源文件
     *    所在目录经 `resolve_relative_reference` 规范并做路径策略检查；内存来源或没有读取回调时
     *    返回 `MissingDependency`；
     *  - 全部成功解析的字节计入 `GltfImportLimits::max_total_decoded_bytes` 累计预算，超限
     *    `OutOfBudget`；每个 buffer 只解析一次并缓存视图。
     */
    class GltfBufferStore
    {
    public:
        GltfBufferStore(const GltfDocument& document, std::string_view source_relative_path,
                        const MeshExternalReader& external, const GltfImportLimits& limits);

        GltfBufferStore(const GltfBufferStore&) = delete;
        GltfBufferStore& operator=(const GltfBufferStore&) = delete;

        /**
         *  @brief 解析第 index 个 buffer 并返回其字节视图
         *  @param index buffer 下标；越界 `InvalidData`
         *  @param out 成功时写入字节视图（指向内部缓存或 GLB 输入缓冲）
         *  @return 成功 `None`；越界/格式非法/路径被拒 `InvalidData`；缺失外链或没有外链上下文
         *          `MissingDependency`；超预算 `OutOfBudget`
         */
        AssetError resolve(std::uint32_t index, ByteView& out);

        [[nodiscard]] std::uint32_t glb_bin_buffers() const noexcept { return m_glb_bin_buffers; }
        [[nodiscard]] std::uint32_t data_uri_buffers() const noexcept { return m_data_uri_buffers; }
        [[nodiscard]] std::uint32_t external_buffers() const noexcept { return m_external_buffers; }

    private:
        struct Entry
        {
            std::vector<std::byte>  owned{};
            ByteView                view{};
            bool                    is_resolved = false;
        };

        AssetError resolve_external(const std::string& uri, std::uint64_t expected_bytes,
                                    std::vector<std::byte>& out);
        AssetError resolve_data_uri(const std::string& uri, std::uint64_t expected_bytes,
                                    std::vector<std::byte>& out);

        const GltfDocument*     m_document      = nullptr;
        std::string_view        m_source_path{};
        MeshExternalReader      m_external{};
        GltfImportLimits        m_limits{};
        std::vector<Entry>      m_entries{};
        std::uint64_t           m_total_decoded = 0;
        std::uint32_t           m_glb_bin_buffers = 0;
        std::uint32_t           m_data_uri_buffers = 0;
        std::uint32_t           m_external_buffers = 0;
    };
} // namespace ID::Asset::Detail
