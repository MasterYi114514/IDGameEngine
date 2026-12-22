#include "IDPhysics/World/WorldPoint.hpp"

#include <bit>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <limits>

namespace ID::Physics
{
    namespace
    {
        // 2^53：double 能精确表示全部整数的上界，整数步长在它以内才可无损失地参与二幂尺度换算。
        constexpr std::int64_t kExactIntegerLimit = 9007199254740992;
        constexpr double kExactIntegerLimitD = 9007199254740992.0;
        constexpr double kFloatMax = static_cast<double>(FLT_MAX);
        constexpr double kFloatMinNormal = static_cast<double>(FLT_MIN);

        bool add_i64(std::int64_t value, std::int64_t step, std::int64_t& out) noexcept
        {
            constexpr std::int64_t max = (std::numeric_limits<std::int64_t>::max)();
            constexpr std::int64_t min = (std::numeric_limits<std::int64_t>::min)();
            if (step > 0 && value > max - step)
            {
                return false;
            }
            if (step < 0 && value < min - step)
            {
                return false;
            }
            out = value + step;
            return true;
        }

        bool sub_i64(std::int64_t left, std::int64_t right, std::int64_t& out) noexcept
        {
            constexpr std::int64_t max = (std::numeric_limits<std::int64_t>::max)();
            constexpr std::int64_t min = (std::numeric_limits<std::int64_t>::min)();
            if (right > 0 && left < min + right)
            {
                return false;
            }
            if (right < 0 && left > max + right)
            {
                return false;
            }
            out = left - right;
            return true;
        }

        // 边长校验：支持范围是二幂格长 2^-125 .. 2^127。
        // 在 double 域先核对 float 可表示范围（L <= FLT_MAX、L/2 >= FLT_MIN），避免越界窄化。
        bool resolve_half(double cell_size, double& half) noexcept
        {
            if (!std::isfinite(cell_size) || !(cell_size > 0.0) || !(cell_size <= kFloatMax))
            {
                return false;
            }
            int exponent = 0;
            if (std::frexp(cell_size, &exponent) != 0.5)
            {
                return false;
            }
            const double h = cell_size * 0.5;
            if (!(h >= kFloatMinNormal) || !(h <= kFloatMax))
            {
                return false;
            }
            const float size_f = static_cast<float>(cell_size);
            const float half_f = static_cast<float>(h);
            if (static_cast<double>(size_f) != cell_size || static_cast<double>(half_f) != h)
            {
                return false;
            }
            half = h;
            return true;
        }

        // 精确分解：value == steps * L + residual，residual 与 value 同号且 |residual| < L。
        // L 是二次幂，除以它是精确的指数缩放，trunc 与 steps * L 也不产生舍入，余量为精确余数。
        // |steps| 超过 2^53 时整数步长无法精确表示，返回 PrecisionLoss。
        WorldPointError split_value(double value, double cell_size, std::int64_t& steps, double& residual) noexcept
        {
            if (!std::isfinite(value))
            {
                return WorldPointError::NonFinite;
            }
            const double steps_d = std::trunc(value / cell_size);
            if (!(steps_d >= -kExactIntegerLimitD && steps_d <= kExactIntegerLimitD))
            {
                return WorldPointError::PrecisionLoss;
            }
            const double remainder = value - steps_d * cell_size;
            if (!(std::fabs(remainder) < cell_size))
            {
                return WorldPointError::PrecisionLoss;
            }
            steps = static_cast<std::int64_t>(steps_d);
            residual = remainder;
            return WorldPointError::None;
        }

        // 把单轴值规范化为格号与 [-L/2, L/2) 的 float 局部值。
        // 进位判定基于精确的 double 余量与原值，不在大数上加减 half；失败时不写 cell 与 out_local。
        WorldPointError fold_into(double value, double cell_size, double half,
                                  std::int64_t& cell, float& out_local) noexcept
        {
            std::int64_t steps = 0;
            double residual = 0.0;
            const auto error = split_value(value, cell_size, steps, residual);
            if (error != WorldPointError::None)
            {
                return error;
            }
            if (residual >= half)
            {
                residual -= cell_size;
                steps += 1;
            }
            else if (residual < -half)
            {
                residual += cell_size;
                steps -= 1;
            }
            std::int64_t next_cell = 0;
            if (!add_i64(cell, steps, next_cell))
            {
                return WorldPointError::CellOverflow;
            }
            const float half_f = static_cast<float>(half);
            float local_f = static_cast<float>(residual);
            // 余量转 float 后若舍入到右界，再进一格并把局部值折回左界一侧
            if (local_f >= half_f)
            {
                local_f = static_cast<float>(residual - cell_size);
                if (!add_i64(next_cell, 1, next_cell))
                {
                    return WorldPointError::CellOverflow;
                }
            }
            cell = next_cell;
            out_local = local_f;
            return WorldPointError::None;
        }

        // Knuth 两和：s + e == a + b，e 是精确残差（前提是 s 不溢出，调用方先核对有限性）。
        void two_sum(double a, double b, double& s, double& e) noexcept
        {
            s = a + b;
            const double b_virtual = s - a;
            e = (a - (s - b_virtual)) + (b - b_virtual);
        }

        // 精确展开：若干 double 的无损和，分量按绝对值递增且互不重叠（Shewchuk 语义）。
        // 三个加数最多产生 3 个分量；比较时再并入一个阈值，容量 4 足够。
        struct Expansion
        {
            double      component[4] = { 0.0, 0.0, 0.0, 0.0 };
            std::size_t count        = 0;
        };

        // grow_expansion：用 TwoSum 把 value 精确并入展开，和严格不变，结果仍非重叠递增。
        void grow(Expansion& expansion, double value) noexcept
        {
            double next[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
            std::size_t next_count = 0;
            double carry = value;
            for (std::size_t i = 0; i < expansion.count; ++i)
            {
                double sum = 0.0;
                double error = 0.0;
                two_sum(carry, expansion.component[i], sum, error);
                if (error != 0.0)
                {
                    next[next_count++] = error;
                }
                carry = sum;
            }
            if (carry != 0.0 || next_count == 0)
            {
                next[next_count++] = carry;
            }
            expansion.count = next_count;
            for (std::size_t i = 0; i < next_count; ++i)
            {
                expansion.component[i] = next[i];
            }
        }

        // 非重叠展开的精确符号：最大非零分量决定（低分量的绝对值之和小于它）。
        int sign_of(const Expansion& expansion) noexcept
        {
            for (std::size_t i = expansion.count; i > 0; --i)
            {
                const double value = expansion.component[i - 1];
                if (value != 0.0)
                {
                    return value > 0.0 ? 1 : -1;
                }
            }
            return 0;
        }

        // 精确展开的正确舍入：候选 h 加精确尾差；二幂处上下间距不同，按尾差方向取该侧中点与间距，
        // 中点平局按 ties-to-even；尾差越过相邻可表示数或结果超出 float 范围时不确证，返回 PrecisionLoss。
        WorldPointError round_expansion(const Expansion& expansion, double& out, bool& out_exact) noexcept
        {
            std::size_t last = expansion.count;
            while (last > 0 && expansion.component[last - 1] == 0.0)
            {
                --last;
            }
            if (last == 0)
            {
                out = 0.0;
                out_exact = true;
                return WorldPointError::None;
            }
            const double h = expansion.component[last - 1];
            Expansion tail{};
            for (std::size_t i = 0; i + 2 <= last; ++i)
            {
                tail.component[tail.count++] = expansion.component[i];
            }
            const int tail_sign = sign_of(tail);
            double rounded = h;
            if (tail_sign != 0)
            {
                const double direction = tail_sign > 0 ? std::numeric_limits<double>::infinity()
                                                       : -std::numeric_limits<double>::infinity();
                const double neighbor = std::nextafter(h, direction);
                const double spacing = std::fabs(neighbor - h);
                if (!std::isfinite(spacing) || !(spacing > 0.0))
                {
                    return WorldPointError::PrecisionLoss;
                }
                const double half_spacing = spacing * 0.5;
                Expansion compare = tail;
                grow(compare, -static_cast<double>(tail_sign) * half_spacing);
                const int beyond = sign_of(compare) * tail_sign;
                if (beyond == 0)
                {
                    // |尾差| 恰为中点：ties-to-even，h 的最低有效尾数位为奇数时进位到邻居
                    const auto bits = std::bit_cast<std::uint64_t>(h);
                    if ((bits & 1ULL) != 0ULL)
                    {
                        rounded = neighbor;
                    }
                }
                else if (beyond > 0)
                {
                    Expansion reach = tail;
                    grow(reach, -static_cast<double>(tail_sign) * spacing);
                    if (sign_of(reach) * tail_sign > 0)
                    {
                        return WorldPointError::PrecisionLoss;
                    }
                    rounded = neighbor;
                }
            }
            if (!std::isfinite(rounded) || !(std::fabs(rounded) <= kFloatMax))
            {
                return WorldPointError::PrecisionLoss;
            }
            out = rounded;
            out_exact = (tail_sign == 0);
            return WorldPointError::None;
        }

        // 结果量级处一个 double ulp；结果恰为 0 时返回 0。
        double ulp_of(double value) noexcept
        {
            const double magnitude = std::fabs(value);
            if (!(magnitude > 0.0))
            {
                return 0.0;
            }
            int exponent = 0;
            std::frexp(magnitude, &exponent);
            return std::ldexp(1.0, exponent - 53);
        }

        // 三轴折叠并组装结果；任一步失败都不写 out。
        WorldPointError fold_point(const double values[3], const std::int64_t cells_in[3], double cell_size,
                                   double half, WorldPoint& out) noexcept
        {
            std::int64_t cells[3] = { cells_in[0], cells_in[1], cells_in[2] };
            float folded[3] = { 0.0f, 0.0f, 0.0f };
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const auto error = fold_into(values[axis], cell_size, half, cells[axis], folded[axis]);
                if (error != WorldPointError::None)
                {
                    return error;
                }
            }
            out = WorldPoint{};
            out.cell = CellCoord{cells[0], cells[1], cells[2]};
            out.local.x() = folded[0];
            out.local.y() = folded[1];
            out.local.z() = folded[2];
            return WorldPointError::None;
        }

        // 逐轴精确差：out_exact 为真表示精确值恰可由返回的 double 表示（无舍入损失）。
        WorldPointError delta_axes(const WorldPoint& from, const WorldPoint& to, double cell_size,
                                   double out_delta[3], bool out_exact[3]) noexcept
        {
            double half = 0.0;
            if (!resolve_half(cell_size, half))
            {
                return WorldPointError::UnsupportedCellSize;
            }
            const double from_local[3] = { static_cast<double>(from.local.x()), static_cast<double>(from.local.y()),
                                           static_cast<double>(from.local.z()) };
            const double to_local[3] = { static_cast<double>(to.local.x()), static_cast<double>(to.local.y()),
                                         static_cast<double>(to.local.z()) };
            const std::int64_t from_cell[3] = { from.cell.x, from.cell.y, from.cell.z };
            const std::int64_t to_cell[3] = { to.cell.x, to.cell.y, to.cell.z };
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                if (!std::isfinite(from_local[axis]) || !std::isfinite(to_local[axis]))
                {
                    return WorldPointError::NonFinite;
                }
                std::int64_t steps = 0;
                if (!sub_i64(to_cell[axis], from_cell[axis], steps))
                {
                    return WorldPointError::CellOverflow;
                }
                // 先在整数域限幅：2^53 + 1 这类值转 double 会被舍入回 2^53，不能用浮点比较代替；
                // 也不取 abs(INT64_MIN)（有符号取绝对值溢出）。
                if (steps > kExactIntegerLimit || steps < -kExactIntegerLimit)
                {
                    return WorldPointError::PrecisionLoss;
                }
                const double cell_part = static_cast<double>(steps) * cell_size;   // 二幂精确乘积
                Expansion expansion{};
                grow(expansion, cell_part);
                grow(expansion, to_local[axis]);
                grow(expansion, -from_local[axis]);
                const auto error = round_expansion(expansion, out_delta[axis], out_exact[axis]);
                if (error != WorldPointError::None)
                {
                    return error;
                }
            }
            return WorldPointError::None;
        }
    } // namespace

    bool is_supported_cell_size(double cell_size) noexcept
    {
        double half = 0.0;
        return resolve_half(cell_size, half);
    }

    WorldPointResult<WorldPoint> normalize_world_point(const WorldPoint& point, double cell_size) noexcept
    {
        WorldPointResult<WorldPoint> result{};
        double half = 0.0;
        if (!resolve_half(cell_size, half))
        {
            result.error = WorldPointError::UnsupportedCellSize;
            return result;
        }
        const double values[3] = { static_cast<double>(point.local.x()), static_cast<double>(point.local.y()),
                                   static_cast<double>(point.local.z()) };
        const std::int64_t cells[3] = { point.cell.x, point.cell.y, point.cell.z };
        WorldPoint normalized{};
        const auto error = fold_point(values, cells, cell_size, half, normalized);
        if (error != WorldPointError::None)
        {
            result.error = error;
            return result;
        }
        result.value = normalized;
        return result;
    }

    WorldPointResult<WorldPoint> make_world_point(const CellCoord& cell,
                                                  const Math::Geometry3D::Position& local,
                                                  double cell_size) noexcept
    {
        WorldPoint point{};
        point.cell = cell;
        point.local = local;
        return normalize_world_point(point, cell_size);
    }

    WorldPointResult<Math::Vec3d> world_delta(const WorldPoint& from, const WorldPoint& to, double cell_size) noexcept
    {
        WorldPointResult<Math::Vec3d> result{};
        double delta[3] = { 0.0, 0.0, 0.0 };
        bool exact[3] = { false, false, false };
        const auto error = delta_axes(from, to, cell_size, delta, exact);
        if (error != WorldPointError::None)
        {
            result.error = error;
            return result;
        }
        result.value = Math::Vec3d{delta[0], delta[1], delta[2]};
        return result;
    }

    WorldPointResult<Math::Vec3> world_delta_float(const WorldPoint& from, const WorldPoint& to, double cell_size,
                                                   double max_abs_error_m) noexcept
    {
        WorldPointResult<Math::Vec3> result{};
        if (!std::isfinite(max_abs_error_m) || max_abs_error_m < 0.0)
        {
            result.error = WorldPointError::InvalidArgument;
            return result;
        }
        double delta[3] = { 0.0, 0.0, 0.0 };
        bool exact[3] = { false, false, false };
        const auto error = delta_axes(from, to, cell_size, delta, exact);
        if (error != WorldPointError::None)
        {
            result.error = error;
            return result;
        }
        float narrowed[3] = { 0.0f, 0.0f, 0.0f };
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            const double value = delta[axis];
            const float narrowed_f = static_cast<float>(value);   // |value| <= FLT_MAX，窄化不越界
            // 前步 double 舍入误差按正确舍入上界 0.5 ulp 保守计入；缩窄误差取实际值（精确可算）
            const double prior_error = exact[axis] ? 0.0 : 0.5 * ulp_of(value);
            const double narrowing_error = std::fabs(static_cast<double>(narrowed_f) - value);
            if (!(prior_error + narrowing_error <= max_abs_error_m))
            {
                result.error = WorldPointError::PrecisionLoss;
                return result;
            }
            narrowed[axis] = narrowed_f;
        }
        result.value = Math::Vec3{narrowed[0], narrowed[1], narrowed[2]};
        return result;
    }

    WorldPointResult<WorldPoint> translate_world_point(const WorldPoint& point, const Math::Vec3d& delta,
                                                       double cell_size) noexcept
    {
        WorldPointResult<WorldPoint> result{};
        double half = 0.0;
        if (!resolve_half(cell_size, half))
        {
            result.error = WorldPointError::UnsupportedCellSize;
            return result;
        }
        const double offsets[3] = { static_cast<double>(delta.x()), static_cast<double>(delta.y()),
                                    static_cast<double>(delta.z()) };
        const double locals[3] = { static_cast<double>(point.local.x()), static_cast<double>(point.local.y()),
                                   static_cast<double>(point.local.z()) };
        std::int64_t cells[3] = { point.cell.x, point.cell.y, point.cell.z };
        float folded[3] = { 0.0f, 0.0f, 0.0f };
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            if (!std::isfinite(offsets[axis]) || !std::isfinite(locals[axis]))
            {
                result.error = WorldPointError::NonFinite;
                return result;
            }
            // 位移先拆成整数格与精确小余量：小余量与原局部相加，可精确表示的部分不会被巨大的整数位移吞掉，
            // 也不构造全局坐标。截断朝零分解，负的微小位移不会被 floor/fmod 舍入成 -1 格。
            std::int64_t steps = 0;
            double remainder = 0.0;
            const auto split_error = split_value(offsets[axis], cell_size, steps, remainder);
            if (split_error != WorldPointError::None)
            {
                result.error = split_error;
                return result;
            }
            std::int64_t next_cell = 0;
            if (!add_i64(cells[axis], steps, next_cell))
            {
                result.error = WorldPointError::CellOverflow;
                return result;
            }
            cells[axis] = next_cell;
            const double moved = locals[axis] + remainder;
            const auto fold_error = fold_into(moved, cell_size, half, cells[axis], folded[axis]);
            if (fold_error != WorldPointError::None)
            {
                result.error = fold_error;
                return result;
            }
        }
        WorldPoint translated{};
        translated.cell = CellCoord{cells[0], cells[1], cells[2]};
        translated.local.x() = folded[0];
        translated.local.y() = folded[1];
        translated.local.z() = folded[2];
        result.value = translated;
        return result;
    }
} // namespace ID::Physics
