#pragma once

#include <cstdint>
#include <type_traits>

#include "IDMath/Container/Quaternion.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Geometry/3D/Position.hpp"

#include "IDPhysicsCore.hpp"

/**
 *  世界坐标值类型与坐标运算（设计 §5.1 的最小落地）。
 *
 *  约定（面向消费者的规范）：
 *  - 右手系、+Y 向上，单位米；四元数沿用 IDMath 的 `(x,y,z,w)` 与 `parent * local`。
 *  - 世界点由整数格号 `CellCoord` 与该格内的局部坐标 `local` 组成，**整数格号是权威位置的一部分**，
 *    不能折叠进 float 或丢弃；局部坐标合法区间是 `[-L/2, L/2)`。
 *  - 格边长 `L` 由调用方传入（世界默认 256 m），只支持二幂格长 `2^-125 .. 2^127`（即 `L <= FLT_MAX`、
 *    `L/2 >= FLT_MIN`，`L` 与 `L/2` 都能由 `float` 精确表示）；否则返回 `UnsupportedCellSize`。
 *  - 规范化按 `cell + local` 分解逐轴进行：`L` 是二次幂，`double` 上以 `trunc(value / L)` 取整数格步长、
 *    与原值相减取精确余数（不在大数上加减 `L/2`），余数落到 `[-L/2, L/2)` 后再转 `float`；
 *    **余量转 float 后若舍入到右界 `L/2`，再进一格并把局部值折回 `-L/2`**。负坐标用同一规则，
 *    进位判定基于原值。
 *  - 逐对差先做受检 `int64` 格差（`|格差| > 2^53` 在整数域拒绝，不转 double 后再比、不取 `abs`），
 *    再对 `cellA/cellB` 格差乘 `L` 与两局部坐标做**多项式精确展开**（TwoSum 无损和）后正确舍入成一个
 *    `double`；**禁止先把两个绝对世界点转 float 再相减**，本实现也不构造全局坐标。精度保证：成功时
 *    返回值就是精确值的正确舍入，二幂处上下间距不等时按尾差方向取该侧中点，恰好中点按 ties-to-even；
 *    尾差越过相邻可表示数或结果超出 float 范围时不确证，返回 `PrecisionLoss`，不静默给出截断结果。
 *  - 精度边界显式拒绝：整数格步长超过 `2^53`、格号加减溢出 `int64`（含 `INT64_MIN`/`INT64_MAX` 边界）、
 *    结果超出 `float` 范围（`|delta| > FLT_MAX`）或正确舍入无法确证，返回 `PrecisionLoss`；
 *    任何非有限的位置/位移输入返回 `NonFinite`；预算非法（负数或非有限）返回 `InvalidArgument`；
 *    边长在转 `float` 前先做范围检查，不用 `long double` 冒充更高精度。
 *  - 所有运算均为纯值运算：不抛异常、不改输入；失败时返回默认构造的 `value` 与对应 `error`。
 *  - 本头不依赖日志初始化，也不要求消费者包含任何其它世界头；只用坐标类型时单独包含本头即可。
 */

namespace ID::Physics
{
    // 世界分区的整数格子坐标。整数 Cell 是权威世界位置的一部分，不进入 float 局部坐标。
    struct CellCoord
    {
        std::int64_t x = 0;
        std::int64_t y = 0;
        std::int64_t z = 0;
    };

    // 世界点：整数格号 + 该格内的局部坐标（`local ∈ [-L/2, L/2)`）。
    struct WorldPoint
    {
        CellCoord                   cell{};
        Math::Geometry3D::Position  local{};
    };

    // 世界姿态：世界点 + IDMath 四元数。位置由 `normalize_world_point` 同一规则规范化。
    struct WorldPose
    {
        WorldPoint  position{};
        Math::Quat  rotation{};
    };

    // 坐标运算的失败原因；`None` 表示成功。失败不修改输入，返回值的 `value` 为默认值。
    enum class WorldPointError : std::uint8_t
    {
        None = 0,
        NonFinite,             // 位置/位移输入含 NaN 或 inf
        UnsupportedCellSize,   // L 不在二幂范围 2^-125..2^127 内（含非有限、非正、非二次幂）
        CellOverflow,          // 格号加减或 int64 转换溢出
        PrecisionLoss,         // 格步长超出 2^53、结果超出 float 范围、正确舍入不确证或超出误差预算
        InvalidArgument,       // 其它参数非法（目前为误差预算为负或非有限）
        Count
    };

    /**
     *  @brief 按值携带结果与错误原因
     *  @note  `ok()` 为真时 `value` 有效；为假时 `value` 是默认构造值，不得使用
     */
    template <typename Value>
    struct WorldPointResult
    {
        Value                       value{};
        WorldPointError             error = WorldPointError::None;

        [[nodiscard]] constexpr bool ok() const noexcept { return error == WorldPointError::None; }
    };

    static_assert(sizeof(CellCoord) == 24, "CellCoord 必须是三个 int64，改动会破坏跨模块约定");
    static_assert(std::is_trivially_copyable_v<CellCoord>, "CellCoord 必须可平凡复制");
    static_assert(std::is_trivially_copyable_v<WorldPoint>, "WorldPoint 必须可平凡复制");
    static_assert(std::is_trivially_copyable_v<WorldPose>, "WorldPose 必须可平凡复制");

    /**
     *  @brief 判断格边长是否可用
     *  @param cell_size 格边长（米）
     *  @return 属于二幂范围 `2^-125 .. 2^127`（`L <= FLT_MAX`、`L/2 >= FLT_MIN`）时返回 true
     *  @note 默认世界边长 256 满足本条件；范围检查在转 float 之前完成；本函数不做日志、不抛异常
     */
    [[nodiscard]] ID_PHYSICS_API bool is_supported_cell_size(double cell_size) noexcept;

    /**
     *  @brief 规范化世界点：把局部坐标归一到 `[-L/2, L/2)`，越界余量进格
     *  @param point 待规范化的世界点，局部坐标可以超出合法区间
     *  @param cell_size 格边长（米）
     *  @return 成功时为新格号与规范化局部坐标；失败见 `WorldPointError`
     *  @note 失败不修改 `point`；以 `trunc(value / L)` 分解、精确余数进位，余量转 float 后舍入到右界时再进一格；
     *        局部坐标非有限返回 `NonFinite`
     */
    [[nodiscard]] ID_PHYSICS_API WorldPointResult<WorldPoint> normalize_world_point(
        const WorldPoint& point, double cell_size) noexcept;

    /**
     *  @brief 从局部坐标与显式指定的格号构造世界点
     *  @param cell 该点所属的格号，必须由调用方指定（禁止隐式丢弃 Cell）
     *  @param local 局部坐标；可在区间外，由规范化进位
     *  @param cell_size 格边长（米）
     *  @return 规范化后的世界点，或失败原因
     */
    [[nodiscard]] ID_PHYSICS_API WorldPointResult<WorldPoint> make_world_point(
        const CellCoord& cell, const Math::Geometry3D::Position& local, double cell_size) noexcept;

    /**
     *  @brief 受检差值：`to - from`，单位米，按 double 三元组返回
     *  @param from 起点世界点
     *  @param to 终点世界点
     *  @param cell_size 格边长（米）
     *  @return 成功时为 `double(cellB - cellA) * L + (double(localB) - double(localA))` 的正确舍入值
     *  @note 格差用受检 int64 减法并在整数域拒绝 `|格差| > 2^53`；三项以 TwoSum 精确展开后正确舍入
     *        （二幂处上下间距不等，按尾差方向取该侧间距；恰好中点按 ties-to-even）；尾差越过相邻可表示数、
     *        结果超出 float 范围或舍入无法确证时返回 `PrecisionLoss`；位置含非有限值返回 `NonFinite`；
     *        不构造全局坐标，也不先把绝对世界点转 float 再相减
     */
    [[nodiscard]] ID_PHYSICS_API WorldPointResult<Math::Vec3d> world_delta(
        const WorldPoint& from, const WorldPoint& to, double cell_size) noexcept;

    /**
     *  @brief 受检差值（float 输出）：在 `world_delta` 之后按 `float` 交付并核对误差预算
     *  @param from 起点世界点
     *  @param to 终点世界点
     *  @param cell_size 格边长（米）
     *  @param max_abs_error_m 逐分量绝对误差上界（米），必须非负且有限；允许 0（要求精确且可被 float 表示）
     *  @return 成功时为逐分量 `float` 差值；失败原因同 `world_delta`，预算超出时为 `PrecisionLoss`，
     *          预算为负或非有限时为 `InvalidArgument`
     *  @note 计入的误差 = 前步 double 正确舍入上界（精确值时取 0，否则保守取 `0.5 ulp(double 结果)`）
     *        + 实际缩窄误差 `|double(float(值)) - 值|`；预算不足以覆盖时不确证并拒绝，不给未获证的结果。
     *        正常近场输入（小格差、常规局部量级）在常规预算下可成功
     */
    [[nodiscard]] ID_PHYSICS_API WorldPointResult<Math::Vec3> world_delta_float(
        const WorldPoint& from, const WorldPoint& to, double cell_size, double max_abs_error_m) noexcept;

    /**
     *  @brief 逐对平移：把 double 位移加到一个世界点上并规范化
     *  @param point 被平移的世界点
     *  @param delta 世界系位移（米，double）
     *  @param cell_size 格边长（米）
     *  @return 规范化后的新世界点，或失败原因
     *  @note 位移先拆成整数格与精确小余量，小余量再与原局部相加后折进格号，不构造全局 double 坐标；
     *        可精确表示的小余量不会被巨大的整数位移吞掉。位置或位移含非有限值返回 `NonFinite`
     */
    [[nodiscard]] ID_PHYSICS_API WorldPointResult<WorldPoint> translate_world_point(
        const WorldPoint& point, const Math::Vec3d& delta, double cell_size) noexcept;
} // namespace ID::Physics
