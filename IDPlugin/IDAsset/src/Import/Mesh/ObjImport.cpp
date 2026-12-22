#include "Import/Mesh/ObjImport.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Mesh/ImportText.hpp"
#include "Import/Mesh/MtlImport.hpp"
#include "Import/Mesh/ObjTriangulate.hpp"
#include "Types/Mesh/MeshValidate.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：OBJ / MTL 导入实现。
 *
 *  实现要点：
 *  1. 解析阶段先按完整 OBJ 语法把文本转成索引文档（位置/UV/法线/颜色流、面角点、对象、材质名、
 *     mtllib 引用），所有索引在解析时对“当时已定义的元素数”解析并校验，负索引按相对计数换算；
 *  2. MTL 通过 `MeshExternalReader` 相对 OBJ 所在目录读取后交给 `import_mtl`，跨库材质重名拒绝；
 *  3. 构建阶段只处理选中对象的连续面序列：按完整属性组合建立顶点表（位置、UV、法线、平滑组，
 *     平面着色生成法线时再加面序号），三角化后逐三角累加生成法线（需要时）、按 (对象, 材质槽)
 *     连续段生成子网格，再压缩索引宽度并校验 canonical 中间数据。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::uint32_t kMissing = 0xFFFF'FFFFu;

        struct ObjCorner
        {
            std::uint32_t position = 0;
            std::uint32_t texcoord = kMissing;
            std::uint32_t normal = kMissing;
        };

        struct ObjFace
        {
            std::uint32_t corner_first = 0;
            std::uint32_t corner_count = 0;
            std::uint32_t object = 0;
            std::uint32_t smoothing_group = 0;
            std::uint32_t material_name = kMissing;
        };

        struct ObjObjectEntry
        {
            std::string     key{};
            std::uint32_t   face_count = 0;
        };

        struct ObjDocument
        {
            std::vector<float>                                  positions;              // 3 * v（已应用尺度）
            std::vector<float>                                  texcoords;              // 2 * vt
            std::vector<float>                                  normals;                // 3 * vn
            std::vector<float>                                  position_colors;        // 4 * v（RGBA）或空
            std::uint32_t                                       color_state = 0;        // 0 未定、1 有颜色、2 无颜色
            std::vector<ObjCorner>                              corners;
            std::vector<ObjFace>                                faces;
            std::vector<ObjObjectEntry>                         objects;
            std::vector<std::string>                            material_names;
            std::unordered_map<std::string, std::uint32_t>      material_name_index;
            std::size_t                                         material_name_bytes = 0;
            std::vector<std::string>                            mtllibs;
            ImportReport                                        report{};
        };

        void add_report(ImportReport& total, const ImportReport& part) noexcept
        {
            total.degenerate_faces_skipped += part.degenerate_faces_skipped;
            total.collinear_corners_dropped += part.collinear_corners_dropped;
            total.convex_fans += part.convex_fans;
            total.concave_ear_clips += part.concave_ear_clips;
            total.ignored_objects += part.ignored_objects;
            total.ignored_statements += part.ignored_statements;
            total.unsupported_mtl_options += part.unsupported_mtl_options;
            total.missing_external_files += part.missing_external_files;
            total.missing_materials += part.missing_materials;
            total.zero_normals += part.zero_normals;
            total.welded_vertices += part.welded_vertices;
            total.recomputed_normals += part.recomputed_normals;
            total.ignored_triangle_attributes += part.ignored_triangle_attributes;
        }

        std::optional<std::uint32_t> resolve_obj_index(std::int64_t raw, std::size_t count) noexcept
        {
            if (raw == 0)
            {
                return std::nullopt;
            }
            std::int64_t resolved = 0;
            if (raw > 0)
            {
                resolved = raw - 1;
            }
            else
            {
                if (raw == std::numeric_limits<std::int64_t>::min())
                {
                    return std::nullopt;
                }
                resolved = static_cast<std::int64_t>(count) + raw;
            }
            if (resolved < 0 || static_cast<std::uint64_t>(resolved) >= static_cast<std::uint64_t>(count))
            {
                return std::nullopt;
            }
            return static_cast<std::uint32_t>(resolved);
        }

        std::optional<ObjCorner> parse_face_corner(std::string_view token, const ObjDocument& document)
        {
            const std::size_t slash1 = token.find('/');
            const std::string_view position_part = (slash1 == std::string_view::npos) ? token : token.substr(0, slash1);
            if (position_part.empty())
            {
                return std::nullopt;
            }

            std::optional<std::uint32_t> texcoord;
            std::optional<std::uint32_t> normal;
            if (slash1 != std::string_view::npos)
            {
                const std::string_view rest = token.substr(slash1 + 1);
                const std::size_t slash2 = rest.find('/');
                if (slash2 == std::string_view::npos)
                {
                    if (rest.empty())
                    {
                        return std::nullopt;
                    }
                    const std::optional<std::int64_t> raw = parse_int_token(rest);
                    if (!raw)
                    {
                        return std::nullopt;
                    }
                    texcoord = resolve_obj_index(*raw, document.texcoords.size() / 2);
                    if (!texcoord)
                    {
                        return std::nullopt;
                    }
                }
                else
                {
                    if (rest.find('/', slash2 + 1) != std::string_view::npos)
                    {
                        return std::nullopt;
                    }
                    const std::string_view texcoord_part = rest.substr(0, slash2);
                    const std::string_view normal_part = rest.substr(slash2 + 1);
                    if (normal_part.empty())
                    {
                        return std::nullopt;
                    }
                    if (!texcoord_part.empty())
                    {
                        const std::optional<std::int64_t> raw = parse_int_token(texcoord_part);
                        if (!raw)
                        {
                            return std::nullopt;
                        }
                        texcoord = resolve_obj_index(*raw, document.texcoords.size() / 2);
                        if (!texcoord)
                        {
                            return std::nullopt;
                        }
                    }
                    const std::optional<std::int64_t> raw_normal = parse_int_token(normal_part);
                    if (!raw_normal)
                    {
                        return std::nullopt;
                    }
                    normal = resolve_obj_index(*raw_normal, document.normals.size() / 3);
                    if (!normal)
                    {
                        return std::nullopt;
                    }
                }
            }

            const std::optional<std::int64_t> raw_position = parse_int_token(position_part);
            if (!raw_position)
            {
                return std::nullopt;
            }
            const std::optional<std::uint32_t> position = resolve_obj_index(*raw_position, document.positions.size() / 3);
            if (!position)
            {
                return std::nullopt;
            }

            ObjCorner corner{};
            corner.position = *position;
            corner.texcoord = texcoord ? *texcoord : kMissing;
            corner.normal = normal ? *normal : kMissing;
            return corner;
        }

        bool is_ignored_obj_keyword(std::string_view keyword) noexcept
        {
            static constexpr std::array<std::string_view, 27> kIgnored{
                "vp", "l", "p", "curv", "curv2", "surf", "parm", "trim", "hole", "scrv", "sp", "end",
                "con", "cstype", "deg", "bmat", "step", "bevel", "c_interp", "d_interp", "lod",
                "shadow_obj", "trace_obj", "ctech", "stech", "mg", "maplib",
            };
            for (const std::string_view item : kIgnored)
            {
                if (item == keyword)
                {
                    return true;
                }
            }
            return keyword == "usemap";
        }

        Result<ObjDocument> parse_obj_document(std::span<const std::byte> bytes, std::string_view source_relative_path,
                                               const MeshImportLimits& limits, float unit_scale)
        {
            if (bytes.size() > limits.max_source_bytes)
            {
                set_error_text("OBJ 解析：源字节数超过配额");
                return AssetError::OutOfBudget;
            }
            if (!Types::is_valid_utf8(bytes.data(), bytes.size()))
            {
                set_error_text("OBJ 解析：源文本不是合法 UTF-8");
                return AssetError::InvalidData;
            }

            const std::string_view base_dir = parent_directory_of(source_relative_path);
            const std::string_view text = as_text_skip_bom(bytes);
            ObjDocument document{};
            document.objects.push_back(ObjObjectEntry{ std::string{}, 0 });

            std::uint32_t current_object = 0;
            std::uint32_t current_smoothing = 0;
            std::uint32_t current_material = kMissing;

            LogicalLineReader reader{};
            reader.text = text;
            std::string_view line;
            while (reader.next(line))
            {
                const std::string_view keyword = statement_keyword(line);
                const std::string_view rest = statement_rest(line);

                if (keyword == "v")
                {
                    std::array<float, 6> values{};
                    std::size_t count = 0;
                    std::size_t cursor = 0;
                    while (const std::optional<TokenView> token = next_token(rest, cursor))
                    {
                        cursor = token->next;
                        if (count >= values.size())
                        {
                            set_error_text("OBJ 解析：v 语句参数过多");
                            return AssetError::InvalidData;
                        }
                        const std::optional<float> value = parse_float_token(token->token);
                        if (!value)
                        {
                            set_error_text("OBJ 解析：v 语句包含非法或非有限数值");
                            return AssetError::InvalidData;
                        }
                        values[count] = *value;
                        ++count;
                    }
                    if (count != 3 && count != 4 && count != 6)
                    {
                        set_error_text("OBJ 解析：v 语句需要 3、4 或 6 个数值");
                        return AssetError::InvalidData;
                    }
                    if (count == 4 && values[3] != 1.0f)
                    {
                        set_error_text("OBJ 解析：v 的齐次分量 w != 1 不受支持");
                        return AssetError::UnsupportedOperation;
                    }
                    if ((document.positions.size() / 3) >= limits.max_vertices)
                    {
                        set_error_text("OBJ 解析：位置顶点数超过配额");
                        return AssetError::OutOfBudget;
                    }
                    std::array<float, 3> scaled{};
                    for (std::size_t axis = 0; axis < 3; ++axis)
                    {
                        scaled[axis] = values[axis] * unit_scale;
                        if (!std::isfinite(scaled[axis]))
                        {
                            set_error_text("OBJ 解析：位置坐标尺度换算后非有限");
                            return AssetError::InvalidData;
                        }
                    }
                    if (count == 6)
                    {
                        if (document.color_state == 2)
                        {
                            set_error_text("OBJ 解析：顶点颜色形式在同文件中混用（部分 v 带颜色、部分不带）");
                            return AssetError::InvalidData;
                        }
                        for (std::size_t channel = 3; channel < 6; ++channel)
                        {
                            if (values[channel] < 0.0f || values[channel] > 1.0f)
                            {
                                set_error_text("OBJ 解析：顶点颜色分量必须在 [0,1]");
                                return AssetError::InvalidData;
                            }
                        }
                        document.color_state = 1;
                        document.position_colors.push_back(values[3]);
                        document.position_colors.push_back(values[4]);
                        document.position_colors.push_back(values[5]);
                        document.position_colors.push_back(1.0f);
                    }
                    else
                    {
                        if (document.color_state == 1)
                        {
                            set_error_text("OBJ 解析：顶点颜色形式在同文件中混用（部分 v 带颜色、部分不带）");
                            return AssetError::InvalidData;
                        }
                        document.color_state = 2;
                    }
                    document.positions.push_back(scaled[0]);
                    document.positions.push_back(scaled[1]);
                    document.positions.push_back(scaled[2]);
                    continue;
                }
                if (keyword == "vt")
                {
                    std::array<float, 3> values{};
                    std::size_t count = 0;
                    std::size_t cursor = 0;
                    while (const std::optional<TokenView> token = next_token(rest, cursor))
                    {
                        cursor = token->next;
                        if (count >= values.size())
                        {
                            set_error_text("OBJ 解析：vt 语句参数过多");
                            return AssetError::InvalidData;
                        }
                        const std::optional<float> value = parse_float_token(token->token);
                        if (!value)
                        {
                            set_error_text("OBJ 解析：vt 语句包含非法或非有限数值");
                            return AssetError::InvalidData;
                        }
                        values[count] = *value;
                        ++count;
                    }
                    if (count < 1 || count > 3)
                    {
                        set_error_text("OBJ 解析：vt 语句需要 1..3 个数值");
                        return AssetError::InvalidData;
                    }
                    if ((document.texcoords.size() / 2) >= limits.max_indices)
                    {
                        set_error_text("OBJ 解析：UV 元素数超过配额");
                        return AssetError::OutOfBudget;
                    }
                    document.texcoords.push_back(values[0]);
                    document.texcoords.push_back((count >= 2) ? values[1] : 0.0f);
                    continue;
                }
                if (keyword == "vn")
                {
                    std::array<float, 3> values{};
                    std::size_t count = 0;
                    std::size_t cursor = 0;
                    while (const std::optional<TokenView> token = next_token(rest, cursor))
                    {
                        cursor = token->next;
                        if (count >= values.size())
                        {
                            set_error_text("OBJ 解析：vn 语句参数过多");
                            return AssetError::InvalidData;
                        }
                        const std::optional<float> value = parse_float_token(token->token);
                        if (!value)
                        {
                            set_error_text("OBJ 解析：vn 语句包含非法或非有限数值");
                            return AssetError::InvalidData;
                        }
                        values[count] = *value;
                        ++count;
                    }
                    if (count != 3)
                    {
                        set_error_text("OBJ 解析：vn 语句需要 3 个数值");
                        return AssetError::InvalidData;
                    }
                    if ((document.normals.size() / 3) >= limits.max_indices)
                    {
                        set_error_text("OBJ 解析：法线元素数超过配额");
                        return AssetError::OutOfBudget;
                    }
                    document.normals.push_back(values[0]);
                    document.normals.push_back(values[1]);
                    document.normals.push_back(values[2]);
                    continue;
                }
                if (keyword == "f")
                {
                    const std::size_t corner_first = document.corners.size();
                    std::uint32_t corner_count = 0;
                    std::size_t cursor = 0;
                    while (const std::optional<TokenView> token = next_token(rest, cursor))
                    {
                        cursor = token->next;
                        if (corner_count >= limits.max_polygon_corners)
                        {
                            set_error_text("OBJ 解析：面角点数超过配额");
                            return AssetError::OutOfBudget;
                        }
                        if (document.corners.size() >= limits.max_indices)
                        {
                            set_error_text("OBJ 解析：面角点总数超过配额");
                            return AssetError::OutOfBudget;
                        }
                        const std::optional<ObjCorner> corner = parse_face_corner(token->token, document);
                        if (!corner)
                        {
                            set_error_text("OBJ 解析：面角点记号非法或索引越界");
                            return AssetError::InvalidData;
                        }
                        document.corners.push_back(*corner);
                        ++corner_count;
                    }
                    if (corner_count < 3)
                    {
                        set_error_text("OBJ 解析：面至少需要 3 个角点");
                        return AssetError::InvalidData;
                    }
                    if (document.faces.size() >= limits.max_indices)
                    {
                        set_error_text("OBJ 解析：面数量超过配额");
                        return AssetError::OutOfBudget;
                    }
                    ObjFace face{};
                    face.corner_first = static_cast<std::uint32_t>(corner_first);
                    face.corner_count = corner_count;
                    face.object = current_object;
                    face.smoothing_group = current_smoothing;
                    face.material_name = current_material;
                    document.faces.push_back(face);
                    ++document.objects[current_object].face_count;
                    continue;
                }
                if (keyword == "o" || keyword == "g")
                {
                    if (document.objects.size() >= limits.max_objects)
                    {
                        set_error_text("OBJ 解析：对象数量超过配额");
                        return AssetError::OutOfBudget;
                    }
                    ObjObjectEntry entry{};
                    entry.key.assign(rest);
                    entry.face_count = 0;
                    document.objects.push_back(std::move(entry));
                    current_object = static_cast<std::uint32_t>(document.objects.size() - 1);
                    continue;
                }
                if (keyword == "s")
                {
                    std::size_t cursor = 0;
                    const std::optional<TokenView> token = next_token(rest, cursor);
                    if (!token || next_token(rest, token->next))
                    {
                        set_error_text("OBJ 解析：s 语句需要恰好一个参数");
                        return AssetError::InvalidData;
                    }
                    if (token->token == "off")
                    {
                        current_smoothing = 0;
                    }
                    else
                    {
                        const std::optional<std::int64_t> value = parse_int_token(token->token);
                        if (!value || *value < 0
                            || *value > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))
                        {
                            set_error_text("OBJ 解析：s 语句参数必须是 off 或非负整数");
                            return AssetError::InvalidData;
                        }
                        current_smoothing = static_cast<std::uint32_t>(*value);
                    }
                    continue;
                }
                if (keyword == "usemtl")
                {
                    if (rest.empty())
                    {
                        set_error_text("OBJ 解析：usemtl 缺少材质名");
                        return AssetError::InvalidData;
                    }
                    const auto found = document.material_name_index.find(std::string(rest));
                    if (found != document.material_name_index.end())
                    {
                        current_material = found->second;
                    }
                    else
                    {
                        if (document.material_names.size() >= limits.max_material_slots)
                        {
                            set_error_text("OBJ 解析：材质名数量超过配额");
                            return AssetError::OutOfBudget;
                        }
                        document.material_name_bytes += rest.size();
                        if (document.material_name_bytes > limits.max_name_bytes)
                        {
                            set_error_text("OBJ 解析：材质名字节数超过配额");
                            return AssetError::OutOfBudget;
                        }
                        const std::uint32_t index = static_cast<std::uint32_t>(document.material_names.size());
                        document.material_names.emplace_back(rest);
                        document.material_name_index.emplace(document.material_names.back(), index);
                        current_material = index;
                    }
                    continue;
                }
                if (keyword == "mtllib")
                {
                    if (rest.empty())
                    {
                        set_error_text("OBJ 解析：mtllib 缺少文件引用");
                        return AssetError::InvalidData;
                    }
                    std::size_t cursor = 0;
                    while (const std::optional<TokenView> token = next_token(rest, cursor))
                    {
                        cursor = token->next;
                        const std::optional<std::string> resolved = resolve_relative_reference(base_dir, token->token);
                        if (!resolved)
                        {
                            set_error_text("OBJ 解析：mtllib 引用不是合法相对路径（绝对路径、越界或违反路径策略）");
                            return AssetError::InvalidData;
                        }
                        bool exists = false;
                        for (const std::string& known : document.mtllibs)
                        {
                            if (known == *resolved)
                            {
                                exists = true;
                                break;
                            }
                        }
                        if (!exists)
                        {
                            document.mtllibs.push_back(*resolved);
                        }
                    }
                    continue;
                }
                if (is_ignored_obj_keyword(keyword))
                {
                    ++document.report.ignored_statements;
                    continue;
                }

                set_error_text("OBJ 解析：未知语句关键字");
                return AssetError::InvalidData;
            }

            return document;
        }

        struct MaterialLoadOutput
        {
            std::vector<MaterialData>                       materials;
            std::unordered_map<std::string, std::uint32_t>  index;
            ImportReport                                    report{};
        };

        Result<MaterialLoadOutput> load_obj_materials(const ObjDocument& document, const MeshExternalReader& external,
                                                      const MeshImportLimits& limits, MissingDependencyPolicy policy)
        {
            MaterialLoadOutput output{};
            for (const std::string& library : document.mtllibs)
            {
                if (external.read_file == nullptr)
                {
                    if (policy == MissingDependencyPolicy::Error)
                    {
                        set_error_text("OBJ 解析：mtllib 需要外部读取回调，但未提供");
                        return AssetError::MissingDependency;
                    }
                    ++output.report.missing_external_files;
                    continue;
                }
                const std::optional<std::vector<std::byte>> bytes = external.read_file(external.context, library);
                if (!bytes)
                {
                    if (policy == MissingDependencyPolicy::Error)
                    {
                        set_error_text("OBJ 解析：mtllib 文件缺失或被读取策略拒绝");
                        return AssetError::MissingDependency;
                    }
                    ++output.report.missing_external_files;
                    continue;
                }

                MtlImportOptions mtl_options{};
                mtl_options.limits = limits;
                Result<MtlImportResult> parsed = import_mtl(*bytes, library, mtl_options);
                if (!parsed)
                {
                    return parsed.error();
                }
                MtlImportResult& mtl = parsed.value();
                add_report(output.report, mtl.report);
                for (MaterialData& material : mtl.materials)
                {
                    if (output.index.find(material.name) != output.index.end())
                    {
                        set_error_text("OBJ 解析：多个 MTL 库或库间存在同名材质");
                        return AssetError::InvalidData;
                    }
                    if (output.materials.size() >= limits.max_material_slots)
                    {
                        set_error_text("OBJ 解析：解析到的材质数超过配额");
                        return AssetError::OutOfBudget;
                    }
                    const std::uint32_t index = static_cast<std::uint32_t>(output.materials.size());
                    output.index.emplace(material.name, index);
                    output.materials.push_back(std::move(material));
                }
            }
            return output;
        }

        struct MaterialCheckResult
        {
            AssetError      error = AssetError::None;
            std::uint32_t   missing_materials = 0;
        };

        MaterialCheckResult check_obj_materials(const ObjDocument& document, const std::vector<std::uint8_t>& used,
                                                const std::unordered_map<std::string, std::uint32_t>& material_index,
                                                MissingDependencyPolicy policy)
        {
            MaterialCheckResult result{};
            for (std::size_t i = 0; i < used.size(); ++i)
            {
                if (used[i] == 0)
                {
                    continue;
                }
                if (material_index.find(document.material_names[i]) != material_index.end())
                {
                    continue;
                }
                if (policy == MissingDependencyPolicy::Error)
                {
                    set_error_text("OBJ 解析：usemtl 引用的材质未在任何 mtllib 中定义");
                    result.error = AssetError::MissingDependency;
                    return result;
                }
                ++result.missing_materials;
            }
            return result;
        }

        struct MeshBuildConfig
        {
            MeshImportLimits    limits{};
            bool                generate_missing_normals = false;
            DegeneratePolicy    degenerate_policy = DegeneratePolicy::Reject;
        };

        struct MeshBuildOutput
        {
            MeshData        mesh{};
            ImportReport    report{};
        };

        struct VertexKey
        {
            std::uint32_t position = 0;
            std::uint32_t texcoord = kMissing;
            std::uint32_t normal = kMissing;
            std::uint32_t smoothing_group = 0;
            std::uint32_t flat_face = kMissing;

            bool operator==(const VertexKey& other) const noexcept
            {
                return position == other.position && texcoord == other.texcoord && normal == other.normal
                    && smoothing_group == other.smoothing_group && flat_face == other.flat_face;
            }
        };

        struct VertexKeyHash
        {
            std::size_t operator()(const VertexKey& key) const noexcept
            {
                std::uint64_t hash = 1469598103934665603ull;
                const std::uint32_t values[5] = { key.position, key.texcoord, key.normal, key.smoothing_group, key.flat_face };
                for (const std::uint32_t value : values)
                {
                    hash ^= static_cast<std::uint64_t>(value);
                    hash *= 1099511628211ull;
                }
                return static_cast<std::size_t>(hash);
            }
        };

        Result<MeshBuildOutput> build_obj_mesh(const ObjDocument& document, const std::vector<std::uint8_t>& object_selected,
                                               const MeshBuildConfig& config)
        {
            constexpr std::uint32_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();

            std::size_t selected_corners = 0;
            std::size_t corners_with_uv = 0;
            std::size_t corners_with_normal = 0;
            for (std::size_t face_index = 0; face_index < document.faces.size(); ++face_index)
            {
                const ObjFace& face = document.faces[face_index];
                if (object_selected[face.object] == 0)
                {
                    continue;
                }
                selected_corners += face.corner_count;
                for (std::uint32_t i = 0; i < face.corner_count; ++i)
                {
                    const ObjCorner& corner = document.corners[face.corner_first + i];
                    if (corner.texcoord != kMissing)
                    {
                        ++corners_with_uv;
                    }
                    if (corner.normal != kMissing)
                    {
                        ++corners_with_normal;
                    }
                }
            }

            if (corners_with_uv > 0 && corners_with_uv != selected_corners)
            {
                set_error_text("OBJ 解析：选中面中只有部分角点带 UV，默认顶点流无法表示逐角点缺失");
                return AssetError::UnsupportedOperation;
            }
            if (corners_with_normal > 0 && corners_with_normal != selected_corners && !config.generate_missing_normals)
            {
                set_error_text("OBJ 解析：选中面中只有部分角点带法线，需开启 generate_missing_normals 补齐");
                return AssetError::UnsupportedOperation;
            }

            const bool uv_present = (corners_with_uv > 0);
            const bool normals_present = (corners_with_normal > 0)
                || (config.generate_missing_normals && selected_corners > 0 && corners_with_normal != selected_corners);
            const bool colors_present = (document.color_state == 1);

            MeshBuildOutput output{};
            MeshData& mesh = output.mesh;

            std::unordered_map<VertexKey, std::uint32_t, VertexKeyHash> vertex_map;
            std::vector<std::uint32_t> temp_indices;
            std::vector<std::uint8_t> vertex_normal_from_source;
            std::vector<double> normal_accum;
            bool has_generated_normal = false;
            std::unordered_map<std::string, std::uint32_t> slot_index;
            std::vector<float> corner_positions;

            bool has_submesh = false;
            std::uint32_t last_submesh_object = kMissing;
            std::uint32_t last_submesh_material = kMissing;

            for (std::size_t face_index = 0; face_index < document.faces.size(); ++face_index)
            {
                const ObjFace& face = document.faces[face_index];
                if (object_selected[face.object] == 0)
                {
                    continue;
                }

                corner_positions.resize(static_cast<std::size_t>(face.corner_count) * 3);
                for (std::uint32_t i = 0; i < face.corner_count; ++i)
                {
                    const ObjCorner& corner = document.corners[face.corner_first + i];
                    const std::size_t source = static_cast<std::size_t>(corner.position) * 3;
                    corner_positions[i * 3 + 0] = document.positions[source + 0];
                    corner_positions[i * 3 + 1] = document.positions[source + 1];
                    corner_positions[i * 3 + 2] = document.positions[source + 2];
                }

                Result<PolygonTriangulation> triangulated = triangulate_polygon(corner_positions, face.corner_count);
                if (!triangulated)
                {
                    return triangulated.error();
                }
                PolygonTriangulation& polygon = triangulated.value();
                output.report.collinear_corners_dropped += polygon.collinear_dropped;
                if (polygon.is_degenerate)
                {
                    if (config.degenerate_policy == DegeneratePolicy::Reject)
                    {
                        set_error_text("OBJ 解析：存在零面积退化面，按 Reject 策略拒绝");
                        return AssetError::InvalidData;
                    }
                    ++output.report.degenerate_faces_skipped;
                    continue;
                }
                if (polygon.is_concave)
                {
                    ++output.report.concave_ear_clips;
                }
                else
                {
                    ++output.report.convex_fans;
                }

                bool material_resolved = false;
                std::uint32_t material_slot = kMeshNoMaterialSlot;
                const auto resolve_material = [&]() -> AssetError
                {
                    if (face.material_name == kMissing)
                    {
                        material_slot = kMeshNoMaterialSlot;
                        return AssetError::None;
                    }
                    const std::string& name = document.material_names[face.material_name];
                    const auto found = slot_index.find(name);
                    if (found != slot_index.end())
                    {
                        material_slot = found->second;
                        return AssetError::None;
                    }
                    if (mesh.material_slots.size() >= config.limits.max_material_slots)
                    {
                        set_error_text("OBJ 解析：网格材质槽数量超过配额");
                        return AssetError::OutOfBudget;
                    }
                    const std::uint64_t offset = mesh.material_name_pool.size();
                    if (offset + name.size() > kMaxU32)
                    {
                        set_error_text("OBJ 解析：材质名称池超出 32 位偏移上限");
                        return AssetError::OutOfBudget;
                    }
                    mesh.material_name_pool.append(name);
                    MeshMaterialSlot slot{};
                    slot.name_offset = static_cast<std::uint32_t>(offset);
                    slot.name_length = static_cast<std::uint32_t>(name.size());
                    mesh.material_slots.push_back(slot);
                    material_slot = static_cast<std::uint32_t>(mesh.material_slots.size() - 1);
                    slot_index.emplace(name, material_slot);
                    return AssetError::None;
                };

                for (std::size_t tri = 0; tri + 2 < polygon.corner_indices.size(); tri += 3)
                {
                    const std::uint32_t local[3] = {
                        polygon.corner_indices[tri + 0],
                        polygon.corner_indices[tri + 1],
                        polygon.corner_indices[tri + 2],
                    };
                    const float* const p0 = &corner_positions[static_cast<std::size_t>(local[0]) * 3];
                    const float* const p1 = &corner_positions[static_cast<std::size_t>(local[1]) * 3];
                    const float* const p2 = &corner_positions[static_cast<std::size_t>(local[2]) * 3];
                    const double edge0_x = static_cast<double>(p1[0]) - static_cast<double>(p0[0]);
                    const double edge0_y = static_cast<double>(p1[1]) - static_cast<double>(p0[1]);
                    const double edge0_z = static_cast<double>(p1[2]) - static_cast<double>(p0[2]);
                    const double edge1_x = static_cast<double>(p2[0]) - static_cast<double>(p0[0]);
                    const double edge1_y = static_cast<double>(p2[1]) - static_cast<double>(p0[1]);
                    const double edge1_z = static_cast<double>(p2[2]) - static_cast<double>(p0[2]);
                    const double cross_x = edge0_y * edge1_z - edge0_z * edge1_y;
                    const double cross_y = edge0_z * edge1_x - edge0_x * edge1_z;
                    const double cross_z = edge0_x * edge1_y - edge0_y * edge1_x;
                    if (cross_x == 0.0 && cross_y == 0.0 && cross_z == 0.0)
                    {
                        if (config.degenerate_policy == DegeneratePolicy::Reject)
                        {
                            set_error_text("OBJ 解析：三角化产生零面积三角形，按 Reject 策略拒绝");
                            return AssetError::InvalidData;
                        }
                        ++output.report.degenerate_faces_skipped;
                        continue;
                    }

                    if (!material_resolved)
                    {
                        const AssetError material_error = resolve_material();
                        if (material_error != AssetError::None)
                        {
                            return material_error;
                        }
                        material_resolved = true;
                    }

                    std::uint32_t vertex_indices[3] = { 0, 0, 0 };
                    for (std::size_t corner_slot = 0; corner_slot < 3; ++corner_slot)
                    {
                        const ObjCorner& corner = document.corners[face.corner_first + local[corner_slot]];
                        VertexKey key{};
                        key.position = corner.position;
                        key.texcoord = corner.texcoord;
                        key.normal = corner.normal;
                        key.smoothing_group = face.smoothing_group;
                        key.flat_face = (config.generate_missing_normals && corner.normal == kMissing
                                         && face.smoothing_group == 0)
                            ? static_cast<std::uint32_t>(face_index)
                            : kMissing;

                        const auto found = vertex_map.find(key);
                        if (found != vertex_map.end())
                        {
                            vertex_indices[corner_slot] = found->second;
                            continue;
                        }
                        if ((mesh.positions.size() / 3) >= config.limits.max_vertices)
                        {
                            set_error_text("OBJ 解析：重建顶点数超过配额");
                            return AssetError::OutOfBudget;
                        }
                        const std::uint32_t new_index = static_cast<std::uint32_t>(mesh.positions.size() / 3);
                        vertex_map.emplace(key, new_index);

                        const std::size_t position_base = static_cast<std::size_t>(corner.position) * 3;
                        mesh.positions.push_back(document.positions[position_base + 0]);
                        mesh.positions.push_back(document.positions[position_base + 1]);
                        mesh.positions.push_back(document.positions[position_base + 2]);
                        if (uv_present)
                        {
                            const std::size_t uv_base = static_cast<std::size_t>(corner.texcoord) * 2;
                            mesh.texcoords.push_back(document.texcoords[uv_base + 0]);
                            mesh.texcoords.push_back(document.texcoords[uv_base + 1]);
                        }
                        if (colors_present)
                        {
                            const std::size_t color_base = static_cast<std::size_t>(corner.position) * 4;
                            for (std::size_t channel = 0; channel < 4; ++channel)
                            {
                                mesh.colors.push_back(document.position_colors[color_base + channel]);
                            }
                        }
                        if (normals_present)
                        {
                            if (corner.normal != kMissing)
                            {
                                const std::size_t normal_base = static_cast<std::size_t>(corner.normal) * 3;
                                mesh.normals.push_back(document.normals[normal_base + 0]);
                                mesh.normals.push_back(document.normals[normal_base + 1]);
                                mesh.normals.push_back(document.normals[normal_base + 2]);
                                vertex_normal_from_source.push_back(1);
                            }
                            else
                            {
                                mesh.normals.push_back(0.0f);
                                mesh.normals.push_back(0.0f);
                                mesh.normals.push_back(0.0f);
                                vertex_normal_from_source.push_back(0);
                                has_generated_normal = true;
                                normal_accum.resize(static_cast<std::size_t>(new_index + 1) * 3, 0.0);
                            }
                        }
                        vertex_indices[corner_slot] = new_index;
                    }

                    if (normals_present && config.generate_missing_normals && has_generated_normal)
                    {
                        normal_accum.resize((mesh.positions.size() / 3) * 3, 0.0);
                        for (std::size_t corner_slot = 0; corner_slot < 3; ++corner_slot)
                        {
                            const std::uint32_t vertex = vertex_indices[corner_slot];
                            if (vertex_normal_from_source[vertex] != 0)
                            {
                                continue;
                            }
                            const std::size_t base = static_cast<std::size_t>(vertex) * 3;
                            normal_accum[base + 0] += cross_x;
                            normal_accum[base + 1] += cross_y;
                            normal_accum[base + 2] += cross_z;
                        }
                    }

                    if (temp_indices.size() + 3 > config.limits.max_indices)
                    {
                        set_error_text("OBJ 解析：索引数超过配额");
                        return AssetError::OutOfBudget;
                    }
                    const std::uint32_t first_index = static_cast<std::uint32_t>(temp_indices.size());
                    temp_indices.push_back(vertex_indices[0]);
                    temp_indices.push_back(vertex_indices[1]);
                    temp_indices.push_back(vertex_indices[2]);

                    if (has_submesh && last_submesh_object == face.object && last_submesh_material == material_slot)
                    {
                        mesh.submeshes.back().index_count += 3;
                    }
                    else
                    {
                        MeshSubmesh submesh{};
                        submesh.first_index = first_index;
                        submesh.index_count = 3;
                        submesh.material_slot = material_slot;
                        submesh.topology = MeshTopology::TriangleList;
                        mesh.submeshes.push_back(submesh);
                        has_submesh = true;
                        last_submesh_object = face.object;
                        last_submesh_material = material_slot;
                    }
                }
            }

            const std::size_t vertex_count = mesh.positions.size() / 3;
            if (normals_present && config.generate_missing_normals && has_generated_normal)
            {
                normal_accum.resize(vertex_count * 3, 0.0);
                for (std::size_t vertex = 0; vertex < vertex_count; ++vertex)
                {
                    if (vertex >= vertex_normal_from_source.size() || vertex_normal_from_source[vertex] != 0)
                    {
                        continue;
                    }
                    const std::size_t base = vertex * 3;
                    const double x = normal_accum[base + 0];
                    const double y = normal_accum[base + 1];
                    const double z = normal_accum[base + 2];
                    const double length = std::sqrt(x * x + y * y + z * z);
                    if (length == 0.0)
                    {
                        mesh.normals[base + 0] = 0.0f;
                        mesh.normals[base + 1] = 0.0f;
                        mesh.normals[base + 2] = 0.0f;
                        ++output.report.zero_normals;
                        continue;
                    }
                    mesh.normals[base + 0] = static_cast<float>(x / length);
                    mesh.normals[base + 1] = static_cast<float>(y / length);
                    mesh.normals[base + 2] = static_cast<float>(z / length);
                    if (!std::isfinite(mesh.normals[base + 0]) || !std::isfinite(mesh.normals[base + 1])
                        || !std::isfinite(mesh.normals[base + 2]))
                    {
                        set_error_text("OBJ 解析：法线生成结果非有限");
                        return AssetError::InvalidData;
                    }
                }
            }

            if (!temp_indices.empty())
            {
                if (vertex_count <= 65536)
                {
                    mesh.indices16.reserve(temp_indices.size());
                    for (const std::uint32_t index : temp_indices)
                    {
                        mesh.indices16.push_back(static_cast<std::uint16_t>(index));
                    }
                }
                else
                {
                    mesh.indices32 = std::move(temp_indices);
                }
            }
            mesh.bounds = compute_mesh_bounds(std::span<const float>(mesh.positions));

            const Result<void> validated = validate_mesh_data(mesh);
            if (!validated)
            {
                return validated.error();
            }
            return output;
        }
    } // namespace

    Result<ObjMeshImportResult> import_obj_mesh(std::span<const std::byte> bytes, std::string_view source_relative_path,
                                                const MeshExternalReader& external, const ObjImportOptions& options)
    {
        if (!std::isfinite(options.unit_scale) || options.unit_scale <= 0.0f)
        {
            set_error_text("OBJ 解析：unit_scale 必须是正有限浮点值");
            return AssetError::InvalidData;
        }
        if (bytes.size() > options.limits.max_source_bytes)
        {
            set_error_text("OBJ 解析：源字节数超过配额");
            return AssetError::OutOfBudget;
        }

        Result<ObjDocument> parsed = parse_obj_document(bytes, source_relative_path, options.limits, options.unit_scale);
        if (!parsed)
        {
            return parsed.error();
        }
        const ObjDocument& document = parsed.value();

        Result<MaterialLoadOutput> loaded = load_obj_materials(document, external, options.limits,
                                                               options.missing_material_policy);
        if (!loaded)
        {
            return loaded.error();
        }
        MaterialLoadOutput& materials = loaded.value();

        ImportReport report = document.report;
        add_report(report, materials.report);

        std::vector<std::uint8_t> selected(document.objects.size(), 0);
        std::size_t non_empty_objects = 0;
        for (const ObjObjectEntry& object : document.objects)
        {
            if (object.face_count > 0)
            {
                ++non_empty_objects;
            }
        }

        if (options.object_policy == ObjObjectPolicy::RequireSingle)
        {
            if (non_empty_objects > 1)
            {
                set_error_text("OBJ 解析：含多个有面对象，需显式使用 Select 或 MergeAll 策略");
                return AssetError::InvalidData;
            }
            for (std::size_t i = 0; i < document.objects.size(); ++i)
            {
                if (document.objects[i].face_count > 0)
                {
                    selected[i] = 1;
                }
            }
        }
        else if (options.object_policy == ObjObjectPolicy::Select)
        {
            std::size_t match_count = 0;
            std::size_t match_index = 0;
            for (std::size_t i = 0; i < document.objects.size(); ++i)
            {
                if (document.objects[i].face_count > 0 && document.objects[i].key == options.select_key)
                {
                    ++match_count;
                    match_index = i;
                }
            }
            if (match_count == 0)
            {
                set_error_text("OBJ 解析：未找到 select_key 对应的有面对象");
                return AssetError::InvalidData;
            }
            if (match_count > 1)
            {
                set_error_text("OBJ 解析：select_key 匹配多个有面对象（子项键不唯一）");
                return AssetError::InvalidData;
            }
            selected[match_index] = 1;
            report.ignored_objects = static_cast<std::uint32_t>(non_empty_objects - 1);
        }
        else
        {
            for (std::size_t i = 0; i < document.objects.size(); ++i)
            {
                if (document.objects[i].face_count > 0)
                {
                    selected[i] = 1;
                }
            }
        }

        std::vector<std::uint8_t> used(document.material_names.size(), 0);
        for (const ObjFace& face : document.faces)
        {
            if (selected[face.object] != 0 && face.material_name != kMissing)
            {
                used[face.material_name] = 1;
            }
        }
        const MaterialCheckResult check = check_obj_materials(document, used, materials.index,
                                                              options.missing_material_policy);
        report.missing_materials += check.missing_materials;
        if (check.error != AssetError::None)
        {
            return check.error;
        }

        MeshBuildConfig build_config{};
        build_config.limits = options.limits;
        build_config.generate_missing_normals = options.generate_missing_normals;
        build_config.degenerate_policy = options.degenerate_policy;

        Result<MeshBuildOutput> built = build_obj_mesh(document, selected, build_config);
        if (!built)
        {
            return built.error();
        }
        add_report(report, built.value().report);

        ObjMeshImportResult result{};
        result.mesh = std::move(built.value().mesh);
        result.materials = std::move(materials.materials);
        result.report = report;
        return result;
    }

    Result<ObjModelImportResult> import_obj_model(std::span<const std::byte> bytes, std::string_view source_relative_path,
                                                  const MeshExternalReader& external, const ObjModelImportOptions& options)
    {
        constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();

        if (!std::isfinite(options.unit_scale) || options.unit_scale <= 0.0f)
        {
            set_error_text("OBJ 模型解析：unit_scale 必须是正有限浮点值");
            return AssetError::InvalidData;
        }
        if (bytes.size() > options.limits.max_source_bytes)
        {
            set_error_text("OBJ 模型解析：源字节数超过配额");
            return AssetError::OutOfBudget;
        }

        Result<ObjDocument> parsed = parse_obj_document(bytes, source_relative_path, options.limits, options.unit_scale);
        if (!parsed)
        {
            return parsed.error();
        }
        const ObjDocument& document = parsed.value();

        Result<MaterialLoadOutput> loaded = load_obj_materials(document, external, options.limits,
                                                               options.missing_material_policy);
        if (!loaded)
        {
            return loaded.error();
        }
        MaterialLoadOutput& materials = loaded.value();

        ImportReport report = document.report;
        add_report(report, materials.report);

        std::unordered_map<std::string, std::uint32_t> object_keys;
        for (std::size_t i = 0; i < document.objects.size(); ++i)
        {
            if (document.objects[i].face_count == 0)
            {
                continue;
            }
            if (!object_keys.emplace(document.objects[i].key, static_cast<std::uint32_t>(i)).second)
            {
                set_error_text("OBJ 模型解析：有面对象键重复，无法形成唯一稳定子项键");
                return AssetError::InvalidData;
            }
        }

        std::vector<std::uint8_t> used(document.material_names.size(), 0);
        for (const ObjFace& face : document.faces)
        {
            if (face.material_name != kMissing)
            {
                used[face.material_name] = 1;
            }
        }
        const MaterialCheckResult check = check_obj_materials(document, used, materials.index,
                                                              options.missing_material_policy);
        report.missing_materials += check.missing_materials;
        if (check.error != AssetError::None)
        {
            return check.error;
        }

        MeshBuildConfig build_config{};
        build_config.limits = options.limits;
        build_config.generate_missing_normals = options.generate_missing_normals;
        build_config.degenerate_policy = options.degenerate_policy;

        ModelData model{};
        std::vector<MeshData> meshes;
        for (std::size_t object_index = 0; object_index < document.objects.size(); ++object_index)
        {
            const ObjObjectEntry& object = document.objects[object_index];
            if (object.face_count == 0)
            {
                continue;
            }

            std::vector<std::uint8_t> selected(document.objects.size(), 0);
            selected[object_index] = 1;
            Result<MeshBuildOutput> built = build_obj_mesh(document, selected, build_config);
            if (!built)
            {
                return built.error();
            }
            add_report(report, built.value().report);

            ModelNode node{};
            node.parent = kModelRootParent;
            if (static_cast<std::uint64_t>(model.string_pool.size()) + object.key.size() > kMaxU32
                || model.string_pool.size() + object.key.size() > options.limits.max_name_bytes)
            {
                set_error_text("OBJ 模型解析：模型字符串池超过配额");
                return AssetError::OutOfBudget;
            }
            const std::uint32_t key_offset = static_cast<std::uint32_t>(model.string_pool.size());
            const std::uint32_t key_length = static_cast<std::uint32_t>(object.key.size());
            model.string_pool.append(object.key);
            node.name_offset = key_offset;
            node.name_length = key_length;
            node.mesh_key_offset = key_offset;
            node.mesh_key_length = key_length;

            std::vector<std::string_view> local_materials;
            for (const ObjFace& face : document.faces)
            {
                if (face.object != static_cast<std::uint32_t>(object_index) || face.material_name == kMissing)
                {
                    continue;
                }
                const std::string& name = document.material_names[face.material_name];
                bool exists = false;
                for (const std::string_view known : local_materials)
                {
                    if (known == name)
                    {
                        exists = true;
                        break;
                    }
                }
                if (!exists)
                {
                    local_materials.emplace_back(name);
                }
            }
            node.material_binding_first = static_cast<std::uint32_t>(model.material_bindings.size());
            node.material_binding_count = static_cast<std::uint32_t>(local_materials.size());
            for (const std::string_view name : local_materials)
            {
                if (static_cast<std::uint64_t>(model.string_pool.size()) + name.size() > kMaxU32
                    || model.string_pool.size() + name.size() > options.limits.max_name_bytes)
                {
                    set_error_text("OBJ 模型解析：模型字符串池超过配额");
                    return AssetError::OutOfBudget;
                }
                ModelMaterialBinding binding{};
                binding.name_offset = static_cast<std::uint32_t>(model.string_pool.size());
                binding.name_length = static_cast<std::uint32_t>(name.size());
                model.string_pool.append(name);
                model.material_bindings.push_back(binding);
            }

            model.nodes.push_back(node);
            meshes.push_back(std::move(built.value().mesh));
        }

        ObjModelImportResult result{};
        result.model = std::move(model);
        result.meshes = std::move(meshes);
        result.materials = std::move(materials.materials);
        result.report = report;
        return result;
    }
} // namespace ID::Asset::Detail
