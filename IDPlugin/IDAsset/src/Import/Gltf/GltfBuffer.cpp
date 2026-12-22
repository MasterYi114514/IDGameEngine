#include "Import/Gltf/GltfBuffer.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Gltf/GltfDocument.hpp"

/**
 *  IDAsset 内部：glTF buffer 解析实现（GLB BIN chunk / data URI / 挂载根外链）。
 *
 *  - 外链读取前先做 URI 百分号解码与相对路径规范化，绝对路径、盘符、越出挂载根的 `..`
 *    与违反路径策略的引用一律 `InvalidData`；
 *  - 读取到的字节数必须精确等于 `buffer.byteLength`（GLB BIN chunk 例外：允许 1..3 字节填充）；
 *  - 预算检查先于解码分配与总字节累计，失败不写入缓存。
 */

namespace ID::Asset::Detail
{
    GltfBufferStore::GltfBufferStore(const GltfDocument& document, std::string_view source_relative_path,
                                     const MeshExternalReader& external, const GltfImportLimits& limits)
        : m_document(&document),
          m_source_path(source_relative_path),
          m_external(external),
          m_limits(limits)
    {
        m_entries.resize(document.buffers.size());
    }

    AssetError GltfBufferStore::resolve_data_uri(const std::string& uri, std::uint64_t expected_bytes,
                                                 std::vector<std::byte>& out)
    {
        if (expected_bytes > m_limits.max_total_decoded_bytes - m_total_decoded)
        {
            set_error_text("glTF 导入：data URI buffer 超过剩余解码配额");
            return AssetError::OutOfBudget;
        }
        const std::uint64_t remaining = m_limits.max_total_decoded_bytes - m_total_decoded;
        const AssetError decode_error = decode_base64_data_uri(uri, remaining, out);
        if (decode_error != AssetError::None)
        {
            return decode_error;
        }
        if (static_cast<std::uint64_t>(out.size()) != expected_bytes)
        {
            set_error_text("glTF 导入：data URI 解码字节数与 buffer.byteLength 不一致");
            return AssetError::InvalidData;
        }
        return AssetError::None;
    }

    AssetError GltfBufferStore::resolve_external(const std::string& uri, std::uint64_t expected_bytes,
                                                 std::vector<std::byte>& out)
    {
        if (m_source_path.empty() || m_external.read_file == nullptr)
        {
            set_error_text("glTF 导入：内存来源或缺少外部读取上下文，无法读取外链 buffer");
            return AssetError::MissingDependency;
        }
        if (expected_bytes > m_limits.max_external_file_bytes)
        {
            set_error_text("glTF 导入：外链 buffer 声明字节数超过单文件上限");
            return AssetError::OutOfBudget;
        }
        if (expected_bytes > m_limits.max_total_decoded_bytes - m_total_decoded)
        {
            set_error_text("glTF 导入：外链 buffer 超过剩余解码配额");
            return AssetError::OutOfBudget;
        }

        std::string decoded;
        if (!percent_decode_uri(uri, decoded))
        {
            set_error_text("glTF 导入：buffer.uri 百分号编码非法");
            return AssetError::InvalidData;
        }
        const std::string_view base_dir = parent_directory_of(m_source_path);
        const std::optional<std::string> resolved = resolve_relative_reference(base_dir, decoded);
        if (!resolved)
        {
            set_error_text("glTF 导入：buffer 外链路径越出挂载根或被路径策略拒绝");
            return AssetError::InvalidData;
        }
        std::optional<std::vector<std::byte>> bytes = m_external.read_file(m_external.context, *resolved);
        if (!bytes)
        {
            set_error_text("glTF 导入：外链 buffer 缺失或读取被拒绝");
            return AssetError::MissingDependency;
        }
        if (static_cast<std::uint64_t>(bytes->size()) != expected_bytes)
        {
            set_error_text("glTF 导入：外链 buffer 字节数与 buffer.byteLength 不一致");
            return AssetError::InvalidData;
        }
        out = std::move(bytes.value());
        return AssetError::None;
    }

    AssetError GltfBufferStore::resolve(std::uint32_t index, ByteView& out)
    {
        out = {};
        if (m_document == nullptr || index >= m_document->buffers.size())
        {
            set_error_text("glTF 导入：buffer 下标越界");
            return AssetError::InvalidData;
        }
        Entry& entry = m_entries[index];
        if (entry.is_resolved)
        {
            out = entry.view;
            return AssetError::None;
        }
        const GltfBuffer& buffer = m_document->buffers[index];

        if (!buffer.has_uri)
        {
            if (!m_document->has_glb_bin || index != 0)
            {
                set_error_text("glTF 导入：缺少 uri 的 buffer 只允许作为 GLB 的 buffer 0");
                return AssetError::InvalidData;
            }
            const std::uint64_t bin_size = m_document->glb_bin.size;
            if (buffer.byte_length > bin_size || bin_size - buffer.byte_length > 3u)
            {
                set_error_text("glTF 导入：GLB BIN chunk 长度与 buffer.byteLength 不一致");
                return AssetError::InvalidData;
            }
            entry.view = m_document->glb_bin;
            entry.is_resolved = true;
            ++m_glb_bin_buffers;
            out = entry.view;
            return AssetError::None;
        }

        const bool is_data_uri = buffer.uri.size() > 5u && buffer.uri.compare(0, 5, "data:") == 0;
        const AssetError error = is_data_uri
            ? resolve_data_uri(buffer.uri, buffer.byte_length, entry.owned)
            : resolve_external(buffer.uri, buffer.byte_length, entry.owned);
        if (error != AssetError::None)
        {
            entry.owned.clear();
            return error;
        }
        m_total_decoded += buffer.byte_length;
        if (is_data_uri)
        {
            ++m_data_uri_buffers;
        }
        else
        {
            ++m_external_buffers;
        }
        entry.view.data = entry.owned.empty() ? nullptr : entry.owned.data();
        entry.view.size = entry.owned.size();
        entry.is_resolved = true;
        out = entry.view;
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
