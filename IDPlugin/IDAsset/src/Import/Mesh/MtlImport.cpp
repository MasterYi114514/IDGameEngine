#include "Import/Mesh/MtlImport.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Mesh/ImportText.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：MTL 材质库解析实现。
 *
 *  - 每条语句先校验语法与有限值，再写入当前材质；语句出现在首个 `newmtl` 之前即失败；
 *  - 材质名在同一库内不得重复；贴图路径按 MTL 所在目录规范并拒绝绝对路径或越界引用；
 *  - 解析失败不返回部分材质列表。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        void tokenize_rest(std::string_view rest, std::vector<std::string_view>& tokens)
        {
            tokens.clear();
            std::size_t cursor = 0;
            while (const std::optional<TokenView> token = next_token(rest, cursor))
            {
                tokens.push_back(token->token);
                cursor = token->next;
            }
        }

        std::optional<std::array<float, 3>> parse_three_floats(std::span<const std::string_view> tokens)
        {
            if (tokens.size() != 3)
            {
                return std::nullopt;
            }
            std::array<float, 3> values{};
            for (std::size_t i = 0; i < 3; ++i)
            {
                const std::optional<float> value = parse_float_token(tokens[i]);
                if (!value)
                {
                    return std::nullopt;
                }
                values[i] = *value;
            }
            return values;
        }

        std::optional<float> parse_one_float(std::span<const std::string_view> tokens)
        {
            if (tokens.size() != 1)
            {
                return std::nullopt;
            }
            return parse_float_token(tokens[0]);
        }

        std::optional<std::int64_t> parse_one_int(std::span<const std::string_view> tokens)
        {
            if (tokens.size() != 1)
            {
                return std::nullopt;
            }
            return parse_int_token(tokens[0]);
        }

        // 读取 1..3 个浮点参数，要求其后至少还剩一个记号为文件名；返回实际读取个数（0 表示非法）
        std::optional<std::size_t> take_float_arguments(const std::vector<std::string_view>& tokens, std::size_t& cursor,
                                                        std::array<float, 3>& values)
        {
            std::size_t consumed = 0;
            while (consumed < 3 && (cursor + 1) < tokens.size())
            {
                const std::optional<float> value = parse_float_token(tokens[cursor]);
                if (!value)
                {
                    break;
                }
                values[consumed] = *value;
                ++consumed;
                ++cursor;
            }
            if (consumed == 0)
            {
                return std::nullopt;
            }
            return consumed;
        }

        bool expect_on_off(const std::vector<std::string_view>& tokens, std::size_t& cursor, bool& is_on)
        {
            if (cursor >= tokens.size())
            {
                return false;
            }
            if (tokens[cursor] == "on")
            {
                is_on = true;
            }
            else if (tokens[cursor] == "off")
            {
                is_on = false;
            }
            else
            {
                return false;
            }
            ++cursor;
            return true;
        }
    } // namespace

    Result<MtlImportResult> import_mtl(std::span<const std::byte> bytes, std::string_view source_relative_path,
                                       const MtlImportOptions& options)
    {
        if (bytes.size() > options.limits.max_source_bytes)
        {
            set_error_text("MTL 解析：源字节数超过配额");
            return AssetError::OutOfBudget;
        }
        if (!Types::is_valid_utf8(bytes.data(), bytes.size()))
        {
            set_error_text("MTL 解析：源文本不是合法 UTF-8");
            return AssetError::InvalidData;
        }

        const std::string_view text = as_text_skip_bom(bytes);
        const std::string_view base_dir = parent_directory_of(source_relative_path);

        MtlImportResult result{};
        LogicalLineReader reader{};
        reader.text = text;

        std::unordered_map<std::string, std::uint32_t> name_index;
        std::vector<std::string_view> tokens;
        std::string_view line;
        std::size_t total_name_bytes = 0;
        std::uint32_t current = 0;
        bool has_current = false;

        while (reader.next(line))
        {
            const std::string_view keyword = statement_keyword(line);
            const std::string_view rest = statement_rest(line);
            tokenize_rest(rest, tokens);

            if (keyword == "newmtl")
            {
                if (rest.empty())
                {
                    set_error_text("MTL 解析：newmtl 缺少材质名");
                    return AssetError::InvalidData;
                }
                if (name_index.find(std::string(rest)) != name_index.end())
                {
                    set_error_text("MTL 解析：同一材质库内 newmtl 名称重复");
                    return AssetError::InvalidData;
                }
                if (result.materials.size() >= options.limits.max_material_slots)
                {
                    set_error_text("MTL 解析：材质数量超过配额");
                    return AssetError::OutOfBudget;
                }
                total_name_bytes += rest.size();
                if (total_name_bytes > options.limits.max_name_bytes)
                {
                    set_error_text("MTL 解析：名称与贴图路径字节数超过配额");
                    return AssetError::OutOfBudget;
                }

                MaterialData material{};
                material.name.assign(rest);
                name_index.emplace(material.name, static_cast<std::uint32_t>(result.materials.size()));
                result.materials.push_back(std::move(material));
                current = static_cast<std::uint32_t>(result.materials.size() - 1);
                has_current = true;
                continue;
            }

            if (!has_current)
            {
                set_error_text("MTL 解析：材质语句出现在首个 newmtl 之前");
                return AssetError::InvalidData;
            }
            MaterialData& material = result.materials[current];

            if (keyword == "Ka" || keyword == "Kd" || keyword == "Ks" || keyword == "Ke")
            {
                if (!tokens.empty() && (tokens[0] == "spectral" || tokens[0] == "xyz"))
                {
                    set_error_text("MTL 解析：不支持 spectral/xyz 颜色形式");
                    return AssetError::UnsupportedOperation;
                }
                const std::optional<std::array<float, 3>> values = parse_three_floats(tokens);
                if (!values)
                {
                    set_error_text("MTL 解析：颜色语句需要三个有限浮点值");
                    return AssetError::InvalidData;
                }
                if (keyword == "Ka")
                {
                    material.ambient = *values;
                }
                else if (keyword == "Kd")
                {
                    material.base_color[0] = (*values)[0];
                    material.base_color[1] = (*values)[1];
                    material.base_color[2] = (*values)[2];
                }
                else if (keyword == "Ks")
                {
                    material.specular = *values;
                }
                else
                {
                    material.emissive = *values;
                }
                continue;
            }
            if (keyword == "Ns")
            {
                const std::optional<float> value = parse_one_float(tokens);
                if (!value || *value < 0.0f)
                {
                    set_error_text("MTL 解析：Ns 需要一个非负有限浮点值");
                    return AssetError::InvalidData;
                }
                material.shininess = *value;
                continue;
            }
            if (keyword == "d")
            {
                if (!tokens.empty() && tokens[0] == "-halo")
                {
                    set_error_text("MTL 解析：不支持 d -halo 形式");
                    return AssetError::UnsupportedOperation;
                }
                const std::optional<float> value = parse_one_float(tokens);
                if (!value || *value < 0.0f || *value > 1.0f)
                {
                    set_error_text("MTL 解析：d 需要 [0,1] 区间的有限浮点值");
                    return AssetError::InvalidData;
                }
                material.opacity = *value;
                continue;
            }
            if (keyword == "Tr")
            {
                const std::optional<float> value = parse_one_float(tokens);
                if (!value || *value < 0.0f || *value > 1.0f)
                {
                    set_error_text("MTL 解析：Tr 需要 [0,1] 区间的有限浮点值");
                    return AssetError::InvalidData;
                }
                material.opacity = 1.0f - *value;
                continue;
            }
            if (keyword == "illum")
            {
                const std::optional<std::int64_t> value = parse_one_int(tokens);
                if (!value || *value < 0 || *value > 10)
                {
                    set_error_text("MTL 解析：illum 需要 0..10 的整数");
                    return AssetError::InvalidData;
                }
                material.illum = static_cast<std::uint32_t>(*value);
                continue;
            }
            if (keyword == "Ni")
            {
                const std::optional<float> value = parse_one_float(tokens);
                if (!value)
                {
                    set_error_text("MTL 解析：Ni 需要一个有限浮点值");
                    return AssetError::InvalidData;
                }
                ++result.report.ignored_statements;
                continue;
            }

            const auto texture_slot_of = [](std::string_view name) -> std::optional<MaterialTextureSlot>
            {
                if (name == "map_Kd")
                {
                    return MaterialTextureSlot::Diffuse;
                }
                if (name == "map_Ka")
                {
                    return MaterialTextureSlot::Ambient;
                }
                if (name == "map_Ks")
                {
                    return MaterialTextureSlot::Specular;
                }
                if (name == "map_Ke")
                {
                    return MaterialTextureSlot::Emissive;
                }
                if (name == "map_d")
                {
                    return MaterialTextureSlot::Dissolve;
                }
                if (name == "map_Bump" || name == "bump")
                {
                    return MaterialTextureSlot::Normal;
                }
                return std::nullopt;
            };

            if (const std::optional<MaterialTextureSlot> slot = texture_slot_of(keyword))
            {
                MaterialTextureRef reference{};
                reference.slot = *slot;
                std::size_t cursor = 0;
                while (cursor < tokens.size() && tokens[cursor].size() >= 2 && tokens[cursor][0] == '-')
                {
                    const std::string_view option = tokens[cursor];
                    ++cursor;
                    if (option == "-clamp")
                    {
                        bool is_on = false;
                        if (!expect_on_off(tokens, cursor, is_on))
                        {
                            set_error_text("MTL 解析：-clamp 需要 on 或 off");
                            return AssetError::InvalidData;
                        }
                        reference.is_clamped = is_on;
                    }
                    else if (option == "-blendu" || option == "-blendv" || option == "-cc")
                    {
                        bool is_on = false;
                        if (!expect_on_off(tokens, cursor, is_on))
                        {
                            set_error_text("MTL 解析：贴图布尔选项需要 on 或 off");
                            return AssetError::InvalidData;
                        }
                        ++result.report.unsupported_mtl_options;
                    }
                    else if (option == "-o" || option == "-s" || option == "-t")
                    {
                        std::array<float, 3> values{ 0.0f, 0.0f, 0.0f };
                        const std::optional<std::size_t> consumed = take_float_arguments(tokens, cursor, values);
                        if (!consumed)
                        {
                            set_error_text("MTL 解析：贴图 -o/-s/-t 需要 1..3 个浮点参数");
                            return AssetError::InvalidData;
                        }
                        if (option == "-o")
                        {
                            for (std::size_t i = 0; i < *consumed; ++i)
                            {
                                reference.offset[i] = values[i];
                            }
                        }
                        else if (option == "-s")
                        {
                            for (std::size_t i = 0; i < *consumed; ++i)
                            {
                                reference.scale[i] = values[i];
                            }
                        }
                        else
                        {
                            ++result.report.unsupported_mtl_options;
                        }
                    }
                    else if (option == "-bm")
                    {
                        if (cursor >= tokens.size())
                        {
                            set_error_text("MTL 解析：-bm 缺少浮点参数");
                            return AssetError::InvalidData;
                        }
                        const std::optional<float> value = parse_float_token(tokens[cursor]);
                        if (!value)
                        {
                            set_error_text("MTL 解析：-bm 需要一个有限浮点值");
                            return AssetError::InvalidData;
                        }
                        reference.bump_multiplier = *value;
                        ++cursor;
                    }
                    else if (option == "-mm")
                    {
                        if ((cursor + 2) > tokens.size())
                        {
                            set_error_text("MTL 解析：-mm 需要两个浮点参数");
                            return AssetError::InvalidData;
                        }
                        if (!parse_float_token(tokens[cursor]) || !parse_float_token(tokens[cursor + 1]))
                        {
                            set_error_text("MTL 解析：-mm 参数必须为有限浮点值");
                            return AssetError::InvalidData;
                        }
                        cursor += 2;
                        ++result.report.unsupported_mtl_options;
                    }
                    else if (option == "-boost")
                    {
                        if (cursor >= tokens.size() || !parse_float_token(tokens[cursor]))
                        {
                            set_error_text("MTL 解析：-boost 需要一个有限浮点值");
                            return AssetError::InvalidData;
                        }
                        ++cursor;
                        ++result.report.unsupported_mtl_options;
                    }
                    else if (option == "-texres")
                    {
                        if (cursor >= tokens.size() || !parse_int_token(tokens[cursor]))
                        {
                            set_error_text("MTL 解析：-texres 需要一个整数");
                            return AssetError::InvalidData;
                        }
                        ++cursor;
                        ++result.report.unsupported_mtl_options;
                    }
                    else if (option == "-imfchan" || option == "-type")
                    {
                        if (cursor >= tokens.size())
                        {
                            set_error_text("MTL 解析：贴图选项缺少参数");
                            return AssetError::InvalidData;
                        }
                        ++cursor;
                        ++result.report.unsupported_mtl_options;
                    }
                    else
                    {
                        set_error_text("MTL 解析：不支持的贴图选项");
                        return AssetError::UnsupportedOperation;
                    }
                }

                if (cursor >= tokens.size())
                {
                    set_error_text("MTL 解析：贴图语句缺少文件名");
                    return AssetError::InvalidData;
                }
                std::string filename;
                for (std::size_t i = cursor; i < tokens.size(); ++i)
                {
                    if (i != cursor)
                    {
                        filename.push_back(' ');
                    }
                    filename.append(tokens[i]);
                }
                const std::optional<std::string> resolved = resolve_relative_reference(base_dir, filename);
                if (!resolved)
                {
                    set_error_text("MTL 解析：贴图引用不是合法相对路径（绝对路径、越界或违反路径策略）");
                    return AssetError::InvalidData;
                }
                total_name_bytes += resolved->size();
                if (total_name_bytes > options.limits.max_name_bytes)
                {
                    set_error_text("MTL 解析：名称与贴图路径字节数超过配额");
                    return AssetError::OutOfBudget;
                }

                reference.path_offset = static_cast<std::uint32_t>(material.string_pool.size());
                reference.path_length = static_cast<std::uint32_t>(resolved->size());
                material.string_pool.append(*resolved);
                material.textures.push_back(reference);
                continue;
            }

            if (keyword == "Tf" || keyword == "sharpness" || keyword == "map_Tf" || keyword == "map_Ns"
                || keyword == "map_refl" || keyword == "map_RMA" || keyword == "map_ORM" || keyword == "map_Pm"
                || keyword == "map_Pr" || keyword == "Pm" || keyword == "Pr" || keyword == "Ps" || keyword == "Pc"
                || keyword == "Pcr" || keyword == "aniso" || keyword == "anisor" || keyword == "disp"
                || keyword == "decal" || keyword == "refl")
            {
                ++result.report.ignored_statements;
                continue;
            }

            set_error_text("MTL 解析：未知语句");
            return AssetError::InvalidData;
        }

        for (MaterialData& material : result.materials)
        {
            material.base_color[3] = material.opacity;
            material.alpha_mode = (material.opacity < 1.0f) ? MaterialAlphaMode::Blend : MaterialAlphaMode::Opaque;
        }
        return result;
    }
} // namespace ID::Asset::Detail
