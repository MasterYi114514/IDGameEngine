#include "Import/Gltf/GltfDocument.hpp"

#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "IDJsonDocument.hpp"
#include "IDJsonParser.hpp"
#include "IDJsonValue.hpp"
#include "Import/Gltf/GltfImport.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：glTF 2.0 / GLB 容器提取、IDJson DOM 解析与强类型文档结构校验。
 *
 *  - 以固定顺序解析顶层数组（buffers、bufferViews、accessors、images、textures、materials、
 *    meshes、nodes），使后段解析时前段数组长度已确定，索引越界在解析期即可判定；
 *  - 一切计数在 reserve/push 前先对配额检查；
 *  - 失败一律写 `set_error_text` 并返回错误码，不保留半成品文档。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::uint32_t kGlbMagic           = 0x46546C67u;      // "glTF" 小端
        constexpr std::uint32_t kGlbChunkJson       = 0x4E4F534Au;      // "JSON"
        constexpr std::uint32_t kGlbChunkBin        = 0x004E4942u;      // "BIN\0"
        constexpr std::uint32_t kGlbHeaderBytes     = 12;
        constexpr std::uint32_t kGlbChunkHeaderBytes = 8;
        constexpr std::uint32_t kGlbVersion         = 2;

        bool is_glb_magic(ByteView input) noexcept
        {
            return input.data != nullptr && input.size >= 4
                && std::to_integer<std::uint8_t>(input.data[0]) == 'g'
                && std::to_integer<std::uint8_t>(input.data[1]) == 'l'
                && std::to_integer<std::uint8_t>(input.data[2]) == 'T'
                && std::to_integer<std::uint8_t>(input.data[3]) == 'F';
        }

        // 去掉恰好一个首部 UTF-8 BOM
        std::string_view strip_single_bom(std::string_view text) noexcept
        {
            if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF
                && static_cast<unsigned char>(text[1]) == 0xBB
                && static_cast<unsigned char>(text[2]) == 0xBF)
            {
                text.remove_prefix(3);
            }
            return text;
        }

        // 提取待解析的 JSON 文本与（可选）GLB BIN chunk 视图；失败写错误文本
        AssetError extract_container(ByteView input, const GltfImportLimits& limits, std::string_view& out_json,
                                     ByteView& out_bin, bool& out_has_bin)
        {
            out_json = {};
            out_bin = {};
            out_has_bin = false;
            if (input.data == nullptr || input.size == 0)
            {
                set_error_text("glTF 导入：输入为空");
                return AssetError::InvalidData;
            }

            if (!is_glb_magic(input))
            {
                std::string_view text(reinterpret_cast<const char*>(input.data), input.size);
                out_json = strip_single_bom(text);
                if (out_json.empty())
                {
                    set_error_text("glTF 导入：JSON 文本为空");
                    return AssetError::InvalidData;
                }
                if (out_json.size() > limits.max_json_bytes)
                {
                    set_error_text("glTF 导入：JSON 文本字节数超过配额");
                    return AssetError::OutOfBudget;
                }
                return AssetError::None;
            }

            if (input.size < kGlbHeaderBytes)
            {
                set_error_text("glTF 导入：GLB 头不足 12 字节");
                return AssetError::InvalidData;
            }
            const std::uint32_t version = gltf_load_u32_le(input.data + 4);
            if (version != kGlbVersion)
            {
                set_error_text("glTF 导入：只支持 GLB 容器版本 2");
                return AssetError::UnsupportedVersion;
            }
            const std::uint32_t declared_length = gltf_load_u32_le(input.data + 8);
            if (static_cast<std::uint64_t>(declared_length) != static_cast<std::uint64_t>(input.size))
            {
                set_error_text("glTF 导入：GLB 头部声明长度与输入字节数不一致");
                return AssetError::InvalidData;
            }

            std::uint64_t offset = kGlbHeaderBytes;
            std::uint32_t chunk_index = 0;
            bool has_json = false;
            bool has_bin = false;
            while (offset < static_cast<std::uint64_t>(declared_length))
            {
                if (static_cast<std::uint64_t>(declared_length) - offset < kGlbChunkHeaderBytes)
                {
                    set_error_text("glTF 导入：GLB chunk 头被截断");
                    return AssetError::InvalidData;
                }
                const std::byte* const chunk_header = input.data + offset;
                const std::uint32_t chunk_length = gltf_load_u32_le(chunk_header);
                const std::uint32_t chunk_type = gltf_load_u32_le(chunk_header + 4);
                offset += kGlbChunkHeaderBytes;
                if ((chunk_length % 4u) != 0u)
                {
                    set_error_text("glTF 导入：GLB chunk 长度必须按 4 字节对齐");
                    return AssetError::InvalidData;
                }
                if (chunk_length > static_cast<std::uint64_t>(declared_length) - offset)
                {
                    set_error_text("glTF 导入：GLB chunk 数据越出文件末尾");
                    return AssetError::InvalidData;
                }
                const std::byte* const chunk_data = input.data + offset;
                offset += chunk_length;

                if (chunk_type == kGlbChunkJson)
                {
                    if (has_json || chunk_index != 0)
                    {
                        set_error_text("glTF 导入：GLB JSON chunk 必须唯一且为首个 chunk");
                        return AssetError::InvalidData;
                    }
                    out_json = strip_single_bom(
                        std::string_view(reinterpret_cast<const char*>(chunk_data), chunk_length));
                    has_json = true;
                }
                else if (chunk_type == kGlbChunkBin)
                {
                    if (has_bin || !has_json || chunk_index != 1)
                    {
                        set_error_text("glTF 导入：GLB BIN chunk 必须唯一且紧跟 JSON chunk");
                        return AssetError::InvalidData;
                    }
                    out_bin.data = chunk_data;
                    out_bin.size = chunk_length;
                    out_has_bin = true;
                    has_bin = true;
                }
                // 其它 chunk 类型按 glTF 规范忽略
                ++chunk_index;
            }
            if (!has_json || out_json.empty())
            {
                set_error_text("glTF 导入：GLB 缺少 JSON chunk 或 JSON 为空");
                return AssetError::InvalidData;
            }
            if (out_json.size() > limits.max_json_bytes)
            {
                set_error_text("glTF 导入：GLB JSON chunk 字节数超过配额");
                return AssetError::OutOfBudget;
            }
            return AssetError::None;
        }

        // ---- IDJson DOM 读取辅助 ----

        const Json::JsonValue* find_member(const Json::JsonValue& object, std::string_view key) noexcept
        {
            return object.is_object() ? object.find(key) : nullptr;
        }

        bool read_u32(const Json::JsonValue& value, std::uint32_t& out) noexcept
        {
            if (value.is_int())
            {
                const std::int64_t raw = value.as_int64();
                if (raw < 0 || raw > 0xFFFF'FFFFll)
                {
                    return false;
                }
                out = static_cast<std::uint32_t>(raw);
                return true;
            }
            if (value.is_double())
            {
                const double raw = value.as_double();
                if (!std::isfinite(raw) || raw < 0.0 || raw > 4294967295.0 || std::floor(raw) != raw)
                {
                    return false;
                }
                out = static_cast<std::uint32_t>(raw);
                return true;
            }
            return false;
        }

        bool read_float(const Json::JsonValue& value, float& out) noexcept
        {
            double raw = 0.0;
            if (value.is_int())
            {
                raw = static_cast<double>(value.as_int64());
            }
            else if (value.is_double())
            {
                raw = value.as_double();
            }
            else
            {
                return false;
            }
            if (!std::isfinite(raw) || std::abs(raw) > static_cast<double>(FLT_MAX))
            {
                return false;
            }
            const float converted = static_cast<float>(raw);
            if (!std::isfinite(converted))
            {
                return false;
            }
            out = converted;
            return true;
        }

        bool read_bool(const Json::JsonValue& value, bool& out) noexcept
        {
            if (!value.is_bool())
            {
                return false;
            }
            out = value.as_bool();
            return true;
        }

        bool read_string(const Json::JsonValue& value, std::uint32_t max_bytes, std::string& out)
        {
            if (!value.is_string())
            {
                return false;
            }
            const std::string_view text = value.as_string();
            if (text.size() > max_bytes)
            {
                return false;
            }
            out.assign(text.data(), text.size());
            return true;
        }

        bool read_optional_u32(const Json::JsonValue& object, std::string_view key, std::uint32_t& out,
                               bool& present) noexcept
        {
            present = false;
            const Json::JsonValue* const member = find_member(object, key);
            if (member == nullptr)
            {
                return true;
            }
            if (!read_u32(*member, out))
            {
                return false;
            }
            present = true;
            return true;
        }

        bool read_optional_string(const Json::JsonValue& object, std::string_view key, std::uint32_t max_bytes,
                                  std::string& out, bool& present)
        {
            present = false;
            const Json::JsonValue* const member = find_member(object, key);
            if (member == nullptr)
            {
                return true;
            }
            if (!read_string(*member, max_bytes, out))
            {
                return false;
            }
            present = true;
            return true;
        }

        bool read_float_array(const Json::JsonValue& value, float* out, std::size_t count) noexcept
        {
            if (!value.is_array() || value.size() != count)
            {
                return false;
            }
            for (std::size_t index = 0; index < count; ++index)
            {
                if (!read_float(value[index], out[index]))
                {
                    return false;
                }
            }
            return true;
        }

        bool parse_version_string(std::string_view text, std::uint32_t& major, std::uint32_t& minor) noexcept
        {
            const std::size_t dot = text.find('.');
            if (dot == std::string_view::npos || dot == 0 || dot + 1u >= text.size())
            {
                return false;
            }
            const auto parse_digits = [](std::string_view part, std::uint32_t& out) noexcept -> bool
            {
                if (part.empty() || part.size() > 9u)
                {
                    return false;
                }
                std::uint32_t value = 0;
                for (const char ch : part)
                {
                    if (ch < '0' || ch > '9')
                    {
                        return false;
                    }
                    value = value * 10u + static_cast<std::uint32_t>(ch - '0');
                }
                out = value;
                return true;
            };
            return parse_digits(text.substr(0, dot), major) && parse_digits(text.substr(dot + 1u), minor);
        }

        // ---- 顶层数组解析 ----

        AssetError parse_buffers(const Json::JsonValue* section, const GltfImportLimits& limits,
                                 std::vector<GltfBuffer>& out)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：buffers 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_buffers)
            {
                set_error_text("glTF 导入：buffer 数量超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(section->size());
            for (std::size_t index = 0; index < section->size(); ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：buffer 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfBuffer buffer{};
                const Json::JsonValue* const byte_length = find_member(element, "byteLength");
                std::uint32_t length_value = 0;
                if (byte_length == nullptr || !read_u32(*byte_length, length_value) || length_value == 0)
                {
                    set_error_text("glTF 导入：buffer.byteLength 必须是正整数");
                    return AssetError::InvalidData;
                }
                buffer.byte_length = length_value;
                if (buffer.byte_length > limits.max_total_decoded_bytes)
                {
                    set_error_text("glTF 导入：单个 buffer 字节数超过解码配额");
                    return AssetError::OutOfBudget;
                }
                std::string uri;
                bool has_uri = false;
                if (!read_optional_string(element, "uri", limits.max_uri_bytes, uri, has_uri))
                {
                    set_error_text("glTF 导入：buffer.uri 非法或超过长度上限");
                    return AssetError::InvalidData;
                }
                if (has_uri && uri.empty())
                {
                    set_error_text("glTF 导入：buffer.uri 不能为空串");
                    return AssetError::InvalidData;
                }
                buffer.has_uri = has_uri;
                buffer.uri = std::move(uri);
                out.push_back(std::move(buffer));
            }
            return AssetError::None;
        }

        AssetError parse_buffer_views(const Json::JsonValue* section, const GltfImportLimits& limits,
                                      const std::vector<GltfBuffer>& buffers, std::vector<GltfBufferView>& out)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：bufferViews 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_buffer_views)
            {
                set_error_text("glTF 导入：bufferView 数量超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(section->size());
            for (std::size_t index = 0; index < section->size(); ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：bufferView 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfBufferView view{};
                const Json::JsonValue* const buffer_member = find_member(element, "buffer");
                if (buffer_member == nullptr || !read_u32(*buffer_member, view.buffer)
                    || view.buffer >= buffers.size())
                {
                    set_error_text("glTF 导入：bufferView.buffer 越界或缺失");
                    return AssetError::InvalidData;
                }
                const Json::JsonValue* const length_member = find_member(element, "byteLength");
                std::uint32_t view_length = 0;
                if (length_member == nullptr || !read_u32(*length_member, view_length) || view_length == 0)
                {
                    set_error_text("glTF 导入：bufferView.byteLength 必须是正整数");
                    return AssetError::InvalidData;
                }
                view.byte_length = view_length;
                bool has_offset = false;
                std::uint32_t offset = 0;
                if (!read_optional_u32(element, "byteOffset", offset, has_offset))
                {
                    set_error_text("glTF 导入：bufferView.byteOffset 非法");
                    return AssetError::InvalidData;
                }
                view.byte_offset = offset;
                bool has_stride = false;
                std::uint32_t stride = 0;
                if (!read_optional_u32(element, "byteStride", stride, has_stride))
                {
                    set_error_text("glTF 导入：bufferView.byteStride 非法");
                    return AssetError::InvalidData;
                }
                if (has_stride && (stride < 4u || stride > 252u || (stride % 4u) != 0u))
                {
                    set_error_text("glTF 导入：bufferView.byteStride 必须在 4..252 且按 4 字节对齐");
                    return AssetError::InvalidData;
                }
                view.has_byte_stride = has_stride;
                view.byte_stride = stride;

                std::uint64_t end = 0;
                if (!gltf_checked_add(view.byte_offset, view.byte_length, end)
                    || end > static_cast<std::uint64_t>(buffers[view.buffer].byte_length))
                {
                    set_error_text("glTF 导入：bufferView 范围越出所属 buffer");
                    return AssetError::InvalidData;
                }
                out.push_back(view);
            }
            return AssetError::None;
        }

        AssetError parse_sparse(const Json::JsonValue& element, const std::vector<GltfBufferView>& views,
                                std::uint32_t accessor_count, GltfSparseAccessor& out)
        {
            const Json::JsonValue* const count_member = find_member(element, "count");
            if (count_member == nullptr || !read_u32(*count_member, out.count) || out.count == 0
                || out.count > accessor_count)
            {
                set_error_text("glTF 导入：accessor.sparse.count 必须在 1..accessor.count 内");
                return AssetError::InvalidData;
            }
            const Json::JsonValue* const indices = find_member(element, "indices");
            const Json::JsonValue* const values = find_member(element, "values");
            if (indices == nullptr || !indices->is_object() || values == nullptr || !values->is_object())
            {
                set_error_text("glTF 导入：accessor.sparse 缺少 indices 或 values 对象");
                return AssetError::InvalidData;
            }
            const Json::JsonValue* const indices_view = find_member(*indices, "bufferView");
            if (indices_view == nullptr || !read_u32(*indices_view, out.indices_buffer_view)
                || out.indices_buffer_view >= views.size())
            {
                set_error_text("glTF 导入：sparse.indices.bufferView 越界或缺失");
                return AssetError::InvalidData;
            }
            bool has_offset = false;
            std::uint32_t offset = 0;
            if (!read_optional_u32(*indices, "byteOffset", offset, has_offset))
            {
                set_error_text("glTF 导入：sparse.indices.byteOffset 非法");
                return AssetError::InvalidData;
            }
            out.indices_byte_offset = offset;
            std::uint32_t indices_component = 0;
            const Json::JsonValue* const component_member = find_member(*indices, "componentType");
            if (component_member == nullptr || !read_u32(*component_member, indices_component))
            {
                set_error_text("glTF 导入：sparse.indices.componentType 缺失或非法");
                return AssetError::InvalidData;
            }
            if (indices_component != static_cast<std::uint32_t>(GltfComponentType::UnsignedByte)
                && indices_component != static_cast<std::uint32_t>(GltfComponentType::UnsignedShort)
                && indices_component != static_cast<std::uint32_t>(GltfComponentType::UnsignedInt))
            {
                set_error_text("glTF 导入：sparse.indices.componentType 只允许 UNSIGNED_BYTE/SHORT/INT");
                return AssetError::InvalidData;
            }
            out.indices_component_type = static_cast<GltfComponentType>(indices_component);

            const Json::JsonValue* const values_view = find_member(*values, "bufferView");
            if (values_view == nullptr || !read_u32(*values_view, out.values_buffer_view)
                || out.values_buffer_view >= views.size())
            {
                set_error_text("glTF 导入：sparse.values.bufferView 越界或缺失");
                return AssetError::InvalidData;
            }
            std::uint32_t values_offset = 0;
            bool has_values_offset = false;
            if (!read_optional_u32(*values, "byteOffset", values_offset, has_values_offset))
            {
                set_error_text("glTF 导入：sparse.values.byteOffset 非法");
                return AssetError::InvalidData;
            }
            out.values_byte_offset = values_offset;
            if (views[out.indices_buffer_view].has_byte_stride || views[out.values_buffer_view].has_byte_stride)
            {
                set_error_text("glTF 导入：sparse 引用的 bufferView 不得定义 byteStride");
                return AssetError::InvalidData;
            }
            out.present = true;
            return AssetError::None;
        }

        AssetError parse_accessors(const Json::JsonValue* section, const GltfImportLimits& limits,
                                   const std::vector<GltfBufferView>& views, std::vector<GltfAccessor>& out)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：accessors 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_accessors)
            {
                set_error_text("glTF 导入：accessor 数量超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(section->size());
            for (std::size_t index = 0; index < section->size(); ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：accessor 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfAccessor accessor{};
                std::uint32_t component_type = 0;
                const Json::JsonValue* const component_member = find_member(element, "componentType");
                if (component_member == nullptr || !read_u32(*component_member, component_type))
                {
                    set_error_text("glTF 导入：accessor.componentType 缺失或非法");
                    return AssetError::InvalidData;
                }
                switch (component_type)
                {
                case static_cast<std::uint32_t>(GltfComponentType::Byte):
                case static_cast<std::uint32_t>(GltfComponentType::UnsignedByte):
                case static_cast<std::uint32_t>(GltfComponentType::Short):
                case static_cast<std::uint32_t>(GltfComponentType::UnsignedShort):
                case static_cast<std::uint32_t>(GltfComponentType::UnsignedInt):
                case static_cast<std::uint32_t>(GltfComponentType::Float):
                    break;
                default:
                    set_error_text("glTF 导入：accessor.componentType 不在规范取值集内");
                    return AssetError::InvalidData;
                }
                accessor.component_type = static_cast<GltfComponentType>(component_type);

                const Json::JsonValue* const type_member = find_member(element, "type");
                if (type_member == nullptr || !type_member->is_string())
                {
                    set_error_text("glTF 导入：accessor.type 缺失或不是字符串");
                    return AssetError::InvalidData;
                }
                const std::string_view type_text = type_member->as_string();
                if (type_text == "SCALAR")      accessor.type = GltfAccessorType::Scalar;
                else if (type_text == "VEC2")   accessor.type = GltfAccessorType::Vec2;
                else if (type_text == "VEC3")   accessor.type = GltfAccessorType::Vec3;
                else if (type_text == "VEC4")   accessor.type = GltfAccessorType::Vec4;
                else if (type_text == "MAT2")   accessor.type = GltfAccessorType::Mat2;
                else if (type_text == "MAT3")   accessor.type = GltfAccessorType::Mat3;
                else if (type_text == "MAT4")   accessor.type = GltfAccessorType::Mat4;
                else
                {
                    set_error_text("glTF 导入：accessor.type 非法");
                    return AssetError::InvalidData;
                }

                const Json::JsonValue* const count_member = find_member(element, "count");
                if (count_member == nullptr || !read_u32(*count_member, accessor.count) || accessor.count == 0)
                {
                    set_error_text("glTF 导入：accessor.count 必须是正整数");
                    return AssetError::InvalidData;
                }
                std::uint32_t byte_offset = 0;
                bool has_offset = false;
                if (!read_optional_u32(element, "byteOffset", byte_offset, has_offset))
                {
                    set_error_text("glTF 导入：accessor.byteOffset 非法");
                    return AssetError::InvalidData;
                }
                accessor.byte_offset = byte_offset;

                const Json::JsonValue* const normalized_member = find_member(element, "normalized");
                if (normalized_member != nullptr && !read_bool(*normalized_member, accessor.normalized))
                {
                    set_error_text("glTF 导入：accessor.normalized 必须是布尔值");
                    return AssetError::InvalidData;
                }
                if (accessor.normalized && (accessor.component_type == GltfComponentType::Float
                    || accessor.component_type == GltfComponentType::UnsignedInt))
                {
                    set_error_text("glTF 导入：FLOAT 或 UNSIGNED_INT 的 accessor 不能标记 normalized");
                    return AssetError::InvalidData;
                }

                std::uint32_t buffer_view = 0;
                bool has_view = false;
                if (!read_optional_u32(element, "bufferView", buffer_view, has_view))
                {
                    set_error_text("glTF 导入：accessor.bufferView 非法");
                    return AssetError::InvalidData;
                }
                if (has_view)
                {
                    if (buffer_view >= views.size())
                    {
                        set_error_text("glTF 导入：accessor.bufferView 越界");
                        return AssetError::InvalidData;
                    }
                    accessor.has_buffer_view = true;
                    accessor.buffer_view = buffer_view;
                }
                else if (accessor.byte_offset != 0)
                {
                    set_error_text("glTF 导入：没有 bufferView 的 accessor 不得给出非零 byteOffset");
                    return AssetError::InvalidData;
                }

                const Json::JsonValue* const sparse_member = find_member(element, "sparse");
                if (sparse_member != nullptr)
                {
                    if (!sparse_member->is_object())
                    {
                        set_error_text("glTF 导入：accessor.sparse 必须是对象");
                        return AssetError::InvalidData;
                    }
                    const AssetError sparse_error = parse_sparse(*sparse_member, views, accessor.count,
                                                                 accessor.sparse);
                    if (sparse_error != AssetError::None)
                    {
                        return sparse_error;
                    }
                }
                out.push_back(accessor);
            }
            return AssetError::None;
        }

        AssetError parse_images(const Json::JsonValue* section, const GltfImportLimits& limits,
                                const std::vector<GltfBufferView>& views, std::vector<GltfImage>& out)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：images 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_images)
            {
                set_error_text("glTF 导入：image 数量超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(section->size());
            for (std::size_t index = 0; index < section->size(); ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：image 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfImage image{};
                std::string uri;
                bool has_uri = false;
                if (!read_optional_string(element, "uri", limits.max_uri_bytes, uri, has_uri))
                {
                    set_error_text("glTF 导入：image.uri 非法或超过长度上限");
                    return AssetError::InvalidData;
                }
                if (has_uri && uri.empty())
                {
                    set_error_text("glTF 导入：image.uri 不能为空串");
                    return AssetError::InvalidData;
                }
                std::uint32_t buffer_view = 0;
                bool has_view = false;
                if (!read_optional_u32(element, "bufferView", buffer_view, has_view))
                {
                    set_error_text("glTF 导入：image.bufferView 非法");
                    return AssetError::InvalidData;
                }
                if (has_view)
                {
                    if (buffer_view >= views.size())
                    {
                        set_error_text("glTF 导入：image.bufferView 越界");
                        return AssetError::InvalidData;
                    }
                    image.buffer_view = buffer_view;
                }
                if (has_uri == has_view)
                {
                    set_error_text("glTF 导入：image 必须且只能给 uri 或 bufferView 之一");
                    return AssetError::InvalidData;
                }
                image.has_uri = has_uri;
                image.uri = std::move(uri);
                out.push_back(std::move(image));
            }
            return AssetError::None;
        }

        AssetError parse_textures(const Json::JsonValue* section, const GltfImportLimits& limits,
                                  std::size_t image_count, std::vector<GltfTexture>& out)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：textures 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_textures)
            {
                set_error_text("glTF 导入：texture 数量超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(section->size());
            for (std::size_t index = 0; index < section->size(); ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：texture 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfTexture texture{};
                std::uint32_t source = 0;
                bool has_source = false;
                if (!read_optional_u32(element, "source", source, has_source))
                {
                    set_error_text("glTF 导入：texture.source 非法");
                    return AssetError::InvalidData;
                }
                if (has_source)
                {
                    if (source >= image_count)
                    {
                        set_error_text("glTF 导入：texture.source 越界");
                        return AssetError::InvalidData;
                    }
                    texture.source = source;
                }
                out.push_back(texture);
            }
            return AssetError::None;
        }

        AssetError parse_texture_info(const Json::JsonValue* member, std::size_t texture_count,
                                      GltfTextureInfo& out)
        {
            out = GltfTextureInfo{};
            if (member == nullptr)
            {
                return AssetError::None;
            }
            if (!member->is_object())
            {
                set_error_text("glTF 导入：纹理引用必须是对象");
                return AssetError::InvalidData;
            }
            std::uint32_t index = 0;
            const Json::JsonValue* const index_member = find_member(*member, "index");
            if (index_member == nullptr || !read_u32(*index_member, index) || index >= texture_count)
            {
                set_error_text("glTF 导入：纹理引用的 index 越界或缺失");
                return AssetError::InvalidData;
            }
            std::uint32_t tex_coord = 0;
            bool has_tex_coord = false;
            if (!read_optional_u32(*member, "texCoord", tex_coord, has_tex_coord))
            {
                set_error_text("glTF 导入：纹理引用的 texCoord 非法");
                return AssetError::InvalidData;
            }
            out.present = true;
            out.index = index;
            out.tex_coord = tex_coord;
            return AssetError::None;
        }

        AssetError parse_materials(const Json::JsonValue* section, const GltfImportLimits& limits,
                                   std::size_t texture_count, std::vector<GltfMaterial>& out)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：materials 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_materials)
            {
                set_error_text("glTF 导入：material 数量超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(section->size());
            for (std::size_t index = 0; index < section->size(); ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：material 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfMaterial material{};
                std::string name;
                bool has_name = false;
                if (!read_optional_string(element, "name", limits.max_name_bytes, name, has_name))
                {
                    set_error_text("glTF 导入：material.name 非法或超过长度上限");
                    return AssetError::InvalidData;
                }
                material.name = std::move(name);

                const Json::JsonValue* const pbr = find_member(element, "pbrMetallicRoughness");
                if (pbr != nullptr)
                {
                    if (!pbr->is_object())
                    {
                        set_error_text("glTF 导入：pbrMetallicRoughness 必须是对象");
                        return AssetError::InvalidData;
                    }
                    const Json::JsonValue* const base_color = find_member(*pbr, "baseColorFactor");
                    if (base_color != nullptr && !read_float_array(*base_color, material.base_color.data(), 4))
                    {
                        set_error_text("glTF 导入：baseColorFactor 必须是 4 个有限浮点");
                        return AssetError::InvalidData;
                    }
                    const Json::JsonValue* const metallic = find_member(*pbr, "metallicFactor");
                    if (metallic != nullptr && !read_float(*metallic, material.metallic))
                    {
                        set_error_text("glTF 导入：metallicFactor 非法");
                        return AssetError::InvalidData;
                    }
                    const Json::JsonValue* const roughness = find_member(*pbr, "roughnessFactor");
                    if (roughness != nullptr && !read_float(*roughness, material.roughness))
                    {
                        set_error_text("glTF 导入：roughnessFactor 非法");
                        return AssetError::InvalidData;
                    }
                    const AssetError base_color_error = parse_texture_info(
                        find_member(*pbr, "baseColorTexture"), texture_count, material.base_color_texture);
                    if (base_color_error != AssetError::None)
                    {
                        return base_color_error;
                    }
                    GltfTextureInfo metallic_roughness{};
                    const AssetError mr_error = parse_texture_info(
                        find_member(*pbr, "metallicRoughnessTexture"), texture_count, metallic_roughness);
                    if (mr_error != AssetError::None)
                    {
                        return mr_error;
                    }
                    material.has_metallic_roughness_texture = metallic_roughness.present;
                }

                const Json::JsonValue* const emissive = find_member(element, "emissiveFactor");
                if (emissive != nullptr && !read_float_array(*emissive, material.emissive.data(), 3))
                {
                    set_error_text("glTF 导入：emissiveFactor 必须是 3 个有限浮点");
                    return AssetError::InvalidData;
                }
                const AssetError emissive_error = parse_texture_info(
                    find_member(element, "emissiveTexture"), texture_count, material.emissive_texture);
                if (emissive_error != AssetError::None)
                {
                    return emissive_error;
                }
                const AssetError normal_error = parse_texture_info(
                    find_member(element, "normalTexture"), texture_count, material.normal_texture);
                if (normal_error != AssetError::None)
                {
                    return normal_error;
                }
                GltfTextureInfo occlusion{};
                const AssetError occlusion_error = parse_texture_info(
                    find_member(element, "occlusionTexture"), texture_count, occlusion);
                if (occlusion_error != AssetError::None)
                {
                    return occlusion_error;
                }
                material.has_occlusion_texture = occlusion.present;

                const Json::JsonValue* const alpha_mode = find_member(element, "alphaMode");
                if (alpha_mode != nullptr)
                {
                    if (!alpha_mode->is_string())
                    {
                        set_error_text("glTF 导入：alphaMode 必须是字符串");
                        return AssetError::InvalidData;
                    }
                    const std::string_view mode_text = alpha_mode->as_string();
                    if (mode_text == "OPAQUE")      material.alpha_mode = GltfMaterial::AlphaMode::Opaque;
                    else if (mode_text == "MASK")   material.alpha_mode = GltfMaterial::AlphaMode::Mask;
                    else if (mode_text == "BLEND")  material.alpha_mode = GltfMaterial::AlphaMode::Blend;
                    else
                    {
                        set_error_text("glTF 导入：alphaMode 取值非法");
                        return AssetError::InvalidData;
                    }
                }
                const Json::JsonValue* const double_sided = find_member(element, "doubleSided");
                if (double_sided != nullptr && !read_bool(*double_sided, material.double_sided))
                {
                    set_error_text("glTF 导入：doubleSided 必须是布尔值");
                    return AssetError::InvalidData;
                }
                out.push_back(std::move(material));
            }
            return AssetError::None;
        }

        AssetError parse_primitives(const Json::JsonValue& element, const GltfImportLimits& limits,
                                    std::size_t accessor_count, std::size_t material_count,
                                    std::vector<GltfPrimitive>& out)
        {
            const Json::JsonValue* const primitives = find_member(element, "primitives");
            if (primitives == nullptr || !primitives->is_array() || primitives->size() == 0)
            {
                set_error_text("glTF 导入：mesh.primitives 必须是非空数组");
                return AssetError::InvalidData;
            }
            if (primitives->size() > limits.max_primitives)
            {
                set_error_text("glTF 导入：单个 mesh 的图元数超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(primitives->size());
            for (std::size_t index = 0; index < primitives->size(); ++index)
            {
                const Json::JsonValue& primitive = (*primitives)[index];
                if (!primitive.is_object())
                {
                    set_error_text("glTF 导入：primitive 必须是对象");
                    return AssetError::InvalidData;
                }
                GltfPrimitive parsed{};
                const Json::JsonValue* const attributes = find_member(primitive, "attributes");
                if (attributes == nullptr || !attributes->is_object() || attributes->size() == 0)
                {
                    set_error_text("glTF 导入：primitive.attributes 必须是非空对象");
                    return AssetError::InvalidData;
                }
                if (attributes->size() > limits.max_attributes)
                {
                    set_error_text("glTF 导入：primitive 属性数超过配额");
                    return AssetError::OutOfBudget;
                }
                parsed.attributes.reserve(attributes->size());
                const Json::Detail::ObjectEntry* const entries_begin = attributes->members_begin();
                const Json::Detail::ObjectEntry* const entries_end = attributes->members_end();
                for (const Json::Detail::ObjectEntry* entry = entries_begin; entry != entries_end; ++entry)
                {
                    GltfAttribute attribute{};
                    const std::string_view key(entry->key, entry->key_length);
                    if (key.size() > limits.max_name_bytes)
                    {
                        set_error_text("glTF 导入：属性名超过长度上限");
                        return AssetError::OutOfBudget;
                    }
                    attribute.name.assign(key.data(), key.size());
                    if (!read_u32(entry->value, attribute.accessor) || attribute.accessor >= accessor_count)
                    {
                        set_error_text("glTF 导入：primitive 属性引用的 accessor 越界或非法");
                        return AssetError::InvalidData;
                    }
                    parsed.attributes.push_back(std::move(attribute));
                }

                std::uint32_t indices = 0;
                bool has_indices = false;
                if (!read_optional_u32(primitive, "indices", indices, has_indices))
                {
                    set_error_text("glTF 导入：primitive.indices 非法");
                    return AssetError::InvalidData;
                }
                if (has_indices)
                {
                    if (indices >= accessor_count)
                    {
                        set_error_text("glTF 导入：primitive.indices 越界");
                        return AssetError::InvalidData;
                    }
                    parsed.indices = indices;
                }
                std::uint32_t material = 0;
                bool has_material = false;
                if (!read_optional_u32(primitive, "material", material, has_material))
                {
                    set_error_text("glTF 导入：primitive.material 非法");
                    return AssetError::InvalidData;
                }
                if (has_material)
                {
                    if (material >= material_count)
                    {
                        set_error_text("glTF 导入：primitive.material 越界");
                        return AssetError::InvalidData;
                    }
                    parsed.material = material;
                }
                std::uint32_t mode = 4;
                bool has_mode = false;
                if (!read_optional_u32(primitive, "mode", mode, has_mode))
                {
                    set_error_text("glTF 导入：primitive.mode 非法");
                    return AssetError::InvalidData;
                }
                if (has_mode)
                {
                    if (mode > 6u)
                    {
                        set_error_text("glTF 导入：primitive.mode 不在 0..6 内");
                        return AssetError::InvalidData;
                    }
                    parsed.mode = mode;
                }
                out.push_back(std::move(parsed));
            }
            return AssetError::None;
        }

        AssetError parse_meshes(const Json::JsonValue* section, const GltfImportLimits& limits,
                                std::size_t accessor_count, std::size_t material_count,
                                std::vector<GltfMesh>& out, std::uint32_t& total_primitives)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：meshes 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_meshes)
            {
                set_error_text("glTF 导入：mesh 数量超过配额");
                return AssetError::OutOfBudget;
            }
            out.reserve(section->size());
            for (std::size_t index = 0; index < section->size(); ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：mesh 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfMesh mesh{};
                std::string name;
                bool has_name = false;
                if (!read_optional_string(element, "name", limits.max_name_bytes, name, has_name))
                {
                    set_error_text("glTF 导入：mesh.name 非法或超过长度上限");
                    return AssetError::InvalidData;
                }
                mesh.name = std::move(name);
                const AssetError primitives_error = parse_primitives(element, limits, accessor_count,
                                                                     material_count, mesh.primitives);
                if (primitives_error != AssetError::None)
                {
                    return primitives_error;
                }
                if (mesh.primitives.size() > limits.max_primitives - total_primitives)
                {
                    set_error_text("glTF 导入：文档内图元总数超过配额");
                    return AssetError::OutOfBudget;
                }
                total_primitives += static_cast<std::uint32_t>(mesh.primitives.size());
                out.push_back(std::move(mesh));
            }
            return AssetError::None;
        }

        AssetError parse_nodes(const Json::JsonValue* section, const GltfImportLimits& limits,
                               std::size_t mesh_count, std::vector<GltfNode>& out)
        {
            if (section == nullptr)
            {
                return AssetError::None;
            }
            if (!section->is_array())
            {
                set_error_text("glTF 导入：nodes 必须是数组");
                return AssetError::InvalidData;
            }
            if (section->size() > limits.max_nodes)
            {
                set_error_text("glTF 导入：node 数量超过配额");
                return AssetError::OutOfBudget;
            }
            const std::size_t node_count = section->size();
            out.reserve(node_count);
            for (std::size_t index = 0; index < node_count; ++index)
            {
                const Json::JsonValue& element = (*section)[index];
                if (!element.is_object())
                {
                    set_error_text("glTF 导入：node 条目必须是对象");
                    return AssetError::InvalidData;
                }
                GltfNode node{};
                std::string name;
                bool has_name = false;
                if (!read_optional_string(element, "name", limits.max_name_bytes, name, has_name))
                {
                    set_error_text("glTF 导入：node.name 非法或超过长度上限");
                    return AssetError::InvalidData;
                }
                node.name = std::move(name);

                const Json::JsonValue* const children = find_member(element, "children");
                if (children != nullptr)
                {
                    if (!children->is_array() || children->size() > node_count)
                    {
                        set_error_text("glTF 导入：node.children 必须是数组且长度不超过节点数");
                        return AssetError::InvalidData;
                    }
                    node.children.reserve(children->size());
                    for (std::size_t child_index = 0; child_index < children->size(); ++child_index)
                    {
                        std::uint32_t child = 0;
                        if (!read_u32((*children)[child_index], child) || child >= node_count)
                        {
                            set_error_text("glTF 导入：node.children 引用越界或非法");
                            return AssetError::InvalidData;
                        }
                        node.children.push_back(child);
                    }
                }

                std::uint32_t mesh = 0;
                bool has_mesh = false;
                if (!read_optional_u32(element, "mesh", mesh, has_mesh))
                {
                    set_error_text("glTF 导入：node.mesh 非法");
                    return AssetError::InvalidData;
                }
                if (has_mesh)
                {
                    if (mesh >= mesh_count)
                    {
                        set_error_text("glTF 导入：node.mesh 越界");
                        return AssetError::InvalidData;
                    }
                    node.mesh = mesh;
                }

                const Json::JsonValue* const matrix = find_member(element, "matrix");
                if (matrix != nullptr)
                {
                    if (!read_float_array(*matrix, node.matrix.data(), 16))
                    {
                        set_error_text("glTF 导入：node.matrix 必须是 16 个有限浮点");
                        return AssetError::InvalidData;
                    }
                    node.has_matrix = true;
                }
                bool has_trs = false;
                const Json::JsonValue* const translation = find_member(element, "translation");
                if (translation != nullptr)
                {
                    if (!read_float_array(*translation, node.translation.data(), 3))
                    {
                        set_error_text("glTF 导入：node.translation 必须是 3 个有限浮点");
                        return AssetError::InvalidData;
                    }
                    has_trs = true;
                }
                const Json::JsonValue* const rotation = find_member(element, "rotation");
                if (rotation != nullptr)
                {
                    if (!read_float_array(*rotation, node.rotation.data(), 4))
                    {
                        set_error_text("glTF 导入：node.rotation 必须是 4 个有限浮点");
                        return AssetError::InvalidData;
                    }
                    has_trs = true;
                }
                const Json::JsonValue* const scale = find_member(element, "scale");
                if (scale != nullptr)
                {
                    if (!read_float_array(*scale, node.scale.data(), 3))
                    {
                        set_error_text("glTF 导入：node.scale 必须是 3 个有限浮点");
                        return AssetError::InvalidData;
                    }
                    has_trs = true;
                }
                if (node.has_matrix && has_trs)
                {
                    set_error_text("glTF 导入：node 的 matrix 与 TRS 互斥");
                    return AssetError::InvalidData;
                }
                node.has_trs = has_trs;
                out.push_back(std::move(node));
            }
            return AssetError::None;
        }

        AssetError validate_asset_version(const Json::JsonValue& root)
        {
            const Json::JsonValue* const asset = find_member(root, "asset");
            if (asset == nullptr || !asset->is_object())
            {
                set_error_text("glTF 导入：缺少 asset 对象");
                return AssetError::InvalidData;
            }
            const Json::JsonValue* const version = find_member(*asset, "version");
            if (version == nullptr || !version->is_string())
            {
                set_error_text("glTF 导入：asset.version 缺失或不是字符串");
                return AssetError::InvalidData;
            }
            std::uint32_t major = 0;
            std::uint32_t minor = 0;
            if (!parse_version_string(version->as_string(), major, minor))
            {
                set_error_text("glTF 导入：asset.version 不是合法版本号");
                return AssetError::InvalidData;
            }
            if (major != 2u || minor != 0u)
            {
                set_error_text("glTF 导入：只支持 glTF 2.0 版本");
                return AssetError::UnsupportedVersion;
            }
            const Json::JsonValue* const min_version = find_member(*asset, "minVersion");
            if (min_version != nullptr)
            {
                if (!min_version->is_string()
                    || !parse_version_string(min_version->as_string(), major, minor))
                {
                    set_error_text("glTF 导入：asset.minVersion 不是合法版本号");
                    return AssetError::InvalidData;
                }
                if (major > 2u || (major == 2u && minor > 0u))
                {
                    set_error_text("glTF 导入：asset.minVersion 高于已支持的 2.0");
                    return AssetError::UnsupportedVersion;
                }
            }
            return AssetError::None;
        }

        AssetError validate_extensions(const Json::JsonValue& root)
        {
            const Json::JsonValue* const required = find_member(root, "extensionsRequired");
            if (required != nullptr)
            {
                if (!required->is_array())
                {
                    set_error_text("glTF 导入：extensionsRequired 必须是数组");
                    return AssetError::InvalidData;
                }
                for (std::size_t index = 0; index < required->size(); ++index)
                {
                    if (!(*required)[index].is_string())
                    {
                        set_error_text("glTF 导入：extensionsRequired 元素必须是字符串");
                        return AssetError::InvalidData;
                    }
                }
                if (required->size() != 0)
                {
                    set_error_text("glTF 导入：extensionsRequired 含当前不支持的必需扩展");
                    return AssetError::UnsupportedOperation;
                }
            }
            const Json::JsonValue* const used = find_member(root, "extensionsUsed");
            if (used != nullptr)
            {
                if (!used->is_array())
                {
                    set_error_text("glTF 导入：extensionsUsed 必须是数组");
                    return AssetError::InvalidData;
                }
                for (std::size_t index = 0; index < used->size(); ++index)
                {
                    if (!(*used)[index].is_string())
                    {
                        set_error_text("glTF 导入：extensionsUsed 元素必须是字符串");
                        return AssetError::InvalidData;
                    }
                }
            }
            return AssetError::None;
        }
    } // namespace

    Result<GltfDocument> parse_gltf_document(ByteView input, const GltfImportLimits& limits)
    {
        if (input.size > limits.max_source_bytes)
        {
            set_error_text("glTF 导入：输入字节数超过配额");
            return AssetError::OutOfBudget;
        }

        std::string_view json_text;
        ByteView bin{};
        bool has_bin = false;
        const AssetError container_error = extract_container(input, limits, json_text, bin, has_bin);
        if (container_error != AssetError::None)
        {
            return container_error;
        }
        if (!Types::is_valid_utf8(reinterpret_cast<const std::byte*>(json_text.data()), json_text.size()))
        {
            set_error_text("glTF 导入：JSON 文本不是合法 UTF-8");
            return AssetError::InvalidData;
        }

        Json::JsonDocument json;
        if (!json.is_ready())
        {
            set_error_text("glTF 导入：JSON 文档分配器不可用");
            return AssetError::OutOfBudget;
        }
        Json::JsonParseError parse_error{};
        const Json::JsonError json_error = Json::parse_non_owning(json, json_text, &parse_error);
        if (json_error != Json::JsonError::none)
        {
            if (json_error == Json::JsonError::out_of_memory)
            {
                set_error_text("glTF 导入：JSON 解析内存不足");
                return AssetError::OutOfBudget;
            }
            set_error_text("glTF 导入：JSON 语法非法（非 RFC 8259）");
            return AssetError::InvalidData;
        }
        const Json::JsonValue& root = json.root();
        if (!root.is_object())
        {
            set_error_text("glTF 导入：JSON 根值必须是对象");
            return AssetError::InvalidData;
        }

        AssetError error = validate_asset_version(root);
        if (error != AssetError::None)
        {
            return error;
        }
        error = validate_extensions(root);
        if (error != AssetError::None)
        {
            return error;
        }

        GltfDocument document{};
        document.has_glb_bin = has_bin;
        document.glb_bin = bin;

        error = parse_buffers(find_member(root, "buffers"), limits, document.buffers);
        if (error != AssetError::None)
        {
            return error;
        }
        error = parse_buffer_views(find_member(root, "bufferViews"), limits, document.buffers,
                                   document.buffer_views);
        if (error != AssetError::None)
        {
            return error;
        }
        error = parse_accessors(find_member(root, "accessors"), limits, document.buffer_views,
                                document.accessors);
        if (error != AssetError::None)
        {
            return error;
        }
        error = parse_images(find_member(root, "images"), limits, document.buffer_views, document.images);
        if (error != AssetError::None)
        {
            return error;
        }
        error = parse_textures(find_member(root, "textures"), limits, document.images.size(),
                               document.textures);
        if (error != AssetError::None)
        {
            return error;
        }
        error = parse_materials(find_member(root, "materials"), limits, document.textures.size(),
                                document.materials);
        if (error != AssetError::None)
        {
            return error;
        }
        std::uint32_t total_primitives = 0;
        error = parse_meshes(find_member(root, "meshes"), limits, document.accessors.size(),
                             document.materials.size(), document.meshes, total_primitives);
        if (error != AssetError::None)
        {
            return error;
        }
        error = parse_nodes(find_member(root, "nodes"), limits, document.meshes.size(), document.nodes);
        if (error != AssetError::None)
        {
            return error;
        }
        return document;
    }

    ProbeResult probe_gltf_json(ByteView prefix) noexcept
    {
        if (prefix.data == nullptr || prefix.size == 0)
        {
            return ProbeResult::NoMatch;
        }
        const char* const bytes = reinterpret_cast<const char*>(prefix.data);
        std::size_t offset = 0;
        if (prefix.size >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF
            && static_cast<unsigned char>(bytes[1]) == 0xBB
            && static_cast<unsigned char>(bytes[2]) == 0xBF)
        {
            offset = 3;
        }
        while (offset < prefix.size && (bytes[offset] == ' ' || bytes[offset] == '\t' || bytes[offset] == '\n'
            || bytes[offset] == '\r'))
        {
            ++offset;
        }
        if (offset >= prefix.size)
        {
            return ProbeResult::NoMatch;
        }
        return bytes[offset] == '{' ? ProbeResult::Match : ProbeResult::NoMatch;
    }

    ProbeResult probe_glb(ByteView prefix) noexcept
    {
        return is_glb_magic(prefix) ? ProbeResult::Match : ProbeResult::NoMatch;
    }
} // namespace ID::Asset::Detail
