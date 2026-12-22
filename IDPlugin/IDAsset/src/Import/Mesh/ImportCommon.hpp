#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"

/**
 *  IDAsset 内部：Mesh 源格式（OBJ / MTL / STL）导入的公共选项、配额与诊断报告
 *  （不进公开 include 路径）。
 *
 *  - 选项与报告是纯数据；解析入口把实际发生的情况计数写进 `ImportReport`，不静默吞掉
 *    被忽略的语句、缺失依赖或按策略跳过的退化面；
 *  - `MeshExternalReader` 是留给后续集成的受限外部依赖读取回调：由存储读取器实现，
 *    本组件不依赖其 API，也不做文件系统访问。
 */

namespace ID::Asset::Detail
{
    /**
     *  导入配额：任一计数或源字节数超过上限返回 `OutOfBudget`。
     */
    struct MeshImportLimits
    {
        std::uint32_t max_vertices           = 4'000'000;
        std::uint32_t max_indices            = 24'000'000;
        std::uint32_t max_objects            = 4'096;
        std::uint32_t max_material_slots     = 4'096;
        std::uint32_t max_name_bytes         = 1u << 20;
        std::uint32_t max_polygon_corners    = 4'096;
        std::uint64_t max_source_bytes       = 256ull << 20;
    };

    /**
     *  退化面（零面积面/三角）的处理策略：`Reject` 直接以 `InvalidData` 失败；
     *  `SkipAndRecord` 丢弃并在 `ImportReport::degenerate_faces_skipped` 计数。
     */
    enum class DegeneratePolicy : std::uint8_t
    {
        Reject          = 0,
        SkipAndRecord   = 1,

        Count           = 2,
    };

    /**
     *  缺失外部依赖（mtllib 文件或 usemtl 材质定义）的处理策略：
     *  `Error` 返回 `MissingDependency`；`Record` 继续并在 `ImportReport` 计数。
     */
    enum class MissingDependencyPolicy : std::uint8_t
    {
        Error   = 0,
        Record  = 1,

        Count   = 2,
    };

    /**
     *  OBJ 多对象（`o` / `g`）的处理策略：
     *  - `RequireSingle`：出现多于一个有面的对象时以 `InvalidData` 失败；
     *  - `Select`：只取键等于 `ObjImportOptions::select_key` 的唯一对象，其余计入 `ignored_objects`；
     *  - `MergeAll`：按源文件顺序合并全部对象，对象边界处总是开启新子网格。
     */
    enum class ObjObjectPolicy : std::uint8_t
    {
        RequireSingle   = 0,
        Select          = 1,
        MergeAll        = 2,

        Count           = 3,
    };

    /**
     *  STL 格式选择：`Auto` 同时做完整 ASCII 语法判定与二进制 `84 + 50 × N` 结构判定，
     *  两者都成立时返回 `AmbiguousFormat`，由调用方显式指定 `Ascii` 或 `Binary`。
     */
    enum class StlFormat : std::uint8_t
    {
        Auto    = 0,
        Ascii   = 1,
        Binary  = 2,

        Count   = 3,
    };

    /**
     *  STL 法线来源：`File` 保留文件法线（只校验有限，不归一化）；`RecomputeFromWinding`
     *  按顶点绕序重算并归一化，零长度结果记入 `zero_normals`。
     */
    enum class StlNormalSource : std::uint8_t
    {
        File                    = 0,
        RecomputeFromWinding    = 1,

        Count                   = 2,
    };

    /**
     *  STL 顶点焊接策略：`None` 不焊接（默认）；`ExactPosition` 按位置与法线的精确位模式合并
     *  重复顶点（不提供容差焊接）。
     */
    enum class StlWeldMode : std::uint8_t
    {
        None            = 0,
        ExactPosition   = 1,

        Count           = 2,
    };

    /**
     *  导入报告计数：全部字段为 0 表示没有发生对应情况。
     */
    struct ImportReport
    {
        std::uint32_t degenerate_faces_skipped     = 0;     // 按 SkipAndRecord 跳过的零面积面/三角
        std::uint32_t collinear_corners_dropped    = 0;     // 三角化时合并掉的共线/重复角点
        std::uint32_t convex_fans                  = 0;     // 验证为凸、以扇形三角化的多边形
        std::uint32_t concave_ear_clips            = 0;     // 以耳切三角化的凹多边形
        std::uint32_t ignored_objects              = 0;     // Select 策略下未选中的有面对象数
        std::uint32_t ignored_statements           = 0;     // 未参与几何的已知语句数（vp / 曲线曲面 / Ni 等）
        std::uint32_t unsupported_mtl_options      = 0;     // 已解析但当前材质视图未表示的 MTL map 选项数
        std::uint32_t missing_external_files       = 0;     // Record 策略下缺失的 mtllib 文件数
        std::uint32_t missing_materials            = 0;     // Record 策略下未找到定义的 usemtl 名称数
        std::uint32_t zero_normals                 = 0;     // 生成/重算得到零向量的法线条数
        std::uint32_t welded_vertices              = 0;     // STL 焊接合并掉的顶点数
        std::uint32_t recomputed_normals           = 0;     // STL 重算的三角法线数
        std::uint32_t ignored_triangle_attributes  = 0;     // 二进制 STL 非零 attribute byte count 的三角数
    };

    /**
     *  外部依赖读取回调：把相对源文件所在目录（已规范）的路径读成字节。
     *  返回 `std::nullopt` 表示缺失、超限或被路径策略拒绝；实现不得抛异常。
     */
    using MeshExternalReadFn = std::optional<std::vector<std::byte>> (*)(void* context, std::string_view relative_path);

    struct MeshExternalReader
    {
        MeshExternalReadFn  read_file   = nullptr;
        void*               context     = nullptr;
    };

    /**
     *  @brief 取相对路径的父目录部分（不含结尾分隔符）
     *  @param path 相对路径；可空
     *  @return 最后一个 `/` 或 `\` 之前的部分；没有分隔符时返回空视图
     */
    std::string_view parent_directory_of(std::string_view path) noexcept;

    /**
     *  @brief 把源文件内的相对引用与源文件所在目录合并为规范相对路径
     *  @param base_dir 源文件所在相对目录（`/` 分隔、可空）
     *  @param reference 源文件中的相对引用（OBJ `mtllib` / MTL 贴图路径）
     *  @return 规范路径（`/` 分隔、`.` 与 `..` 已解析且不越出根、通过路径策略）；
     *          绝对路径、含 `:`/NUL、空组件、越出根、过长或违反路径策略时返回 `std::nullopt`
     */
    std::optional<std::string> resolve_relative_reference(std::string_view base_dir, std::string_view reference);

    /**
     *  @brief 严格解析一个浮点记号
     *  @param token 记号（不含空白）
     *  @return 成功且有限时返回 double；语法非法、越界或非有限（inf/nan）返回 `std::nullopt`
     */
    std::optional<double> parse_double_token(std::string_view token);

    /**
     *  @brief 严格解析一个 float 记号
     *  @param token 记号（不含空白）
     *  @return 成功且有限且在 float 范围内时返回 float；否则返回 `std::nullopt`
     */
    std::optional<float> parse_float_token(std::string_view token);

    /**
     *  @brief 严格解析一个十进制整数记号
     *  @param token 记号（不含空白）
     *  @return 成功返回 int64；语法非法或超出 int64 范围返回 `std::nullopt`
     */
    std::optional<std::int64_t> parse_int_token(std::string_view token);
} // namespace ID::Asset::Detail
