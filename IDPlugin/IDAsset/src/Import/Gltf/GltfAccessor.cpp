#include "Import/Gltf/GltfAccessor.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Gltf/GltfBuffer.hpp"
#include "Import/Gltf/GltfDocument.hpp"

/**
 *  IDAsset 内部：glTF accessor 读取实现（顶点流与索引流）。
 *
 *  - 类型/编码规则：POSITION/NORMAL/TANGENT 只接受 FLOAT 且不得 normalized；TEXCOORD_0 接受
 *    FLOAT 或归一化 UNSIGNED_BYTE/UNSIGNED_SHORT 的 VEC2；COLOR_0 接受 FLOAT 或归一化
 *    UNSIGNED_BYTE/UNSIGNED_SHORT 的 VEC3/VEC4（VEC3 补 alpha=1）；
 *  - 支持 bufferView 的 byteOffset 与 byteStride（步长必须不小于元素字节数）、缺省 bufferView
 *    的零初始化与 sparse 覆盖（稀疏索引严格递增且在界内）；
 *  - 全部范围检查用 64 位受检运算，检查先于对输出向量的扩容；字节按小端显式解码。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        // 把 bufferView 解析为受限字节视图；失败写错误文本
        AssetError resolve_view_bytes(const GltfDocument& document, GltfBufferStore& buffers,
                                      std::uint32_t view_index, ByteView& out)
        {
            out = {};
            if (view_index >= document.buffer_views.size())
            {
                set_error_text("glTF 导入：bufferView 下标越界");
                return AssetError::InvalidData;
            }
            const GltfBufferView& view = document.buffer_views[view_index];
            ByteView buffer{};
            const AssetError resolve_error = buffers.resolve(view.buffer, buffer);
            if (resolve_error != AssetError::None)
            {
                return resolve_error;
            }
            std::uint64_t end = 0;
            if (view.byte_length == 0 || !gltf_checked_add(view.byte_offset, view.byte_length, end)
                || end > static_cast<std::uint64_t>(buffer.size))
            {
                set_error_text("glTF 导入：bufferView 范围越出 buffer");
                return AssetError::InvalidData;
            }
            out.data = buffer.data + view.byte_offset;
            out.size = static_cast<std::size_t>(view.byte_length);
            return AssetError::None;
        }

        float float_component(const std::byte* source, GltfComponentType component_type, bool normalized) noexcept
        {
            switch (component_type)
            {
            case GltfComponentType::Float:
                return gltf_load_f32_le(source);
            case GltfComponentType::UnsignedByte:
            {
                const float value = static_cast<float>(gltf_load_u8(source));
                return normalized ? value / 255.0f : value;
            }
            case GltfComponentType::UnsignedShort:
            {
                const float value = static_cast<float>(gltf_load_u16_le(source));
                return normalized ? value / 65535.0f : value;
            }
            default:
                return 0.0f;
            }
        }

        std::uint32_t index_value(const std::byte* source, GltfComponentType component_type) noexcept
        {
            switch (component_type)
            {
            case GltfComponentType::UnsignedByte:
                return static_cast<std::uint32_t>(gltf_load_u8(source));
            case GltfComponentType::UnsignedShort:
                return static_cast<std::uint32_t>(gltf_load_u16_le(source));
            case GltfComponentType::UnsignedInt:
                return gltf_load_u32_le(source);
            default:
                return 0;
            }
        }

        // 把单元素原始字节解码为输出分量；VEC3 颜色补 alpha=1
        void write_float_element(const std::byte* source, GltfComponentType component_type, bool normalized,
                                 std::uint32_t input_components, std::uint32_t output_components,
                                 float* destination) noexcept
        {
            const std::uint32_t component_size = gltf_component_size(component_type);
            for (std::uint32_t component = 0; component < input_components; ++component)
            {
                destination[component] = float_component(source + component * component_size,
                                                         component_type, normalized);
            }
            if (output_components == 4u && input_components == 3u)
            {
                destination[3] = 1.0f;
            }
        }

        // 元素大小与 64 位范围检查：返回该 accessor 的步长与起始偏移
        AssetError validate_element_layout(const GltfBufferView& view, std::uint64_t byte_offset,
                                           std::uint32_t count, std::uint64_t element_size,
                                           std::uint64_t& out_stride)
        {
            std::uint64_t stride = element_size;
            if (view.has_byte_stride)
            {
                if (view.byte_stride < element_size)
                {
                    set_error_text("glTF 导入：bufferView.byteStride 小于 accessor 元素字节数");
                    return AssetError::InvalidData;
                }
                stride = view.byte_stride;
            }
            if (byte_offset > static_cast<std::uint64_t>(view.byte_length))
            {
                set_error_text("glTF 导入：accessor.byteOffset 越出 bufferView");
                return AssetError::InvalidData;
            }
            std::uint64_t tail = element_size;
            if (count > 1u)
            {
                std::uint64_t stepped = 0;
                if (!gltf_checked_mul(static_cast<std::uint64_t>(count - 1u), stride, stepped)
                    || !gltf_checked_add(stepped, element_size, tail))
                {
                    set_error_text("glTF 导入：accessor 元素范围溢出");
                    return AssetError::InvalidData;
                }
            }
            std::uint64_t end = 0;
            if (!gltf_checked_add(byte_offset, tail, end)
                || end > static_cast<std::uint64_t>(view.byte_length))
            {
                set_error_text("glTF 导入：accessor 元素范围越出 bufferView");
                return AssetError::InvalidData;
            }
            out_stride = stride;
            return AssetError::None;
        }

        AssetError validate_sparse_layout(const GltfDocument& document, const GltfAccessor& accessor,
                                          std::uint64_t element_size, const GltfSparseAccessor& sparse)
        {
            const std::uint32_t index_component_size = gltf_component_size(sparse.indices_component_type);
            if (index_component_size == 0)
            {
                set_error_text("glTF 导入：sparse 索引编码非法");
                return AssetError::InvalidData;
            }
            if (document.buffer_views[sparse.indices_buffer_view].has_byte_stride
                || document.buffer_views[sparse.values_buffer_view].has_byte_stride)
            {
                set_error_text("glTF 导入：sparse 引用的 bufferView 不得定义 byteStride");
                return AssetError::InvalidData;
            }
            std::uint64_t indices_span = 0;
            std::uint64_t values_span = 0;
            if (!gltf_checked_mul(sparse.count, index_component_size, indices_span)
                || !gltf_checked_mul(sparse.count, element_size, values_span))
            {
                set_error_text("glTF 导入：sparse 范围溢出");
                return AssetError::InvalidData;
            }
            const std::uint64_t indices_end = [&]() noexcept
            {
                std::uint64_t value = 0;
                return gltf_checked_add(sparse.indices_byte_offset, indices_span, value) ? value : ~std::uint64_t{ 0 };
            }();
            const std::uint64_t values_end = [&]() noexcept
            {
                std::uint64_t value = 0;
                return gltf_checked_add(sparse.values_byte_offset, values_span, value) ? value : ~std::uint64_t{ 0 };
            }();
            if (indices_end > document.buffer_views[sparse.indices_buffer_view].byte_length
                || values_end > document.buffer_views[sparse.values_buffer_view].byte_length)
            {
                set_error_text("glTF 导入：sparse 数据越出 bufferView");
                return AssetError::InvalidData;
            }
            (void)accessor;
            return AssetError::None;
        }

        bool resolve_vertex_format(const GltfAccessor& accessor, GltfVertexSemantic semantic,
                                   std::uint32_t& input_components, std::uint32_t& output_components) noexcept
        {
            const bool is_float = accessor.component_type == GltfComponentType::Float && !accessor.normalized;
            const bool is_normalized_unsigned = (accessor.component_type == GltfComponentType::UnsignedByte
                    || accessor.component_type == GltfComponentType::UnsignedShort) && accessor.normalized;
            switch (semantic)
            {
            case GltfVertexSemantic::Position:
            case GltfVertexSemantic::Normal:
                if (accessor.type != GltfAccessorType::Vec3 || !is_float)
                {
                    return false;
                }
                input_components = 3;
                output_components = 3;
                return true;
            case GltfVertexSemantic::Tangent:
                if (accessor.type != GltfAccessorType::Vec4 || !is_float)
                {
                    return false;
                }
                input_components = 4;
                output_components = 4;
                return true;
            case GltfVertexSemantic::TexCoord:
                if (accessor.type != GltfAccessorType::Vec2 || !(is_float || is_normalized_unsigned))
                {
                    return false;
                }
                input_components = 2;
                output_components = 2;
                return true;
            case GltfVertexSemantic::Color:
                if ((accessor.type != GltfAccessorType::Vec3 && accessor.type != GltfAccessorType::Vec4)
                    || !(is_float || is_normalized_unsigned))
                {
                    return false;
                }
                input_components = accessor.type == GltfAccessorType::Vec3 ? 3u : 4u;
                output_components = 4;
                return true;
            default:
                return false;
            }
        }
    } // namespace

    AssetError read_gltf_vertex_stream(const GltfDocument& document, GltfBufferStore& buffers,
                                       std::uint32_t accessor_index, GltfVertexSemantic semantic,
                                       const GltfImportLimits& limits, std::vector<float>& out)
    {
        if (accessor_index >= document.accessors.size())
        {
            set_error_text("glTF 导入：顶点属性 accessor 下标越界");
            return AssetError::InvalidData;
        }
        const GltfAccessor& accessor = document.accessors[accessor_index];
        std::uint32_t input_components = 0;
        std::uint32_t output_components = 0;
        if (semantic == GltfVertexSemantic::Count
            || !resolve_vertex_format(accessor, semantic, input_components, output_components))
        {
            set_error_text("glTF 导入：顶点属性 accessor 的类型或编码不符合语义");
            return AssetError::InvalidData;
        }
        if (accessor.count > limits.max_vertices)
        {
            set_error_text("glTF 导入：顶点属性元素数超过顶点配额");
            return AssetError::OutOfBudget;
        }

        const std::uint32_t component_size = gltf_component_size(accessor.component_type);
        std::uint64_t element_size = 0;
        std::uint64_t append_floats = 0;
        if (component_size == 0
            || !gltf_checked_mul(input_components, component_size, element_size)
            || !gltf_checked_mul(accessor.count, output_components, append_floats))
        {
            set_error_text("glTF 导入：顶点属性元素范围溢出");
            return AssetError::InvalidData;
        }
        if (append_floats > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)) - out.size())
        {
            set_error_text("glTF 导入：顶点流输出长度溢出");
            return AssetError::OutOfBudget;
        }

        const std::size_t base = out.size();
        out.resize(base + static_cast<std::size_t>(append_floats));

        if (accessor.has_buffer_view)
        {
            const GltfBufferView& view = document.buffer_views[accessor.buffer_view];
            ByteView view_bytes{};
            const AssetError view_error = resolve_view_bytes(document, buffers, accessor.buffer_view, view_bytes);
            if (view_error != AssetError::None)
            {
                return view_error;
            }
            std::uint64_t stride = 0;
            const AssetError layout_error = validate_element_layout(view, accessor.byte_offset, accessor.count,
                                                                    element_size, stride);
            if (layout_error != AssetError::None)
            {
                return layout_error;
            }
            const std::byte* const base_pointer = view_bytes.data + accessor.byte_offset;
            for (std::uint32_t index = 0; index < accessor.count; ++index)
            {
                const std::byte* const source = base_pointer + static_cast<std::uint64_t>(index) * stride;
                write_float_element(source, accessor.component_type, accessor.normalized, input_components,
                                    output_components, out.data() + base + static_cast<std::size_t>(index) * output_components);
            }
        }
        else if (semantic == GltfVertexSemantic::Color && input_components == 3u)
        {
            // 缺省 bufferView 的元素零初始化；VEC3 颜色按规范补 alpha=1
            for (std::uint32_t index = 0; index < accessor.count; ++index)
            {
                out[base + static_cast<std::size_t>(index) * output_components + 3u] = 1.0f;
            }
        }

        if (accessor.sparse.present)
        {
            const GltfSparseAccessor& sparse = accessor.sparse;
            const AssetError sparse_layout_error = validate_sparse_layout(document, accessor, element_size, sparse);
            if (sparse_layout_error != AssetError::None)
            {
                return sparse_layout_error;
            }
            ByteView indices_view{};
            ByteView values_view{};
            AssetError sparse_error = resolve_view_bytes(document, buffers, sparse.indices_buffer_view, indices_view);
            if (sparse_error != AssetError::None)
            {
                return sparse_error;
            }
            sparse_error = resolve_view_bytes(document, buffers, sparse.values_buffer_view, values_view);
            if (sparse_error != AssetError::None)
            {
                return sparse_error;
            }
            const std::uint32_t index_component_size = gltf_component_size(sparse.indices_component_type);
            const std::byte* const indices_base = indices_view.data + sparse.indices_byte_offset;
            const std::byte* const values_base = values_view.data + sparse.values_byte_offset;
            std::uint32_t previous_index = 0;
            for (std::uint32_t element = 0; element < sparse.count; ++element)
            {
                const std::uint32_t target = index_value(
                    indices_base + static_cast<std::uint64_t>(element) * index_component_size,
                    sparse.indices_component_type);
                if (target >= accessor.count)
                {
                    set_error_text("glTF 导入：sparse 索引越出 accessor.count");
                    return AssetError::InvalidData;
                }
                if (element != 0 && target <= previous_index)
                {
                    set_error_text("glTF 导入：sparse 索引必须严格递增");
                    return AssetError::InvalidData;
                }
                previous_index = target;
                const std::byte* const source = values_base + static_cast<std::uint64_t>(element) * element_size;
                write_float_element(source, accessor.component_type, accessor.normalized, input_components,
                                    output_components,
                                    out.data() + base + static_cast<std::size_t>(target) * output_components);
            }
        }
        return AssetError::None;
    }

    AssetError read_gltf_index_stream(const GltfDocument& document, GltfBufferStore& buffers,
                                      std::uint32_t accessor_index, const GltfImportLimits& limits,
                                      std::vector<std::uint32_t>& out)
    {
        if (accessor_index >= document.accessors.size())
        {
            set_error_text("glTF 导入：索引 accessor 下标越界");
            return AssetError::InvalidData;
        }
        const GltfAccessor& accessor = document.accessors[accessor_index];
        const bool valid_component = accessor.component_type == GltfComponentType::UnsignedByte
            || accessor.component_type == GltfComponentType::UnsignedShort
            || accessor.component_type == GltfComponentType::UnsignedInt;
        if (accessor.type != GltfAccessorType::Scalar || !valid_component || accessor.normalized)
        {
            set_error_text("glTF 导入：索引 accessor 必须是未归一化的 UNSIGNED_BYTE/SHORT/INT SCALAR");
            return AssetError::InvalidData;
        }
        if (accessor.count > limits.max_indices)
        {
            set_error_text("glTF 导入：索引元素数超过索引配额");
            return AssetError::OutOfBudget;
        }
        if (static_cast<std::size_t>(accessor.count) > static_cast<std::size_t>(-1) - out.size())
        {
            set_error_text("glTF 导入：索引流输出长度溢出");
            return AssetError::OutOfBudget;
        }
        const std::uint32_t component_size = gltf_component_size(accessor.component_type);
        const std::size_t base = out.size();
        out.resize(base + accessor.count);

        if (accessor.has_buffer_view)
        {
            const GltfBufferView& view = document.buffer_views[accessor.buffer_view];
            ByteView view_bytes{};
            const AssetError view_error = resolve_view_bytes(document, buffers, accessor.buffer_view, view_bytes);
            if (view_error != AssetError::None)
            {
                return view_error;
            }
            std::uint64_t stride = 0;
            const AssetError layout_error = validate_element_layout(view, accessor.byte_offset, accessor.count,
                                                                    component_size, stride);
            if (layout_error != AssetError::None)
            {
                return layout_error;
            }
            const std::byte* const base_pointer = view_bytes.data + accessor.byte_offset;
            for (std::uint32_t index = 0; index < accessor.count; ++index)
            {
                const std::byte* const source = base_pointer + static_cast<std::uint64_t>(index) * stride;
                out[base + index] = index_value(source, accessor.component_type);
            }
        }

        if (accessor.sparse.present)
        {
            const GltfSparseAccessor& sparse = accessor.sparse;
            const AssetError sparse_layout_error = validate_sparse_layout(document, accessor, component_size, sparse);
            if (sparse_layout_error != AssetError::None)
            {
                return sparse_layout_error;
            }
            ByteView indices_view{};
            ByteView values_view{};
            AssetError sparse_error = resolve_view_bytes(document, buffers, sparse.indices_buffer_view, indices_view);
            if (sparse_error != AssetError::None)
            {
                return sparse_error;
            }
            sparse_error = resolve_view_bytes(document, buffers, sparse.values_buffer_view, values_view);
            if (sparse_error != AssetError::None)
            {
                return sparse_error;
            }
            const std::uint32_t index_component_size = gltf_component_size(sparse.indices_component_type);
            const std::byte* const indices_base = indices_view.data + sparse.indices_byte_offset;
            const std::byte* const values_base = values_view.data + sparse.values_byte_offset;
            std::uint32_t previous_index = 0;
            for (std::uint32_t element = 0; element < sparse.count; ++element)
            {
                const std::uint32_t target = index_value(
                    indices_base + static_cast<std::uint64_t>(element) * index_component_size,
                    sparse.indices_component_type);
                if (target >= accessor.count)
                {
                    set_error_text("glTF 导入：sparse 索引越出 accessor.count");
                    return AssetError::InvalidData;
                }
                if (element != 0 && target <= previous_index)
                {
                    set_error_text("glTF 导入：sparse 索引必须严格递增");
                    return AssetError::InvalidData;
                }
                previous_index = target;
                const std::byte* const source = values_base + static_cast<std::uint64_t>(element) * component_size;
                out[base + target] = index_value(source, accessor.component_type);
            }
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
