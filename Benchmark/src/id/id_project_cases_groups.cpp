#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "benchmark_id.hpp"
#include "benchmark_support.hpp"
#include "id_project_cases.hpp"
#include "id_project_test_support.hpp"

/**
 *  `id.project` 依赖组组（G1–G11）。
 *
 *  被测对象：`dependencies` 混合语法的清单解析、依赖组闭包与 `dependency_group_unselected` 诊断、
 *  依赖组派生 option/宏与条件链接边、resolved 依赖组记录、`build --check` 的 `-D` 传参与离线复核。
 *  契约源：`skills/id-plugin/SKILL.md` 第 4.2、4.5、4.7 节；`skills/id-kernel/SKILL.md` 第 8、10 节；
 *  `docs/id-project-flow-spec.md` §5、§6.2、§10.1、§10.2、§11.4、§12.2、§13.2；
 *  `docs/six-plugin-foundation-plan.md` §6、§7、§8.2。
 *
 *  夹具：合成插件 `IDGameWorld` / `IDGameWorldECS`（依赖组 `[IDRendererRHI, IDRendererOpenGL]` 加必选
 *  上游 `IDLog`、`IDMath`）、两个渲染器、`IDLog`（带清单选项 `ENABLE_TRACE`）与 `IDHost`（必选依赖
 *  `IDRendererOpenGL`，用于"经其它依赖进入闭包"的来源）写在各用例的 `engine/IDPlugin/`。不读写工程根
 *  真实 `IDPlugin/`、`ID/project.json` 与用户项目。
 *
 *  边界：只出正确性判定；不测性能、不记录指标。真实编译由生成项目的普通库构建入口承担，本组用
 *  `build --check` 核对 configure 参数，不在每条用例里重复编译。
 */

namespace
{
    using ID::Bench::Check;
    using ID::Bench::IdProject::AddExit;
    using ID::Bench::IdProject::AppendMingwProfile;
    using ID::Bench::IdProject::CaseRoot;
    using ID::Bench::IdProject::CaseVerdict;
    using ID::Bench::IdProject::CommandResult;
    using ID::Bench::IdProject::Contains;
    using ID::Bench::IdProject::CreateDirectories;
    using ID::Bench::IdProject::HasCategory;
    using ID::Bench::IdProject::IsDirectory;
    using ID::Bench::IdProject::JsonReader;
    using ID::Bench::IdProject::PluginSpec;
    using ID::Bench::IdProject::ReadResolved;
    using ID::Bench::IdProject::ReadText;
    using ID::Bench::IdProject::RemoveTree;
    using ID::Bench::IdProject::RunProject;
    using ID::Bench::IdProject::Snapshot;
    using ID::Bench::IdProject::SnapshotDiff;
    using ID::Bench::IdProject::TakeSnapshot;
    using ID::Bench::IdProject::WritePlugin;
    using ID::Bench::IdProject::WritePluginsJson;
    using ID::Bench::IdProject::WriteText;

    constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);

    /// `IDLog` 的清单选项：验证依赖组派生 `-D` 与既有清单选项 `-D` 在 configure 参数里共存
    constexpr const char* kLogOptions = "[ { \"name\": \"ENABLE_TRACE\", \"type\": \"bool\", \"default\": \"OFF\","
                                        " \"description\": \"Enable the IDLog trace channel\","
                                        " \"defines\": \"ID_LOG_ENABLE_TRACE\" } ]";

    /// 世界插件的混合依赖：必选上游 + 一个"至少选一"的渲染器依赖组（`six-plugin-foundation-plan.md` §6）
    constexpr const char* kWorldDependencies = "[ \"IDLog\", \"IDMath\", [ \"IDRendererRHI\", \"IDRendererOpenGL\" ] ]";

    PluginSpec SimplePlugin(std::string name, std::string dependencies = "[]", std::string options = "[]",
                            std::string requirements = "[]")
    {
        PluginSpec spec;
        spec.name              = std::move(name);
        spec.dependencies_json = std::move(dependencies);
        spec.options_json      = std::move(options);
        spec.requirements_json = std::move(requirements);
        return spec;
    }

    /**
     *  @brief 共用的合法依赖组夹具（三个插件以上的小图，资产足以真实构建）
     *  @note 只写 `<case>/engine/IDPlugin/`，不碰工程根的真实 `IDPlugin/`
     */
    bool WriteWorldFixture(const CaseRoot& root) noexcept
    {
        bool is_ok = true;
        is_ok = WritePlugin(root, SimplePlugin("IDLog", "[]", kLogOptions)) && is_ok;
        is_ok = WritePlugin(root, SimplePlugin("IDMath", "[ \"IDLog\" ]")) && is_ok;
        is_ok = WritePlugin(root, SimplePlugin("IDRendererRHI", "[ \"IDLog\" ]", "[]", "[ \"STATIC_ONLY\" ]")) && is_ok;
        is_ok = WritePlugin(root, SimplePlugin("IDRendererOpenGL", "[ \"IDLog\" ]", "[]", "[ \"STATIC_ONLY\" ]")) && is_ok;
        is_ok = WritePlugin(root, SimplePlugin("IDGameWorld", kWorldDependencies, "[]", "[ \"STATIC_ONLY\" ]")) && is_ok;
        is_ok = WritePlugin(root, SimplePlugin("IDGameWorldECS", kWorldDependencies, "[]", "[ \"STATIC_ONLY\" ]")) && is_ok;
        is_ok = WritePlugin(root, SimplePlugin("IDHost", "[ \"IDRendererOpenGL\" ]")) && is_ok;
        return is_ok;
    }

    /// @brief 清空整个用例根后重建 `project/` 与 `engine/{ID,IDPlugin}`，让同用例内的多个样本互不影响
    void ResetFixture(const CaseRoot& root) noexcept
    {
        RemoveTree(root.dir());
        CreateDirectories(root.project_root());
        CreateDirectories(root.EnginePath("ID"));
        CreateDirectories(root.plugin_root());
    }

    void FinishCase(std::string_view name, const CaseRoot& root, const CaseVerdict& verdict) noexcept
    {
        Check(verdict.IsOk(), name, verdict.Detail());
        if (!verdict.IsOk())
        {
            root.ArchiveEvidence(std::string(name.substr(name.rfind('.') + 1)) + "-fail");
        }
    }

    /// @brief `build <name> --generator ... --config <config> --check`（只复核参数，不执行 configure/build）
    std::vector<std::string> BuildCheckArguments(std::string_view name, std::string_view config)
    {
        std::vector<std::string> arguments = { "project", "build", std::string(name) };
        AppendMingwProfile(arguments);
        arguments.emplace_back("--config");
        arguments.emplace_back(std::string(config));
        arguments.emplace_back("--check");
        return arguments;
    }

    // ---------------- 文本辅助 ----------------

    bool ContainsText(std::string_view text, std::string_view needle) noexcept
    {
        return text.find(needle) != std::string_view::npos;
    }

    std::size_t CountOf(std::string_view text, std::string_view needle) noexcept
    {
        std::size_t count = 0;
        std::size_t begin = 0;
        while ((begin = text.find(needle, begin)) != std::string_view::npos)
        {
            ++count;
            begin += needle.size();
        }
        return count;
    }

    std::string AllText(const CommandResult& result)
    {
        return result.out_text + "\n" + result.err_text;
    }

    /// @brief 按行切分并去掉每行首尾空白（含 `\r`）：逐行比对不受缩进宽度影响
    std::vector<std::string> TrimmedLines(std::string_view text)
    {
        std::vector<std::string> lines;
        std::size_t              begin = 0;
        while (begin <= text.size())
        {
            const std::size_t        end  = text.find('\n', begin);
            const std::size_t        stop = (end == std::string_view::npos) ? text.size() : end;
            std::string_view         line = text.substr(begin, stop - begin);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            {
                line.remove_suffix(1);
            }
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
            {
                line.remove_prefix(1);
            }
            lines.emplace_back(line);
            if (end == std::string_view::npos)
            {
                break;
            }
            begin = end + 1;
        }
        return lines;
    }

    std::size_t CountTrimmedLines(std::string_view text, std::string_view expected)
    {
        std::size_t count = 0;
        for (const std::string& line : TrimmedLines(text))
        {
            if (line == expected)
            {
                ++count;
            }
        }
        return count;
    }

    /**
     *  @brief 某个宏定义行所在 `target_compile_definitions()` 块的作用域关键字
     *  @return `PRIVATE` / `PUBLIC` / `INTERFACE`；找不到定义行或作用域行时返回空串
     *  @note 只向上找到最近的 `target_compile_definitions(` 边界为止，不跨块推断
     */
    std::string DefinitionScope(std::string_view text, std::string_view definition)
    {
        const std::vector<std::string> lines = TrimmedLines(text);
        for (std::size_t index = 0; index < lines.size(); ++index)
        {
            if (lines[index] != definition)
            {
                continue;
            }
            for (std::size_t back = index; back > 0; --back)
            {
                const std::string& line = lines[back - 1];
                if (line == "PRIVATE" || line == "PUBLIC" || line == "INTERFACE")
                {
                    return line;
                }
                if (line.rfind("target_compile_definitions(", 0) == 0)
                {
                    return std::string();
                }
            }
            return std::string();
        }
        return std::string();
    }

    // ---------------- JSON 辅助 ----------------

    /// @brief 对象数组里按某字段取值查元素下标；找不到返回 `kNoIndex`
    std::size_t FindEntry(const JsonReader& reader, std::string_view array_path, std::string_view field,
                          std::string_view value) noexcept
    {
        const std::size_t count = reader.Count(array_path);
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::string prefix = std::string(array_path) + "." + std::to_string(index) + ".";
            if (reader.String(prefix + std::string(field)) == value)
            {
                return index;
            }
        }
        return kNoIndex;
    }

    /**
     *  @brief 把字符串数组按 `,` 连接；`is_sorted` 为真时先排序（与书写顺序无关的集合比对）
     *  @return 路径缺失或不是数组时返回 `"<missing>"`（不与任何期望取值相等）
     */
    std::string JoinArray(const JsonReader& reader, std::string_view path, bool is_sorted)
    {
        const ID::Json::JsonValue* node = reader.Find(path);
        if (node == nullptr || !node->is_array())
        {
            return "<missing>";
        }
        std::vector<std::string> items;
        items.reserve(node->size());
        for (std::size_t index = 0; index < node->size(); ++index)
        {
            const ID::Json::JsonValue& item = (*node)[index];
            items.emplace_back(item.is_string() ? std::string(item.as_string()) : std::string("<non-string>"));
        }
        if (is_sorted)
        {
            std::sort(items.begin(), items.end());
        }
        std::string joined;
        for (const std::string& item : items)
        {
            if (!joined.empty())
            {
                joined.push_back(',');
            }
            joined += item;
        }
        return joined;
    }

    std::string JoinArray(const JsonReader& reader, std::string_view path)
    {
        return JoinArray(reader, path, false);
    }

    std::string JoinSortedArray(const JsonReader& reader, std::string_view path)
    {
        return JoinArray(reader, path, true);
    }

    /// @brief `edges` 里是否存在 `from -> to` 且控制选项恰好等于给定集合（顺序敏感）的边
    bool HasEdge(const JsonReader& reader, std::string_view from, std::string_view to,
                 std::initializer_list<std::string_view> controls) noexcept
    {
        const std::size_t count = reader.Count("edges");
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::string prefix = "edges." + std::to_string(index) + ".";
            if (reader.String(prefix + "from") != from || reader.String(prefix + "to") != to)
            {
                continue;
            }
            if (reader.Count(prefix + "controlling_options") != controls.size())
            {
                continue;
            }
            bool        is_match = true;
            std::size_t position = 0;
            for (const std::string_view control : controls)
            {
                if (reader.String(prefix + "controlling_options." + std::to_string(position)) != control)
                {
                    is_match = false;
                }
                ++position;
            }
            if (is_match)
            {
                return true;
            }
        }
        return false;
    }

    /// @brief `edges` 里是否存在任意一条 `from -> to`（不看控制选项）
    bool HasEdgeTo(const JsonReader& reader, std::string_view from, std::string_view to) noexcept
    {
        const std::size_t count = reader.Count("edges");
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::string prefix = "edges." + std::to_string(index) + ".";
            if (reader.String(prefix + "from") == from && reader.String(prefix + "to") == to)
            {
                return true;
            }
        }
        return false;
    }

    /// @brief 字符串数组里是否有元素含某子串（`retention` 一类）
    bool ArrayHasSubstring(const JsonReader& reader, std::string_view array_path, std::string_view needle) noexcept
    {
        const ID::Json::JsonValue* node = reader.Find(array_path);
        if (node == nullptr || !node->is_array())
        {
            return false;
        }
        for (std::size_t index = 0; index < node->size(); ++index)
        {
            const ID::Json::JsonValue& item = (*node)[index];
            if (item.is_string() && item.as_string().find(needle) != std::string_view::npos)
            {
                return true;
            }
        }
        return false;
    }

    /// @brief 对象数组里某字段是否有值含某子串（`assets[].path` 一类）
    bool ObjectFieldHasSubstring(const JsonReader& reader, std::string_view array_path, std::string_view field,
                                 std::string_view needle) noexcept
    {
        const std::size_t count = reader.Count(array_path);
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::string prefix = std::string(array_path) + "." + std::to_string(index) + ".";
            if (reader.String(prefix + std::string(field)).find(needle) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    }

    // ==================== 用例 ====================

    /// G1：旧纯字符串 `dependencies` 清单仍按原语义解析（自动补齐必选上游、无条件边、无派生开关）
    void CaseG1() noexcept
    {
        const CaseRoot root("g1");
        CaseVerdict    verdict;

        verdict.Add(WritePlugin(root, SimplePlugin("IDLog")), "fixture plugin IDLog");
        verdict.Add(WritePlugin(root, SimplePlugin("IDMath", "[ \"IDLog\" ]")), "fixture plugin IDMath");
        verdict.Add(WritePlugin(root, SimplePlugin("Legacy", "[ \"IDMath\", \"IDLog\" ]")), "fixture plugin Legacy");

        const CommandResult create =
            RunProject(root, {"project", "new", "--name", "G1", "--path", root.project_root(), "--plugin", "Legacy"});
        AddExit(verdict, "new exit0", create, 0);

        JsonReader resolved;
        verdict.Add(ReadResolved(root, resolved), "resolved readable");
        verdict.Add(resolved.Count("dependency_groups") == 0, "resolved.dependency_groups empty");

        const std::size_t legacy = FindEntry(resolved, "snapshot", "plugin", "Legacy");
        verdict.Add(legacy != kNoIndex, "snapshot entry for Legacy");
        if (legacy != kNoIndex)
        {
            const std::string prefix = "snapshot." + std::to_string(legacy) + ".";
            verdict.Add(JoinSortedArray(resolved, prefix + "dependencies") == "IDLog,IDMath",
                        "snapshot[Legacy].dependencies keeps both plain strings");
            verdict.Add(resolved.Count(prefix + "dependency_groups") == 0,
                        "snapshot[Legacy].dependency_groups empty");
        }

        verdict.Add(FindEntry(resolved, "selection", "plugin", "Legacy") != kNoIndex, "Legacy selected");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDMath") != kNoIndex, "IDMath filled via required upstream");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDLog") != kNoIndex, "IDLog filled via required upstream");

        verdict.Add(HasEdge(resolved, "Legacy", "IDMath", {}), "unconditional edge Legacy -> IDMath");
        verdict.Add(HasEdge(resolved, "Legacy", "IDLog", {}), "unconditional edge Legacy -> IDLog");
        verdict.Add(HasEdge(resolved, "IDMath", "IDLog", {}), "unconditional edge IDMath -> IDLog");
        verdict.Add(resolved.Count("edges") == 3, "exactly three edges (no conditional edge for plain strings)");

        std::string generated;
        verdict.Add(ReadText(root.ProjectPath("IDPlugin/Legacy/CMakeLists.txt"), generated),
                    "generated Legacy CMakeLists readable");
        verdict.Add(CountTrimmedLines(generated, "IDMath") == 1 && CountTrimmedLines(generated, "IDLog") == 1,
                    "generated links both required upstreams once each");
        verdict.Add(!ContainsText(generated, "option("), "no option() block for a manifest without options");
        verdict.Add(!ContainsText(generated, "_ENABLE_IDRENDERER"), "no dependency-group option or macro");

        FinishCase("id.project.g1.legacy_dependencies", root, verdict);
    }

    /// G2：合法混合语法（必选字符串 + 一个依赖组）可发现并选中；组员与必选上游存入清单快照
    void CaseG2() noexcept
    {
        const CaseRoot root("g2");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        const CommandResult create = RunProject(root, { "project", "new", "--name", "G2", "--path", root.project_root(),
                                                       "--plugin", "IDGameWorld", "--plugin", "IDRendererOpenGL" });
        AddExit(verdict, "new exit0", create, 0);

        JsonReader resolved;
        verdict.Add(ReadResolved(root, resolved), "resolved readable");

        const std::size_t world = FindEntry(resolved, "snapshot", "plugin", "IDGameWorld");
        verdict.Add(world != kNoIndex, "snapshot entry for IDGameWorld");
        if (world != kNoIndex)
        {
            const std::string prefix = "snapshot." + std::to_string(world) + ".";
            verdict.Add(JoinSortedArray(resolved, prefix + "dependencies") == "IDLog,IDMath",
                        "snapshot[IDGameWorld].dependencies = required upstreams only");
            verdict.Add(resolved.Count(prefix + "dependency_groups") == 1, "one dependency group in snapshot");
            verdict.Add(JoinArray(resolved, prefix + "dependency_groups.0") == "IDRendererRHI,IDRendererOpenGL",
                        "group members stored with the declared order");
        }

        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDGameWorld") != kNoIndex, "IDGameWorld selected");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDRendererOpenGL") != kNoIndex, "IDRendererOpenGL selected");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDRendererRHI") == kNoIndex,
                    "IDRendererRHI not pulled into the closure");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDMath") != kNoIndex,
                    "IDMath filled via the required upstream of the declarer");

        // 首次写出的 plugins.json 不含派生开关：派生 option 只存在于解析结果，不改写用户选择
        std::string plugins_text;
        verdict.Add(ReadText(root.ProjectPath("plugins.json"), plugins_text), "plugins.json readable");
        verdict.Add(!ContainsText(plugins_text, "ENABLE_IDRENDERER"), "plugins.json carries no derived option");

        FinishCase("id.project.g2.mixed_dependencies", root, verdict);
    }

    struct BadGroupSample
    {
        std::string_view plugin       = {};
        std::string_view dependencies = {};
    };

    /// G3：非法依赖组逐一报 `plugin_config_invalid`（warn）并忽略该插件；选中被忽略插件报 `plugin_unknown`(1)
    void CaseG3() noexcept
    {
        const CaseRoot root("g3");
        CaseVerdict    verdict;

        const BadGroupSample samples[] = {
            { "BadIntElement",      "[ \"IDLog\", 42 ]" },
            { "BadObjectElement",   "[ { \"name\": \"IDLog\" } ]" },
            { "BadGroupNonString",  "[ [ \"IDLog\", 42 ] ]" },
            { "BadNestedGroup",     "[ [ \"IDLog\", [ \"IDMath\" ] ] ]" },
            { "BadEmptyGroup",      "[ [] ]" },
            { "BadSingleGroup",     "[ [ \"IDLog\" ] ]" },
            { "BadDupInGroup",      "[ [ \"IDLog\", \"IDLog\" ] ]" },
            { "BadDupAcrossGroups", "[ [ \"IDLog\", \"IDMath\" ], [ \"IDLog\", \"IDHost\" ] ]" },
            { "BadDupWithRequired", "[ \"IDLog\", [ \"IDLog\", \"IDMath\" ] ]" },
            { "BadSelfGroup",       "[ [ \"BadSelfGroup\", \"IDLog\" ] ]" },
            { "BadCommonGroup",     "[ [ \"Common\", \"IDLog\" ] ]" },
            { "BadEmptyMember",     "[ [ \"IDLog\", \"\" ] ]" },
        };

        for (const BadGroupSample& sample : samples)
        {
            const std::string plugin_name(sample.plugin);

            ResetFixture(root);
            verdict.Add(WritePlugin(root, SimplePlugin("IDLog")), plugin_name + ": fixture IDLog");
            verdict.Add(WritePlugin(root, SimplePlugin("IDMath", "[ \"IDLog\" ]")), plugin_name + ": fixture IDMath");
            verdict.Add(WritePlugin(root, SimplePlugin("IDHost")), plugin_name + ": fixture IDHost");
            verdict.Add(WritePlugin(root, SimplePlugin(plugin_name, std::string(sample.dependencies))),
                        plugin_name + ": fixture plugin");

            // 样本一：未选中非法插件 → 只有 warn，退出码不变；该插件不进可选集合
            const CommandResult ignored = RunProject(root, { "project", "new", "--name", "G3", "--path", root.project_root(),
                                                             "--plugin", "IDLog" });
            verdict.Add(ignored.exit_code == 0, plugin_name + ": warn does not change the exit code");
            verdict.Add(HasCategory(ignored, "plugin_config_invalid"), plugin_name + ": plugin_config_invalid warn");
            verdict.Add(Contains(ignored, plugin_name), plugin_name + ": diagnostic names the ignored plugin");

            JsonReader resolved;
            verdict.Add(ReadResolved(root, resolved) && FindEntry(resolved, "selection", "plugin", plugin_name) == kNoIndex,
                        plugin_name + ": ignored plugin not in resolved.selection");

            // 样本二：选中被忽略的插件 → plugin_unknown(1)
            const CommandResult selected = RunProject(root, { "project", "new", "--name", "G3Select",
                                                              "--path", root.CasePath("project-select"),
                                                              "--plugin", plugin_name });
            AddExit(verdict, plugin_name + ": selecting the ignored plugin exit1", selected, 1);
            verdict.Add(HasCategory(selected, "plugin_unknown"), plugin_name + ": plugin_unknown(1)");
            verdict.Add(Contains(selected, "原始原因"), plugin_name + ": keeps the original ignore reason");
        }

        FinishCase("id.project.g3.invalid_group_lists", root, verdict);
    }

    /// G4：依赖组引用未知成员报 `dependency_unknown`（warn、忽略引用方）；选中被忽略插件报 `plugin_unknown`(1)
    void CaseG4() noexcept
    {
        const CaseRoot root("g4");
        CaseVerdict    verdict;

        verdict.Add(WritePlugin(root, SimplePlugin("IDLog")), "fixture IDLog");
        verdict.Add(WritePlugin(root, SimplePlugin("BadUnknownGroup", "[ [ \"IDLog\", \"IDGhost\" ] ]")),
                    "fixture plugin with an unknown group member");

        const CommandResult ignored = RunProject(root, { "project", "new", "--name", "G4", "--path", root.project_root(),
                                                         "--plugin", "IDLog" });
        verdict.Add(ignored.exit_code == 0, "warn does not change the exit code");
        verdict.Add(HasCategory(ignored, "dependency_unknown"), "dependency_unknown warn");
        verdict.Add(!HasCategory(ignored, "plugin_config_invalid"), "unknown member is not a manifest shape error");
        verdict.Add(Contains(ignored, "BadUnknownGroup"), "diagnostic names the referencing plugin");
        verdict.Add(Contains(ignored, "IDGhost"), "diagnostic names the unknown member");

        JsonReader resolved;
        verdict.Add(ReadResolved(root, resolved), "resolved readable");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "BadUnknownGroup") == kNoIndex,
                    "ignored referencing plugin not in resolved.selection");

        const CommandResult selected = RunProject(root, { "project", "new", "--name", "G4Select",
                                                          "--path", root.CasePath("project-select"),
                                                          "--plugin", "BadUnknownGroup" });
        AddExit(verdict, "selecting the ignored plugin exit1", selected, 1);
        verdict.Add(HasCategory(selected, "plugin_unknown"), "plugin_unknown(1)");
        verdict.Add(Contains(selected, "原始原因") && Contains(selected, "IDGhost"),
                    "keeps the original reason (unknown group member)");

        FinishCase("id.project.g4.unknown_group_member", root, verdict);
    }

    /// G5：只选声明依赖组的插件、组内无成员被选 → `dependency_group_unselected`(1)，列全候选，零写入
    void CaseG5() noexcept
    {
        const CaseRoot root("g5");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        // 样本一：`new` 只给声明方
        const Snapshot     before_new = TakeSnapshot(root);
        const CommandResult create    = RunProject(root, { "project", "new", "--name", "G5", "--path", root.project_root(),
                                                           "--plugin", "IDGameWorld" });
        const Snapshot     after_new  = TakeSnapshot(root);

        AddExit(verdict, "new exit1", create, 1);
        verdict.Add(HasCategory(create, "dependency_group_unselected"), "dependency_group_unselected(1)");
        verdict.Add(Contains(create, "IDGameWorld"), "diagnostic names the declarer");
        verdict.Add(Contains(create, "IDRendererRHI") && Contains(create, "IDRendererOpenGL"),
                    "diagnostic lists every candidate member");
        verdict.Add(!HasCategory(create, "plugin_unknown") && !HasCategory(create, "dependency_unknown"),
                    "group unselected is neither an unknown plugin nor an unknown reference");
        const std::string new_diff = SnapshotDiff(before_new, after_new);
        verdict.Add(new_diff.empty(), "new: no partial write");
        if (!new_diff.empty())
        {
            verdict.Note("new-diff", new_diff.substr(0, 300));
        }
        verdict.Add(!IsDirectory(root.ProjectPath("IDGenerated")), "new: no IDGenerated/");

        // 样本二：已提交项目上把渲染器从 plugins.json 去掉 → update 同样报该类别且零写
        ResetFixture(root);
        verdict.Add(WriteWorldFixture(root), "world fixture (second sample)");
        AddExit(verdict, "second sample new exit0",
                RunProject(root, { "project", "new", "--name", "G5", "--path", root.project_root(),
                                   "--plugin", "IDGameWorld", "--plugin", "IDRendererOpenGL" }),
                0);
        verdict.Add(WritePluginsJson(root, "G5",
                                     "[ { \"name\": \"IDGameWorld\", \"linkage_type\": \"static\", \"options\": {} } ]"),
                    "plugins.json drops the renderer");

        const Snapshot     before_update = TakeSnapshot(root);
        const CommandResult update        = RunProject(root, { "project", "update", "G5" });
        const Snapshot     after_update  = TakeSnapshot(root);

        AddExit(verdict, "update exit1", update, 1);
        verdict.Add(HasCategory(update, "dependency_group_unselected"), "update: dependency_group_unselected(1)");
        verdict.Add(Contains(update, "IDGameWorld") && Contains(update, "IDRendererRHI")
                        && Contains(update, "IDRendererOpenGL"),
                    "update: diagnostic names the declarer and the candidates");
        const std::string update_diff = SnapshotDiff(before_update, after_update);
        verdict.Add(update_diff.empty(), "update: zero write");
        if (!update_diff.empty())
        {
            verdict.Note("update-diff", update_diff.substr(0, 300));
        }

        FinishCase("id.project.g5.group_unselected", root, verdict);
    }

    /// G6：世界插件 + 单渲染器成功；未选渲染器不进闭包/资产/目标/`add_subdirectory`/链接
    void CaseG6() noexcept
    {
        const CaseRoot root("g6");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        const CommandResult create = RunProject(root, { "project", "new", "--name", "G6", "--path", root.project_root(),
                                                       "--plugin", "IDGameWorld", "--plugin", "IDRendererOpenGL" });
        AddExit(verdict, "new exit0", create, 0);

        JsonReader resolved;
        verdict.Add(ReadResolved(root, resolved), "resolved readable");

        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDRendererRHI") == kNoIndex,
                    "unselected renderer not in the closure");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDRendererOpenGL") != kNoIndex,
                    "selected renderer in the closure");

        verdict.Add(HasEdge(resolved, "IDGameWorld", "IDRendererOpenGL", { "ENABLE_IDRENDEREROPENGL" }),
                    "only the enabled member has a conditional edge, controlled by its derived option");
        verdict.Add(!HasEdgeTo(resolved, "IDGameWorld", "IDRendererRHI"), "no edge to the unselected member");
        verdict.Add(HasEdge(resolved, "IDGameWorld", "IDLog", {}) && HasEdge(resolved, "IDGameWorld", "IDMath", {}),
                    "required upstreams remain unconditional edges");

        verdict.Add(ObjectFieldHasSubstring(resolved, "assets", "path", "IDRendererOpenGL"),
                    "selected renderer assets are copied");
        verdict.Add(!ObjectFieldHasSubstring(resolved, "assets", "path", "IDRendererRHI"),
                    "unselected renderer has no asset entry");
        verdict.Add(!ArrayHasSubstring(resolved, "retention", "IDRendererRHI"),
                    "unselected renderer not in the retention set");
        verdict.Add(IsDirectory(root.ProjectPath("IDPlugin/IDRendererOpenGL")), "selected renderer directory exists");
        verdict.Add(!IsDirectory(root.ProjectPath("IDPlugin/IDRendererRHI")), "unselected renderer has no copied directory");

        std::string plugin_list;
        verdict.Add(ReadText(root.ProjectPath("IDPlugin/CMakeLists.txt"), plugin_list),
                    "IDPlugin/CMakeLists.txt readable");
        verdict.Add(ContainsText(plugin_list, "add_subdirectory(IDRendererOpenGL)"),
                    "selected renderer added as a subdirectory");
        verdict.Add(!ContainsText(plugin_list, "add_subdirectory(IDRendererRHI)"),
                    "unselected renderer not added as a subdirectory");

        std::string generated;
        verdict.Add(ReadText(root.ProjectPath("IDPlugin/IDGameWorld/CMakeLists.txt"), generated),
                    "generated IDGameWorld CMakeLists readable");
        verdict.Add(CountTrimmedLines(generated, "IDRendererOpenGL") == 1, "exactly one link item to the enabled member");
        verdict.Add(CountTrimmedLines(generated, "IDRendererRHI") == 0, "no link item to the unselected member");
        verdict.Add(CountTrimmedLines(generated, "if(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL)") == 2,
                    "enabled member: one macro branch + one conditional link block");
        verdict.Add(CountTrimmedLines(generated, "if(IDGAMEWORLD_ENABLE_IDRENDERERRHI)") == 1,
                    "unselected member: macro branch only, no conditional link block");

        FinishCase("id.project.g6.world_one_renderer", root, verdict);
    }

    /// G7：世界插件 + 两个渲染器都选成功；两者进入闭包，两条条件链接存在
    void CaseG7() noexcept
    {
        const CaseRoot root("g7");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        const CommandResult create = RunProject(root, { "project", "new", "--name", "G7", "--path", root.project_root(),
                                                       "--plugin", "IDGameWorld", "--plugin", "IDRendererRHI",
                                                       "--plugin", "IDRendererOpenGL" });
        AddExit(verdict, "new exit0", create, 0);

        JsonReader resolved;
        verdict.Add(ReadResolved(root, resolved), "resolved readable");

        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDRendererRHI") != kNoIndex, "IDRendererRHI in the closure");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDRendererOpenGL") != kNoIndex,
                    "IDRendererOpenGL in the closure");
        verdict.Add(HasEdge(resolved, "IDGameWorld", "IDRendererRHI", { "ENABLE_IDRENDERERRHI" }),
                    "conditional edge to IDRendererRHI carries its derived option");
        verdict.Add(HasEdge(resolved, "IDGameWorld", "IDRendererOpenGL", { "ENABLE_IDRENDEREROPENGL" }),
                    "conditional edge to IDRendererOpenGL carries its derived option");
        verdict.Add(ObjectFieldHasSubstring(resolved, "assets", "path", "IDRendererRHI")
                        && ObjectFieldHasSubstring(resolved, "assets", "path", "IDRendererOpenGL"),
                    "both renderer asset sets are copied");

        std::string plugin_list;
        verdict.Add(ReadText(root.ProjectPath("IDPlugin/CMakeLists.txt"), plugin_list),
                    "IDPlugin/CMakeLists.txt readable");
        verdict.Add(ContainsText(plugin_list, "add_subdirectory(IDRendererRHI)")
                        && ContainsText(plugin_list, "add_subdirectory(IDRendererOpenGL)"),
                    "both renderers added as subdirectories");

        std::string generated;
        verdict.Add(ReadText(root.ProjectPath("IDPlugin/IDGameWorld/CMakeLists.txt"), generated),
                    "generated IDGameWorld CMakeLists readable");
        verdict.Add(CountTrimmedLines(generated, "IDRendererRHI") == 1, "one link item to IDRendererRHI");
        verdict.Add(CountTrimmedLines(generated, "IDRendererOpenGL") == 1, "one link item to IDRendererOpenGL");
        verdict.Add(CountTrimmedLines(generated, "if(IDGAMEWORLD_ENABLE_IDRENDERERRHI)") == 2,
                    "IDRendererRHI: macro branch + conditional link block");
        verdict.Add(CountTrimmedLines(generated, "if(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL)") == 2,
                    "IDRendererOpenGL: macro branch + conditional link block");

        FinishCase("id.project.g7.world_two_renderers", root, verdict);
    }

    /// G8：两个世界插件同时启用时各自独立检查同一依赖组；来源区分 direct 与 closure
    void CaseG8() noexcept
    {
        const CaseRoot root("g8");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        const CommandResult create = RunProject(root, { "project", "new", "--name", "G8", "--path", root.project_root(),
                                                       "--plugin", "IDGameWorld", "--plugin", "IDGameWorldECS",
                                                       "--plugin", "IDRendererRHI", "--plugin", "IDHost" });
        AddExit(verdict, "new exit0", create, 0);

        JsonReader resolved;
        verdict.Add(ReadResolved(root, resolved), "resolved readable");
        verdict.Add(resolved.Count("dependency_groups") == 2, "two world plugins each record their own group");
        verdict.Add(FindEntry(resolved, "selection", "plugin", "IDRendererOpenGL") != kNoIndex,
                    "IDRendererOpenGL enters the closure through IDHost");

        const std::string declarers[2]        = { "IDGameWorld", "IDGameWorldECS" };
        const std::string tags[2]             = { "GAMEWORLD", "GAMEWORLDECS" };

        for (std::size_t declarer_index = 0; declarer_index < 2; ++declarer_index)
        {
            const std::string& declarer = declarers[declarer_index];
            const std::string& tag      = tags[declarer_index];

            const std::size_t group = FindEntry(resolved, "dependency_groups", "plugin", declarer);
            verdict.Add(group != kNoIndex, declarer + ": dependency group record present");
            if (group == kNoIndex)
            {
                continue;
            }

            const std::string prefix = "dependency_groups." + std::to_string(group) + ".";
            verdict.Add(JoinArray(resolved, prefix + "members") == "IDRendererRHI,IDRendererOpenGL",
                        declarer + ": members keep the declared order");
            verdict.Add(JoinSortedArray(resolved, prefix + "enabled") == "IDRendererOpenGL,IDRendererRHI",
                        declarer + ": both members are enabled");

            const std::size_t rhi_switch = FindEntry(resolved, prefix + "switches", "member", "IDRendererRHI");
            const std::size_t gl_switch  = FindEntry(resolved, prefix + "switches", "member", "IDRendererOpenGL");
            verdict.Add(rhi_switch != kNoIndex && gl_switch != kNoIndex, declarer + ": one switch per member");

            if (rhi_switch != kNoIndex)
            {
                const std::string item = prefix + "switches." + std::to_string(rhi_switch) + ".";
                verdict.Add(resolved.Bool(item + "is_enabled", false) && resolved.String(item + "source") == "direct"
                                && resolved.String(item + "option_var") == "ID" + tag + "_ENABLE_IDRENDERERRHI"
                                && resolved.String(item + "option_value") == "ON"
                                && resolved.String(item + "macro") == "ID_" + tag + "_ENABLE_IDRENDERERRHI"
                                && resolved.String(item + "macro_value") == "1",
                            declarer + ": directly selected member is ON / 1 with the derived names");
            }
            if (gl_switch != kNoIndex)
            {
                const std::string item = prefix + "switches." + std::to_string(gl_switch) + ".";
                verdict.Add(resolved.Bool(item + "is_enabled", false) && resolved.String(item + "source") == "closure"
                                && resolved.String(item + "option_var") == "ID" + tag + "_ENABLE_IDRENDEREROPENGL"
                                && resolved.String(item + "option_value") == "ON"
                                && resolved.String(item + "macro") == "ID_" + tag + "_ENABLE_IDRENDEREROPENGL"
                                && resolved.String(item + "macro_value") == "1",
                            declarer + ": member already in the closure is marked closure / ON / 1");
            }

            std::size_t conditional_edges = 0;
            const std::size_t edge_count  = resolved.Count("edges");
            for (std::size_t index = 0; index < edge_count; ++index)
            {
                const std::string edge = "edges." + std::to_string(index) + ".";
                if (resolved.String(edge + "from") == declarer && resolved.Count(edge + "controlling_options") == 1)
                {
                    ++conditional_edges;
                }
            }
            verdict.Add(conditional_edges == 2, declarer + ": exactly two conditional edges");
        }

        // 样本二：两个世界插件同时启用、渲染器一个都不选 → 各自报一次依赖组未选择
        ResetFixture(root);
        verdict.Add(WriteWorldFixture(root), "world fixture (second sample)");
        const CommandResult none = RunProject(root, { "project", "new", "--name", "G8b", "--path", root.project_root(),
                                                      "--plugin", "IDGameWorld", "--plugin", "IDGameWorldECS" });
        AddExit(verdict, "both declarers without a renderer exit1", none, 1);
        verdict.Add(CountOf(AllText(none), "dependency_group_unselected") == 2,
                    "each declarer reports its own dependency_group_unselected");
        verdict.Add(Contains(none, "IDGameWorld") && Contains(none, "IDGameWorldECS"),
                    "both declarers named in the diagnostics");

        FinishCase("id.project.g8.two_world_plugins", root, verdict);
    }

    /// G9：派生 option/宏的命名与取值、描述、resolved 依赖组记录与 `option_sources=dependency_group`
    void CaseG9() noexcept
    {
        const CaseRoot root("g9");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        const CommandResult create = RunProject(root, { "project", "new", "--name", "G9", "--path", root.project_root(),
                                                       "--plugin", "IDGameWorld", "--plugin", "IDRendererOpenGL" });
        AddExit(verdict, "new exit0", create, 0);

        std::string generated;
        verdict.Add(ReadText(root.ProjectPath("IDPlugin/IDGameWorld/CMakeLists.txt"), generated),
                    "generated IDGameWorld CMakeLists readable");

        verdict.Add(CountTrimmedLines(generated,
                                      "option(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL \"Enable IDRendererOpenGL for IDGameWorld\" ON)")
                        == 1,
                    "derived option for the enabled member: ON with declarer and member in the description");
        verdict.Add(CountTrimmedLines(generated,
                                      "option(IDGAMEWORLD_ENABLE_IDRENDERERRHI \"Enable IDRendererRHI for IDGameWorld\" OFF)")
                        == 1,
                    "derived option for the unselected member: OFF with declarer and member in the description");

        verdict.Add(CountTrimmedLines(generated, "ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL=1") == 1
                        && CountTrimmedLines(generated, "ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL=0") == 1,
                    "mutually exclusive if()/else() branches for the enabled member (=1 / =0)");
        verdict.Add(CountTrimmedLines(generated, "ID_GAMEWORLD_ENABLE_IDRENDERERRHI=1") == 1
                        && CountTrimmedLines(generated, "ID_GAMEWORLD_ENABLE_IDRENDERERRHI=0") == 1,
                    "mutually exclusive if()/else() branches for the unselected member (=1 / =0)");
        verdict.Add(CountTrimmedLines(generated, "else()") == 2, "one else() branch per derived option");
        verdict.Add(DefinitionScope(generated, "ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL=1") == "PRIVATE"
                        && DefinitionScope(generated, "ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL=0") == "PRIVATE",
                    "enabled member macro is PRIVATE in the declarer's own translation unit");
        verdict.Add(DefinitionScope(generated, "ID_GAMEWORLD_ENABLE_IDRENDERERRHI=1") == "PRIVATE"
                        && DefinitionScope(generated, "ID_GAMEWORLD_ENABLE_IDRENDERERRHI=0") == "PRIVATE",
                    "unselected member macro is PRIVATE as well");

        JsonReader resolved;
        verdict.Add(ReadResolved(root, resolved), "resolved readable");

        const std::size_t group = FindEntry(resolved, "dependency_groups", "plugin", "IDGameWorld");
        verdict.Add(group != kNoIndex, "resolved.dependency_groups has an IDGameWorld record");
        if (group != kNoIndex)
        {
            const std::string prefix = "dependency_groups." + std::to_string(group) + ".";
            verdict.Add(JoinArray(resolved, prefix + "members") == "IDRendererRHI,IDRendererOpenGL",
                        "resolved group members = the declared group");
            verdict.Add(JoinArray(resolved, prefix + "enabled") == "IDRendererOpenGL",
                        "resolved enabled members = only the selected member");

            const std::size_t rhi_switch = FindEntry(resolved, prefix + "switches", "member", "IDRendererRHI");
            const std::size_t gl_switch  = FindEntry(resolved, prefix + "switches", "member", "IDRendererOpenGL");
            verdict.Add(rhi_switch != kNoIndex && gl_switch != kNoIndex, "one switch per member in resolved");

            if (rhi_switch != kNoIndex)
            {
                const std::string item = prefix + "switches." + std::to_string(rhi_switch) + ".";
                verdict.Add(!resolved.Bool(item + "is_enabled", true) && resolved.String(item + "source") == "unselected"
                                && resolved.String(item + "option_var") == "IDGAMEWORLD_ENABLE_IDRENDERERRHI"
                                && resolved.String(item + "option_value") == "OFF"
                                && resolved.String(item + "macro") == "ID_GAMEWORLD_ENABLE_IDRENDERERRHI"
                                && resolved.String(item + "macro_value") == "0",
                            "unselected switch: is_enabled=false / source=unselected / OFF / 0");
            }
            if (gl_switch != kNoIndex)
            {
                const std::string item = prefix + "switches." + std::to_string(gl_switch) + ".";
                verdict.Add(resolved.Bool(item + "is_enabled", false) && resolved.String(item + "source") == "direct"
                                && resolved.String(item + "option_var") == "IDGAMEWORLD_ENABLE_IDRENDEREROPENGL"
                                && resolved.String(item + "option_value") == "ON"
                                && resolved.String(item + "macro") == "ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL"
                                && resolved.String(item + "macro_value") == "1",
                            "enabled switch: is_enabled=true / source=direct / ON / 1");
            }
        }

        const std::size_t world_selection = FindEntry(resolved, "selection", "plugin", "IDGameWorld");
        verdict.Add(world_selection != kNoIndex, "IDGameWorld selection entry present");
        if (world_selection != kNoIndex)
        {
            const std::string prefix = "selection." + std::to_string(world_selection) + ".";
            verdict.Add(JoinArray(resolved, prefix + "option_names") == "ENABLE_IDRENDEREROPENGL,ENABLE_IDRENDERERRHI",
                        "selection option_names = ENABLE_<MEMBER_UPPER> per member");
            verdict.Add(JoinArray(resolved, prefix + "option_values") == "ON,OFF",
                        "selection option_values follow the effective values");
            verdict.Add(JoinArray(resolved, prefix + "option_sources") == "dependency_group,dependency_group",
                        "derived options are marked with option_sources=dependency_group");
        }

        const std::size_t world_target = FindEntry(resolved, "targets", "plugin", "IDGameWorld");
        verdict.Add(world_target != kNoIndex, "IDGameWorld target entry present");
        if (world_target != kNoIndex)
        {
            const std::string prefix = "targets." + std::to_string(world_target) + ".";
            verdict.Add(JoinArray(resolved, prefix + "option_vars")
                            == "IDGAMEWORLD_ENABLE_IDRENDEREROPENGL,IDGAMEWORLD_ENABLE_IDRENDERERRHI",
                        "target option_vars = ID<TAG>_ENABLE_<MEMBER_UPPER>");
            verdict.Add(JoinArray(resolved, prefix + "option_defines")
                            == "ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL,ID_GAMEWORLD_ENABLE_IDRENDERERRHI",
                        "target option_defines = ID_<TAG>_ENABLE_<MEMBER_UPPER>");
        }

        // 清单选项（IDLog 的 ENABLE_TRACE）仍是 default 来源，不与 dependency_group 混同
        const std::size_t log_selection = FindEntry(resolved, "selection", "plugin", "IDLog");
        verdict.Add(log_selection != kNoIndex, "IDLog selection entry present");
        if (log_selection != kNoIndex)
        {
            const std::string prefix = "selection." + std::to_string(log_selection) + ".";
            verdict.Add(JoinArray(resolved, prefix + "option_names") == "ENABLE_TRACE"
                            && JoinArray(resolved, prefix + "option_values") == "OFF"
                            && JoinArray(resolved, prefix + "option_sources") == "default",
                        "manifest option keeps source=default and is not marked as dependency_group");
        }

        FinishCase("id.project.g9.derived_options", root, verdict);
    }

    /// G10：`build --check` 的 configure 参数含每个成员的 `-DID<TAG>_ENABLE_<MEMBER_UPPER>=ON/OFF`，与清单选项 `-D` 共存
    void CaseG10() noexcept
    {
        const CaseRoot root("g10");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        const CommandResult create = RunProject(root, { "project", "new", "--name", "G10", "--path", root.project_root(),
                                                       "--plugin", "IDGameWorld", "--plugin", "IDRendererOpenGL",
                                                       "--plugin", "IDLog:ENABLE_TRACE=ON" });
        AddExit(verdict, "new exit0", create, 0);

        const Snapshot     before = TakeSnapshot(root);
        const CommandResult check  = RunProject(root, BuildCheckArguments("G10", "debug"));
        const Snapshot     after  = TakeSnapshot(root);

        AddExit(verdict, "build --check exit0", check, 0);
        verdict.Add(ContainsText(check.out_text, "将执行一次构建"), "prints the planned configure/build argv");
        verdict.Add(ContainsText(check.out_text, "-DIDGAMEWORLD_ENABLE_IDRENDEREROPENGL=ON"),
                    "enabled member passed as -D...=ON");
        verdict.Add(ContainsText(check.out_text, "-DIDGAMEWORLD_ENABLE_IDRENDERERRHI=OFF"),
                    "unselected member passed as -D...=OFF");
        verdict.Add(ContainsText(check.out_text, "-DIDLOG_ENABLE_TRACE=ON"),
                    "manifest option -D coexists with the derived ones");
        verdict.Add(SnapshotDiff(before, after).empty(), "build --check zero write");

        // 样本二：两个渲染器都直接选择 → 两条派生 -D 都是 ON，清单选项仍按 plugins.json 取值
        const CommandResult both = RunProject(root, { "project", "new", "--name", "G10Both",
                                                      "--path", root.CasePath("project-both"),
                                                      "--plugin", "IDGameWorld", "--plugin", "IDRendererRHI",
                                                      "--plugin", "IDRendererOpenGL", "--plugin", "IDLog:ENABLE_TRACE=OFF" });
        AddExit(verdict, "both new exit0", both, 0);
        const CommandResult both_check = RunProject(root, BuildCheckArguments("G10Both", "debug"));
        AddExit(verdict, "both build --check exit0", both_check, 0);
        verdict.Add(ContainsText(both_check.out_text, "-DIDGAMEWORLD_ENABLE_IDRENDERERRHI=ON")
                        && ContainsText(both_check.out_text, "-DIDGAMEWORLD_ENABLE_IDRENDEREROPENGL=ON"),
                    "both members passed as -D...=ON");
        verdict.Add(ContainsText(both_check.out_text, "-DIDLOG_ENABLE_TRACE=OFF"),
                    "manifest option value follows the explicit selection");

        FinishCase("id.project.g10.build_check_arguments", root, verdict);
    }

    /// G11：离线复核——隐藏源插件目录后 `build --check` 不失败；去掉渲染器后报 `stale_generated`(1)
    void CaseG11() noexcept
    {
        const CaseRoot root("g11");
        CaseVerdict    verdict;

        verdict.Add(WriteWorldFixture(root), "world fixture");

        const CommandResult create = RunProject(root, { "project", "new", "--name", "G11", "--path", root.project_root(),
                                                       "--plugin", "IDGameWorld", "--plugin", "IDRendererOpenGL",
                                                       "--plugin", "IDLog:ENABLE_TRACE=ON" });
        AddExit(verdict, "new exit0", create, 0);

        // 隐藏源插件目录：已提交项目的 build --check 只用 resolved 快照，不因源插件不可用失败
        const std::string moved = root.CasePath("moved-IDPlugin");
        std::error_code   error;
        std::filesystem::rename(std::filesystem::path(root.plugin_root()), std::filesystem::path(moved), error);
        verdict.Add(!error && IsDirectory(moved) && !IsDirectory(root.plugin_root()),
                    "source plugin library moved out of the engine root");

        const CommandResult offline = RunProject(root, BuildCheckArguments("G11", "debug"));
        AddExit(verdict, "offline build --check exit0", offline, 0);
        verdict.Add(ContainsText(offline.out_text, "-DIDGAMEWORLD_ENABLE_IDRENDEREROPENGL=ON"),
                    "offline argv still passes the enabled member as ON");
        verdict.Add(ContainsText(offline.out_text, "-DIDGAMEWORLD_ENABLE_IDRENDERERRHI=OFF"),
                    "offline argv still passes the unselected member as OFF");
        verdict.Add(!ContainsText(AllText(offline), moved) && !HasCategory(offline, "plugin_unknown"),
                    "offline check does not look at the hidden source library");

        // 去掉渲染器：离线复核报 stale_generated(1)，诊断附依赖组未选择的实际原因
        verdict.Add(WritePluginsJson(root, "G11",
                                     "[ { \"name\": \"IDLog\", \"linkage_type\": \"static\","
                                     " \"options\": { \"ENABLE_TRACE\": \"ON\" } },"
                                     " { \"name\": \"IDGameWorld\", \"linkage_type\": \"static\", \"options\": {} } ]"),
                    "plugins.json drops the renderer");

        const Snapshot     before = TakeSnapshot(root);
        const CommandResult stale  = RunProject(root, BuildCheckArguments("G11", "debug"));
        const Snapshot     after  = TakeSnapshot(root);

        AddExit(verdict, "stale build --check exit1", stale, 1);
        verdict.Add(HasCategory(stale, "stale_generated"), "stale_generated(1)");
        verdict.Add(Contains(stale, "IDGameWorld") && Contains(stale, "IDRendererRHI")
                        && Contains(stale, "IDRendererOpenGL"),
                    "stale diagnostic carries the declarer and the full candidate list");
        verdict.Add(Contains(stale, "闭包"), "stale diagnostic states the group members are not in the closure");
        verdict.Add(SnapshotDiff(before, after).empty(), "stale build --check zero write");

        FinishCase("id.project.g11.offline_recheck", root, verdict);
    }
} // namespace

namespace ID::Bench
{
    void IdProjectCasesDependencyGroups() noexcept
    {
        CaseG1();
        CaseG2();
        CaseG3();
        CaseG4();
        CaseG5();
        CaseG6();
        CaseG7();
        CaseG8();
        CaseG9();
        CaseG10();
        CaseG11();
    }
} // namespace ID::Bench
