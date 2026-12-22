#include "Import/Mesh/StlImport.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Mesh/ImportText.hpp"
#include "Types/Mesh/MeshValidate.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：STL（ASCII / 二进制）解析与 Mesh 构建实现。
 *
 *  - 两种格式共用同一三角缓冲与退化/法线/配额处理，再统一构建焊接、索引宽度、子网格与 AABB；
 *  - ASCII 语法按行状态机严格校验关键字、行内记号数、每面恰好 3 个顶点与 solid/endsolid 配对；
 *  - 二进制按固定 50 字节记录布局逐字段小端读取，长度以 64 位算术核对 84 + 50 × N。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        std::uint16_t read_u16_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[0]))
                 | static_cast<std::uint16_t>(static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[1])) << 8);
        }

        std::uint32_t read_u32_le(const std::byte* source) noexcept
        {
            const std::uint32_t b0 = std::to_integer<std::uint8_t>(source[0]);
            const std::uint32_t b1 = std::to_integer<std::uint8_t>(source[1]);
            const std::uint32_t b2 = std::to_integer<std::uint8_t>(source[2]);
            const std::uint32_t b3 = std::to_integer<std::uint8_t>(source[3]);
            return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
        }

        float read_float_le(const std::byte* source) noexcept
        {
            return std::bit_cast<float>(read_u32_le(source));
        }

        struct StlRawTriangles
        {
            std::vector<float>  vertices;           // 每三角 9 个分量（3 顶点 × xyz），已应用 unit_scale
            std::vector<float>  normals;            // 每三角 3 个分量（面法线）
            std::uint32_t       triangle_count = 0;
            ImportReport        report{};
        };

        std::uint64_t max_triangle_quota(const MeshImportLimits& limits) noexcept
        {
            const std::uint64_t vertex_limited = static_cast<std::uint64_t>(limits.max_vertices);
            const std::uint64_t index_limited = static_cast<std::uint64_t>(limits.max_indices);
            const std::uint64_t smaller = (vertex_limited < index_limited) ? vertex_limited : index_limited;
            return smaller / 3u;
        }

        // 单条 ASCII 行的小记号表；超过容量视为语法非法
        struct SmallTokens
        {
            std::array<std::string_view, 8> items{};
            std::size_t                     count = 0;
            bool                            overflow = false;
        };

        SmallTokens tokenize_line(std::string_view line) noexcept
        {
            SmallTokens result{};
            std::size_t cursor = 0;
            while (const std::optional<TokenView> token = next_token(line, cursor))
            {
                if (result.count >= result.items.size())
                {
                    result.overflow = true;
                    break;
                }
                result.items[result.count] = token->token;
                ++result.count;
                cursor = token->next;
            }
            return result;
        }

        bool parse_xyz(std::string_view first, std::string_view second, std::string_view third, float out[3])
        {
            const std::optional<float> x = parse_float_token(first);
            const std::optional<float> y = parse_float_token(second);
            const std::optional<float> z = parse_float_token(third);
            if (!x || !y || !z)
            {
                return false;
            }
            out[0] = *x;
            out[1] = *y;
            out[2] = *z;
            return true;
        }

        // 追加一个三角：检查配额与退化策略，按法线来源写入面法线
        AssetError append_triangle(StlRawTriangles& raw, const StlImportOptions& options, const float normal[3],
                                   const float vertices[9])
        {
            if (static_cast<std::uint64_t>(raw.triangle_count) >= max_triangle_quota(options.limits))
            {
                set_error_text("STL 解析：三角数量超过配额");
                return AssetError::OutOfBudget;
            }

            const double edge0_x = static_cast<double>(vertices[3]) - static_cast<double>(vertices[0]);
            const double edge0_y = static_cast<double>(vertices[4]) - static_cast<double>(vertices[1]);
            const double edge0_z = static_cast<double>(vertices[5]) - static_cast<double>(vertices[2]);
            const double edge1_x = static_cast<double>(vertices[6]) - static_cast<double>(vertices[0]);
            const double edge1_y = static_cast<double>(vertices[7]) - static_cast<double>(vertices[1]);
            const double edge1_z = static_cast<double>(vertices[8]) - static_cast<double>(vertices[2]);
            const double cross_x = edge0_y * edge1_z - edge0_z * edge1_y;
            const double cross_y = edge0_z * edge1_x - edge0_x * edge1_z;
            const double cross_z = edge0_x * edge1_y - edge0_y * edge1_x;

            if (cross_x == 0.0 && cross_y == 0.0 && cross_z == 0.0)
            {
                if (options.degenerate_policy == DegeneratePolicy::Reject)
                {
                    set_error_text("STL 解析：存在零面积（退化）三角形，按 Reject 策略拒绝");
                    return AssetError::InvalidData;
                }
                ++raw.report.degenerate_faces_skipped;
                return AssetError::None;
            }

            std::array<float, 3> stored_normal{ normal[0], normal[1], normal[2] };
            if (options.normal_source == StlNormalSource::RecomputeFromWinding)
            {
                const double length = std::sqrt(cross_x * cross_x + cross_y * cross_y + cross_z * cross_z);
                stored_normal[0] = static_cast<float>(cross_x / length);
                stored_normal[1] = static_cast<float>(cross_y / length);
                stored_normal[2] = static_cast<float>(cross_z / length);
                if (!std::isfinite(stored_normal[0]) || !std::isfinite(stored_normal[1]) || !std::isfinite(stored_normal[2]))
                {
                    set_error_text("STL 解析：重算法线得到非有限值");
                    return AssetError::InvalidData;
                }
                ++raw.report.recomputed_normals;
            }
            else
            {
                const double normal_length_sq = static_cast<double>(stored_normal[0]) * stored_normal[0]
                                              + static_cast<double>(stored_normal[1]) * stored_normal[1]
                                              + static_cast<double>(stored_normal[2]) * stored_normal[2];
                if (normal_length_sq == 0.0)
                {
                    ++raw.report.zero_normals;
                }
            }

            raw.vertices.insert(raw.vertices.end(), vertices, vertices + 9);
            raw.normals.insert(raw.normals.end(), stored_normal.begin(), stored_normal.end());
            ++raw.triangle_count;
            return AssetError::None;
        }

        // 缩放并校验一个顶点坐标
        bool scale_vertex(float coordinate[3], float unit_scale) noexcept
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const float scaled = coordinate[axis] * unit_scale;
                if (!std::isfinite(scaled))
                {
                    return false;
                }
                coordinate[axis] = scaled;
            }
            return true;
        }

        Result<StlRawTriangles> parse_ascii(std::span<const std::byte> bytes, const StlImportOptions& options)
        {
            if (!Types::is_valid_utf8(bytes.data(), bytes.size()))
            {
                set_error_text("STL ASCII 解析：源文本不是合法 UTF-8");
                return AssetError::InvalidData;
            }

            const std::string_view text = as_text_skip_bom(bytes);
            StlRawTriangles raw{};

            enum class State : std::uint8_t
            {
                BlockStart = 0,
                AfterSolid,
                AfterFacet,
                Vertices,
                AfterEndLoop,
            };

            State state = State::BlockStart;
            bool saw_solid = false;
            std::array<float, 3> facet_normal{ 0.0f, 0.0f, 0.0f };
            std::array<float, 9> vertex_values{};
            std::uint32_t vertex_count = 0;

            std::size_t cursor = 0;
            while (cursor < text.size())
            {
                const std::size_t newline = text.find('\n', cursor);
                const std::size_t line_end = (newline == std::string_view::npos) ? text.size() : newline;
                std::string_view line = text.substr(cursor, line_end - cursor);
                cursor = (newline == std::string_view::npos) ? text.size() : (newline + 1);

                std::size_t begin = 0;
                while (begin < line.size() && (line[begin] == ' ' || line[begin] == '\t' || line[begin] == '\r'))
                {
                    ++begin;
                }
                std::size_t end = line.size();
                while (end > begin && (line[end - 1] == ' ' || line[end - 1] == '\t' || line[end - 1] == '\r'))
                {
                    --end;
                }
                line = line.substr(begin, end - begin);
                if (line.empty())
                {
                    continue;
                }

                const std::string_view keyword = statement_keyword(line);
                const std::string_view rest = statement_rest(line);

                if (state == State::BlockStart)
                {
                    if (keyword != "solid")
                    {
                        set_error_text("STL ASCII 解析：在 solid 块外出现非 solid 语句");
                        return AssetError::InvalidData;
                    }
                    saw_solid = true;
                    state = State::AfterSolid;
                    continue;
                }
                if (state == State::AfterSolid)
                {
                    if (keyword == "endsolid")
                    {
                        state = State::BlockStart;
                        continue;
                    }
                    if (keyword != "facet")
                    {
                        set_error_text("STL ASCII 解析：solid 块内只允许 facet 或 endsolid");
                        return AssetError::InvalidData;
                    }
                    const SmallTokens tokens = tokenize_line(rest);
                    if (tokens.overflow || tokens.count != 4 || tokens.items[0] != "normal"
                        || !parse_xyz(tokens.items[1], tokens.items[2], tokens.items[3], facet_normal.data()))
                    {
                        set_error_text("STL ASCII 解析：facet normal 行必须是 normal 加三个有限浮点值");
                        return AssetError::InvalidData;
                    }
                    state = State::AfterFacet;
                    continue;
                }
                if (state == State::AfterFacet)
                {
                    if (keyword != "outer" || rest != "loop")
                    {
                        set_error_text("STL ASCII 解析：facet 之后必须是外层的 outer loop");
                        return AssetError::InvalidData;
                    }
                    vertex_count = 0;
                    state = State::Vertices;
                    continue;
                }
                if (state == State::Vertices)
                {
                    if (keyword == "vertex")
                    {
                        if (vertex_count >= 3)
                        {
                            set_error_text("STL ASCII 解析：一个 loop 必须恰好包含三个 vertex");
                            return AssetError::InvalidData;
                        }
                        const SmallTokens tokens = tokenize_line(rest);
                        if (tokens.overflow || tokens.count != 3
                            || !parse_xyz(tokens.items[0], tokens.items[1], tokens.items[2],
                                          &vertex_values[vertex_count * 3]))
                        {
                            set_error_text("STL ASCII 解析：vertex 行必须是三个有限浮点值");
                            return AssetError::InvalidData;
                        }
                        ++vertex_count;
                        continue;
                    }
                    if (keyword != "endloop" || !rest.empty() || vertex_count != 3)
                    {
                        set_error_text("STL ASCII 解析：loop 需要恰好三个 vertex 后以 endloop 结束");
                        return AssetError::InvalidData;
                    }
                    state = State::AfterEndLoop;
                    continue;
                }
                if (state == State::AfterEndLoop)
                {
                    if (keyword != "endfacet" || !rest.empty())
                    {
                        set_error_text("STL ASCII 解析：endloop 之后必须是 endfacet");
                        return AssetError::InvalidData;
                    }
                    for (std::uint32_t vertex = 0; vertex < 3; ++vertex)
                    {
                        if (!scale_vertex(&vertex_values[vertex * 3], options.unit_scale))
                        {
                            set_error_text("STL ASCII 解析：顶点坐标或尺度换算结果非有限");
                            return AssetError::InvalidData;
                        }
                    }
                    const AssetError appended = append_triangle(raw, options, facet_normal.data(), vertex_values.data());
                    if (appended != AssetError::None)
                    {
                        return appended;
                    }
                    state = State::AfterSolid;
                    continue;
                }
            }

            if (!saw_solid || state != State::BlockStart)
            {
                set_error_text("STL ASCII 解析：文本结束于未闭合的 solid/facet/loop");
                return AssetError::InvalidData;
            }
            return raw;
        }

        Result<StlRawTriangles> parse_binary(std::span<const std::byte> bytes, const StlImportOptions& options)
        {
            if (bytes.size() < 84)
            {
                set_error_text("STL 二进制解析：文件长度小于 84 字节头");
                return AssetError::InvalidData;
            }
            const std::uint32_t triangle_count = read_u32_le(bytes.data() + 80);
            const std::uint64_t expected_bytes = 84ull + 50ull * static_cast<std::uint64_t>(triangle_count);
            if (expected_bytes != static_cast<std::uint64_t>(bytes.size()))
            {
                set_error_text("STL 二进制解析：84 + 50 × triangle_count 与文件长度不符");
                return AssetError::InvalidData;
            }
            if (static_cast<std::uint64_t>(triangle_count) > max_triangle_quota(options.limits))
            {
                set_error_text("STL 二进制解析：三角数量超过配额");
                return AssetError::OutOfBudget;
            }

            StlRawTriangles raw{};
            raw.vertices.reserve(static_cast<std::size_t>(triangle_count) * 9);
            raw.normals.reserve(static_cast<std::size_t>(triangle_count) * 3);

            for (std::uint32_t index = 0; index < triangle_count; ++index)
            {
                const std::byte* const record = bytes.data() + 84 + static_cast<std::size_t>(index) * 50;
                std::array<float, 3> normal{};
                std::array<float, 9> vertices{};
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    normal[axis] = read_float_le(record + axis * 4);
                }
                for (std::size_t component = 0; component < 9; ++component)
                {
                    vertices[component] = read_float_le(record + 12 + component * 4);
                }
                const std::uint16_t attribute_bytes = read_u16_le(record + 48);

                for (const float value : normal)
                {
                    if (!std::isfinite(value))
                    {
                        set_error_text("STL 二进制解析：法线包含非有限值");
                        return AssetError::InvalidData;
                    }
                }
                for (const float value : vertices)
                {
                    if (!std::isfinite(value))
                    {
                        set_error_text("STL 二进制解析：顶点坐标包含非有限值");
                        return AssetError::InvalidData;
                    }
                }
                for (std::uint32_t vertex = 0; vertex < 3; ++vertex)
                {
                    if (!scale_vertex(&vertices[vertex * 3], options.unit_scale))
                    {
                        set_error_text("STL 二进制解析：尺度换算结果非有限");
                        return AssetError::InvalidData;
                    }
                }
                if (attribute_bytes != 0)
                {
                    ++raw.report.ignored_triangle_attributes;
                }

                const AssetError appended = append_triangle(raw, options, normal.data(), vertices.data());
                if (appended != AssetError::None)
                {
                    return appended;
                }
            }
            return raw;
        }

        struct StlVertexKey
        {
            std::array<std::uint32_t, 6> bits{};

            bool operator==(const StlVertexKey& other) const noexcept
            {
                return bits == other.bits;
            }
        };

        struct StlVertexKeyHash
        {
            std::size_t operator()(const StlVertexKey& key) const noexcept
            {
                std::uint64_t hash = 1469598103934665603ull;
                for (const std::uint32_t value : key.bits)
                {
                    hash ^= static_cast<std::uint64_t>(value);
                    hash *= 1099511628211ull;
                }
                return static_cast<std::size_t>(hash);
            }
        };

        Result<StlImportResult> finalize_stl(StlRawTriangles raw, const StlImportOptions& options, StlFormat detected)
        {
            StlImportResult result{};
            result.detected_format = detected;
            result.report = raw.report;

            MeshData& mesh = result.mesh;
            const std::size_t triangle_count = raw.triangle_count;
            if (triangle_count == 0)
            {
                return result;
            }

            if (options.weld == StlWeldMode::ExactPosition)
            {
                mesh.positions.reserve(triangle_count * 9);
                mesh.normals.reserve(triangle_count * 9);
                std::vector<std::uint32_t> indices;
                indices.reserve(triangle_count * 3);
                std::unordered_map<StlVertexKey, std::uint32_t, StlVertexKeyHash> weld_map;

                for (std::size_t triangle = 0; triangle < triangle_count; ++triangle)
                {
                    const float* const triangle_normal = &raw.normals[triangle * 3];
                    for (std::size_t corner = 0; corner < 3; ++corner)
                    {
                        const float* const position = &raw.vertices[triangle * 9 + corner * 3];
                        StlVertexKey key{};
                        key.bits[0] = std::bit_cast<std::uint32_t>(position[0]);
                        key.bits[1] = std::bit_cast<std::uint32_t>(position[1]);
                        key.bits[2] = std::bit_cast<std::uint32_t>(position[2]);
                        key.bits[3] = std::bit_cast<std::uint32_t>(triangle_normal[0]);
                        key.bits[4] = std::bit_cast<std::uint32_t>(triangle_normal[1]);
                        key.bits[5] = std::bit_cast<std::uint32_t>(triangle_normal[2]);

                        const auto found = weld_map.find(key);
                        if (found != weld_map.end())
                        {
                            indices.push_back(found->second);
                            continue;
                        }
                        const std::uint32_t new_index = static_cast<std::uint32_t>(mesh.positions.size() / 3);
                        weld_map.emplace(key, new_index);
                        mesh.positions.insert(mesh.positions.end(), position, position + 3);
                        mesh.normals.insert(mesh.normals.end(), triangle_normal, triangle_normal + 3);
                        indices.push_back(new_index);
                    }
                }
                result.report.welded_vertices = static_cast<std::uint32_t>(triangle_count * 3 - mesh.positions.size() / 3);

                const std::size_t vertex_count = mesh.positions.size() / 3;
                if (vertex_count <= 65536)
                {
                    mesh.indices16.reserve(indices.size());
                    for (const std::uint32_t index : indices)
                    {
                        mesh.indices16.push_back(static_cast<std::uint16_t>(index));
                    }
                }
                else
                {
                    mesh.indices32 = std::move(indices);
                }
            }
            else
            {
                mesh.positions = std::move(raw.vertices);
                mesh.normals.resize(triangle_count * 9);
                for (std::size_t triangle = 0; triangle < triangle_count; ++triangle)
                {
                    for (std::size_t corner = 0; corner < 3; ++corner)
                    {
                        for (std::size_t axis = 0; axis < 3; ++axis)
                        {
                            mesh.normals[triangle * 9 + corner * 3 + axis] = raw.normals[triangle * 3 + axis];
                        }
                    }
                }
                const std::size_t vertex_count = triangle_count * 3;
                if (vertex_count <= 65536)
                {
                    mesh.indices16.resize(vertex_count);
                    for (std::size_t i = 0; i < vertex_count; ++i)
                    {
                        mesh.indices16[i] = static_cast<std::uint16_t>(i);
                    }
                }
                else
                {
                    mesh.indices32.resize(vertex_count);
                    for (std::size_t i = 0; i < vertex_count; ++i)
                    {
                        mesh.indices32[i] = static_cast<std::uint32_t>(i);
                    }
                }
            }

            MeshSubmesh submesh{};
            submesh.first_index = 0;
            submesh.index_count = static_cast<std::uint32_t>(triangle_count * 3);
            submesh.material_slot = kMeshNoMaterialSlot;
            submesh.topology = MeshTopology::TriangleList;
            mesh.submeshes.push_back(submesh);
            mesh.bounds = compute_mesh_bounds(std::span<const float>(mesh.positions));

            const Result<void> validated = validate_mesh_data(mesh);
            if (!validated)
            {
                return validated.error();
            }
            return result;
        }
    } // namespace

    Result<StlImportResult> import_stl(std::span<const std::byte> bytes, const StlImportOptions& options)
    {
        if (!std::isfinite(options.unit_scale) || options.unit_scale <= 0.0f)
        {
            set_error_text("STL 解析：unit_scale 必须是正有限浮点值");
            return AssetError::InvalidData;
        }
        if (bytes.size() > options.limits.max_source_bytes)
        {
            set_error_text("STL 解析：源字节数超过配额");
            return AssetError::OutOfBudget;
        }

        if (options.format == StlFormat::Ascii)
        {
            Result<StlRawTriangles> raw = parse_ascii(bytes, options);
            if (!raw)
            {
                return raw.error();
            }
            return finalize_stl(std::move(raw).value(), options, StlFormat::Ascii);
        }
        if (options.format == StlFormat::Binary)
        {
            Result<StlRawTriangles> raw = parse_binary(bytes, options);
            if (!raw)
            {
                return raw.error();
            }
            return finalize_stl(std::move(raw).value(), options, StlFormat::Binary);
        }

        const bool binary_structural_ok = bytes.size() >= 84
            && (84ull + 50ull * static_cast<std::uint64_t>(read_u32_le(bytes.data() + 80)))
                == static_cast<std::uint64_t>(bytes.size());
        if (!binary_structural_ok)
        {
            Result<StlRawTriangles> raw = parse_ascii(bytes, options);
            if (!raw)
            {
                return raw.error();
            }
            return finalize_stl(std::move(raw).value(), options, StlFormat::Ascii);
        }

        Result<StlRawTriangles> binary = parse_binary(bytes, options);
        Result<StlRawTriangles> ascii = parse_ascii(bytes, options);
        if (binary && ascii)
        {
            set_error_text("STL 解析：ASCII 与二进制判定同时成立，请显式指定 StlFormat");
            return AssetError::AmbiguousFormat;
        }
        if (binary)
        {
            return finalize_stl(std::move(binary).value(), options, StlFormat::Binary);
        }
        if (ascii)
        {
            return finalize_stl(std::move(ascii).value(), options, StlFormat::Ascii);
        }
        return binary.error();
    }
} // namespace ID::Asset::Detail
