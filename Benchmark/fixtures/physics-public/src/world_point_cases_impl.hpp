#pragma once

#include "world_point_cases.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

#include "IDPhysics/World/WorldPoint.hpp"

namespace ph = ID::Physics;
namespace math = ID::Math;

/**
 *  WorldPoint（世界坐标值类型，设计 §5.1）功能用例（定义头，随 physics_cases_impl.hpp 同 TU 包含）。
 *  内部辅助以 `wp_` 前缀避开与 physics_cases_impl.hpp 匿名命名空间辅助的重名。
 *
 *  独立预期来源：头文件约定的规范化规则（`[-L/2, L/2)` 半开区间、右界舍入二次进位、逐轴计入格号）、
 *  格长白名单（有限正二次幂且 L / L/2 可由 float 精确表示）、`world_delta` 的受检公式
 *  `double(cellB - cellA)·L + (double(localB) - double(localA))`，以及用整数/二进分数写死的期望值；
 *  不调用被测实现反推阈值、不使用实现细节常量（2^53 等边界按语言/头文件数值直接写出）。
 *  全部为功能断言（含非法输入与极值），不构造崩溃/异常攻击。
 */

namespace
{
    constexpr double kCell = 256.0;   // 头文件声明的默认世界格边长

    struct Sink
    {
        PhysicsPublic::CheckSink* target;

        void check(bool ok, const char* name, const std::string& detail) const
        {
            PhysicsPublic::report_check(*target, ok, name, detail.c_str());
        }
    };

    std::string wp_fmt_sci(double value)
    {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.3e", value);
        return std::string{ buffer };
    }

    ph::WorldPoint make_point(std::int64_t x, std::int64_t y, std::int64_t z, float lx, float ly, float lz)
    {
        ph::WorldPoint point{};
        point.cell = ph::CellCoord{ x, y, z };
        point.local = math::Geometry3D::Position{ lx, ly, lz };
        return point;
    }

    bool same_point(const ph::WorldPoint& a, const ph::WorldPoint& b) noexcept
    {
        return a.cell.x == b.cell.x && a.cell.y == b.cell.y && a.cell.z == b.cell.z
            && a.local.x() == b.local.x() && a.local.y() == b.local.y() && a.local.z() == b.local.z();
    }

    bool is_default_point(const ph::WorldPoint& p) noexcept
    {
        return p.cell.x == 0 && p.cell.y == 0 && p.cell.z == 0
            && p.local.x() == 0.0f && p.local.y() == 0.0f && p.local.z() == 0.0f;
    }

    bool is_default_vec(const math::Vec3d& v) noexcept
    {
        return v.x() == 0.0 && v.y() == 0.0 && v.z() == 0.0;
    }

    std::string describe(const ph::WorldPointResult<ph::WorldPoint>& r)
    {
        return std::string{ "ok=" } + (r.ok() ? "1" : "0")
            + " error=" + std::to_string(static_cast<int>(r.error))
            + " cell=(" + std::to_string(r.value.cell.x) + "," + std::to_string(r.value.cell.y) + ","
            + std::to_string(r.value.cell.z) + ")"
            + " local=(" + wp_fmt_sci(static_cast<double>(r.value.local.x())) + ","
            + wp_fmt_sci(static_cast<double>(r.value.local.y())) + ","
            + wp_fmt_sci(static_cast<double>(r.value.local.z())) + ")";
    }

    std::string describe(const ph::WorldPointResult<math::Vec3d>& r)
    {
        return std::string{ "ok=" } + (r.ok() ? "1" : "0")
            + " error=" + std::to_string(static_cast<int>(r.error))
            + " delta=(" + wp_fmt_sci(r.value.x()) + "," + wp_fmt_sci(r.value.y()) + "," + wp_fmt_sci(r.value.z()) + ")";
    }

    bool failed_with(const ph::WorldPointResult<ph::WorldPoint>& r, ph::WorldPointError expected)
    {
        return !r.ok() && r.error == expected && is_default_point(r.value);
    }

    bool failed_with(const ph::WorldPointResult<math::Vec3d>& r, ph::WorldPointError expected)
    {
        return !r.ok() && r.error == expected && is_default_vec(r.value);
    }

    bool failed_with_float(const ph::WorldPointResult<math::Vec3>& r, ph::WorldPointError expected)
    {
        return !r.ok() && r.error == expected && r.value.x() == 0.0f && r.value.y() == 0.0f && r.value.z() == 0.0f;
    }

    std::string describe(const ph::WorldPointResult<math::Vec3>& r)
    {
        return std::string{ "ok=" } + (r.ok() ? "1" : "0")
            + " error=" + std::to_string(static_cast<int>(r.error))
            + " delta=(" + wp_fmt_sci(static_cast<double>(r.value.x())) + ","
            + wp_fmt_sci(static_cast<double>(r.value.y())) + ","
            + wp_fmt_sci(static_cast<double>(r.value.z())) + ")";
    }
} // namespace

namespace PhysicsPublic
{
    void run_world_point_cases(CheckSink& sink)
    {
        const Sink out{ &sink };
        const std::int64_t int64_max = (std::numeric_limits<std::int64_t>::max)();
        const std::int64_t int64_min = (std::numeric_limits<std::int64_t>::min)();
        const float nan_f = std::numeric_limits<float>::quiet_NaN();
        const float inf_f = std::numeric_limits<float>::infinity();

        // ---- 1. 格长合法性：有限正二次幂，且 L 与 L/2 可由 float 精确表示 ----
        {
            const double valid_sizes[] = { 256.0, 1.0, 0.5, 0.25, 2.0, 4096.0, 1048576.0, std::ldexp(1.0, 100) };
            for (std::size_t i = 0; i < sizeof(valid_sizes) / sizeof(valid_sizes[0]); ++i)
            {
                const std::string name = "wp.cell_size.valid_" + std::to_string(i);
                out.check(ph::is_supported_cell_size(valid_sizes[i]), name.c_str(),
                          "L=" + wp_fmt_sci(valid_sizes[i]) + " 应受支持");
            }
            const double invalid_sizes[] = {
                0.0, -256.0, -0.5,
                std::numeric_limits<double>::quiet_NaN(),
                std::numeric_limits<double>::infinity(),
                -std::numeric_limits<double>::infinity(),
                3.0, 1.5, 100.0, 0.3,
                std::nextafter(256.0, 0.0),   // 贴近但非二次幂
                std::ldexp(1.0, 128)          // L 超出 float 有限范围
            };
            for (std::size_t i = 0; i < sizeof(invalid_sizes) / sizeof(invalid_sizes[0]); ++i)
            {
                const std::string name = "wp.cell_size.invalid_" + std::to_string(i);
                out.check(!ph::is_supported_cell_size(invalid_sizes[i]), name.c_str(),
                          "L=" + wp_fmt_sci(invalid_sizes[i]) + " 应被拒绝");
            }
            const ph::WorldPoint any = make_point(1, 2, 3, 0.5f, 0.5f, 0.5f);
            out.check(failed_with(ph::normalize_world_point(any, 3.0), ph::WorldPointError::UnsupportedCellSize),
                      "wp.cell_size.normalize_unsupported", describe(ph::normalize_world_point(any, 3.0)));
            out.check(failed_with(ph::translate_world_point(any, math::Vec3d{ 1.0, 0.0, 0.0 }, 0.0),
                                  ph::WorldPointError::UnsupportedCellSize),
                      "wp.cell_size.translate_unsupported", "L=0 被拒绝");
            out.check(failed_with(ph::world_delta(any, any, -1.0), ph::WorldPointError::UnsupportedCellSize),
                      "wp.cell_size.delta_unsupported", "L=-1 被拒绝");
        }

        // ---- 2. 规范化：区间语义 [-L/2, L/2)、边界与单精度舍入、负格多格、幂等 ----
        {
            const ph::WorldPoint interior = make_point(7, -8, 9, -127.5f, 0.0f, 127.0f);
            const auto r_interior = ph::normalize_world_point(interior, kCell);
            out.check(r_interior.ok() && same_point(r_interior.value, interior), "wp.normalize.interior_unchanged",
                      describe(r_interior));

            const ph::WorldPoint lower = make_point(7, 0, 0, -128.0f, 0.0f, 0.0f);
            const auto r_lower = ph::normalize_world_point(lower, kCell);
            out.check(r_lower.ok() && same_point(r_lower.value, lower), "wp.normalize.left_bound_inclusive",
                      describe(r_lower));

            const ph::WorldPoint upper = make_point(7, 0, 0, 128.0f, 0.0f, 0.0f);
            const auto r_upper = ph::normalize_world_point(upper, kCell);
            const ph::WorldPoint upper_expected = make_point(8, 0, 0, -128.0f, 0.0f, 0.0f);
            out.check(r_upper.ok() && same_point(r_upper.value, upper_expected), "wp.normalize.right_bound_carries",
                      describe(r_upper));

            const float below_right = std::nextafter(128.0f, 0.0f);
            const ph::WorldPoint just_below = make_point(3, 0, 0, below_right, 0.0f, 0.0f);
            const auto r_below = ph::normalize_world_point(just_below, kCell);
            out.check(r_below.ok() && r_below.value.cell.x == 3 && r_below.value.local.x() == below_right,
                      "wp.normalize.nextafter_below_right_stays", describe(r_below));

            const float above_right = std::nextafter(128.0f, 256.0f);   // 128 + 2^-16
            const ph::WorldPoint just_above = make_point(3, 0, 0, above_right, 0.0f, 0.0f);
            const ph::WorldPoint above_expected = make_point(4, 0, 0, -128.0f + std::ldexp(1.0f, -16), 0.0f, 0.0f);
            const auto r_above = ph::normalize_world_point(just_above, kCell);
            out.check(r_above.ok() && same_point(r_above.value, above_expected), "wp.normalize.nextafter_above_right_carries",
                      describe(r_above));

            const float below_left = std::nextafter(-128.0f, -256.0f);   // -128 - 2^-16
            const ph::WorldPoint just_left = make_point(0, 0, 0, below_left, 0.0f, 0.0f);
            const ph::WorldPoint left_expected = make_point(-1, 0, 0, 128.0f - std::ldexp(1.0f, -16), 0.0f, 0.0f);
            const auto r_left = ph::normalize_world_point(just_left, kCell);
            out.check(r_left.ok() && same_point(r_left.value, left_expected), "wp.normalize.nextafter_below_left_carries",
                      describe(r_left));

            const ph::WorldPoint multi = make_point(0, 0, 0, -300.0f, 600.0f, 1000.0f);
            const ph::WorldPoint multi_expected = make_point(-1, 2, 4, -44.0f, 88.0f, -24.0f);
            const auto r_multi = ph::normalize_world_point(multi, kCell);
            out.check(r_multi.ok() && same_point(r_multi.value, multi_expected), "wp.normalize.multi_cell_axes", describe(r_multi));

            const ph::WorldPoint cross = make_point(0, 0, 0, 100.0f, 128.0f, -200.0f);
            const ph::WorldPoint cross_expected = make_point(0, 1, -1, 100.0f, -128.0f, 56.0f);
            const auto r_cross = ph::normalize_world_point(cross, kCell);
            out.check(r_cross.ok() && same_point(r_cross.value, cross_expected), "wp.normalize.cross_axis_carries",
                      describe(r_cross));

            const ph::WorldPoint negative_ok = make_point(-5, 0, 0, -128.0f, 0.0f, 0.0f);
            const auto r_negative_ok = ph::normalize_world_point(negative_ok, kCell);
            out.check(r_negative_ok.ok() && same_point(r_negative_ok.value, negative_ok), "wp.normalize.negative_cell_left_bound",
                      describe(r_negative_ok));
            const ph::WorldPoint negative_carry = make_point(-5, 0, 0, 128.0f, 0.0f, 0.0f);
            const ph::WorldPoint negative_expected = make_point(-4, 0, 0, -128.0f, 0.0f, 0.0f);
            const auto r_negative_carry = ph::normalize_world_point(negative_carry, kCell);
            out.check(r_negative_carry.ok() && same_point(r_negative_carry.value, negative_expected),
                      "wp.normalize.negative_cell_carries_to_zero", describe(r_negative_carry));
            const ph::WorldPoint negative_small = make_point(0, 0, 0, -129.0f, 0.0f, 0.0f);
            const ph::WorldPoint negative_small_expected = make_point(-1, 0, 0, 127.0f, 0.0f, 0.0f);
            const auto r_negative_small = ph::normalize_world_point(negative_small, kCell);
            out.check(r_negative_small.ok() && same_point(r_negative_small.value, negative_small_expected),
                      "wp.normalize.just_below_left_carries_negative", describe(r_negative_small));

            // 幂等：规范化结果再次规范化必须逐值不变
            const ph::WorldPoint idem_inputs[] = {
                multi, cross, upper, just_left, make_point(9, -9, 9, 127.999f, -127.999f, 0.0f)
            };
            bool idempotent = true;
            for (const ph::WorldPoint& sample : idem_inputs)
            {
                const auto first = ph::normalize_world_point(sample, kCell);
                if (!first.ok())
                {
                    idempotent = false;
                    continue;
                }
                const auto second = ph::normalize_world_point(first.value, kCell);
                idempotent = idempotent && second.ok() && same_point(first.value, second.value);
            }
            out.check(idempotent, "wp.normalize.idempotent", "两次规范化逐值一致（含进位输入）");

            const auto made = ph::make_world_point(ph::CellCoord{ 2, 0, 0 }, math::Geometry3D::Position{ 500.0f, 0.0f, 0.0f }, kCell);
            const ph::WorldPoint made_expected = make_point(4, 0, 0, -12.0f, 0.0f, 0.0f);
            out.check(made.ok() && same_point(made.value, made_expected), "wp.make.carry_from_explicit_cell",
                      "cell=2 局部 500 → 2·256+500=1012=4·256-12 → 格号 4、局部 -12；" + describe(made));
            const auto made_bad = ph::make_world_point(ph::CellCoord{ 0, 0, 0 }, math::Geometry3D::Position{}, 3.0);
            out.check(failed_with(made_bad, ph::WorldPointError::UnsupportedCellSize), "wp.make.unsupported_size",
                      describe(made_bad));
        }

        // ---- 3. 单精度舍入到右界后的二次进位（double 位移路径） ----
        {
            const ph::WorldPoint origin = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint carried = make_point(1, 0, 0, -128.0f, 0.0f, 0.0f);

            const auto double_round = ph::translate_world_point(
                origin, math::Vec3d{ std::nextafter(128.0, 0.0), 0.0, 0.0 }, kCell);
            out.check(double_round.ok() && same_point(double_round.value, carried),
                      "wp.translate.double_round_carry_right", describe(double_round));

            const auto exact_half = ph::translate_world_point(origin, math::Vec3d{ 128.0, 0.0, 0.0 }, kCell);
            out.check(exact_half.ok() && same_point(exact_half.value, carried),
                      "wp.translate.exact_right_carries", describe(exact_half));

            const auto just_over = ph::translate_world_point(
                origin, math::Vec3d{ std::nextafter(128.0, 1024.0), 0.0, 0.0 }, kCell);
            out.check(just_over.ok() && same_point(just_over.value, carried),
                      "wp.translate.just_over_right_rounds_to_left_bound", describe(just_over));

            const ph::WorldPoint half_local = make_point(0, 0, 0, 0.5f, 0.0f, 0.0f);
            const ph::WorldPoint half_expected = make_point(1, 0, 0, -127.5f, 0.0f, 0.0f);
            const auto half_move = ph::translate_world_point(
                half_local, math::Vec3d{ std::nextafter(128.0, 0.0), 0.0, 0.0 }, kCell);
            out.check(half_move.ok() && same_point(half_move.value, half_expected),
                      "wp.translate.fractional_local_exact", describe(half_move));

            const ph::WorldPoint negative_move = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint negative_expected = make_point(0, 0, -4, -0.5f, 2.5f, 24.0f);
            const auto r_neg = ph::translate_world_point(negative_move, math::Vec3d{ -0.5, 2.5, -1000.0 }, kCell);
            out.check(r_neg.ok() && same_point(r_neg.value, negative_expected), "wp.translate.negative_multi_axis",
                      describe(r_neg));
        }

        // ---- 4. 10^9 格整体平移与局部差不变性 ----
        {
            const ph::WorldPoint a = make_point(1000000000, -1000000000, 5, 1.0f, 0.25f, -0.5f);
            const ph::WorldPoint b = make_point(1000000001, -1000000000, 5, -127.0f, 0.25f, -0.5f);
            const auto delta_before = ph::world_delta(a, b, kCell);
            const bool delta_ok = delta_before.ok() && delta_before.value.x() == 128.0
                && delta_before.value.y() == 0.0 && delta_before.value.z() == 0.0;
            out.check(delta_ok, "wp.delta.adjacent_big_cell_small_margin", describe(delta_before));

            const math::Vec3d shift{ 256000000000.0, -256000000000.0, 0.0 };   // ±10^9 格
            const auto moved_a = ph::translate_world_point(a, shift, kCell);
            const auto moved_b = ph::translate_world_point(b, shift, kCell);
            const ph::WorldPoint expected_a = make_point(2000000000, -2000000000, 5, 1.0f, 0.25f, -0.5f);
            const ph::WorldPoint expected_b = make_point(2000000001, -2000000000, 5, -127.0f, 0.25f, -0.5f);
            out.check(moved_a.ok() && same_point(moved_a.value, expected_a)
                      && moved_b.ok() && same_point(moved_b.value, expected_b),
                      "wp.translate.shift_1e9_cells_keeps_local", describe(moved_a));
            const auto delta_after = ph::world_delta(moved_a.value, moved_b.value, kCell);
            out.check(delta_after.ok() && delta_after.value.x() == 128.0 && delta_after.value.y() == 0.0
                      && delta_after.value.z() == 0.0,
                      "wp.delta.invariant_after_1e9_shift", describe(delta_after));

            const ph::WorldPoint same_cell_a = make_point(1000000000, 7, -9, 100.0f, 0.0f, 0.0f);
            const ph::WorldPoint same_cell_b = make_point(1000000000, 7, -9, 101.25f, 0.0f, 0.0f);
            const auto same_delta = ph::world_delta(same_cell_a, same_cell_b, kCell);
            out.check(same_delta.ok() && same_delta.value.x() == 1.25 && same_delta.value.y() == 0.0
                      && same_delta.value.z() == 0.0,
                      "wp.delta.same_big_cell_margin", describe(same_delta));

            const ph::WorldPoint adjacent_left = make_point(1000000000, 0, 0, 127.0f, 0.0f, 0.0f);
            const ph::WorldPoint adjacent_right = make_point(1000000001, 0, 0, -127.0f, 0.0f, 0.0f);
            const auto adjacent_small = ph::world_delta(adjacent_left, adjacent_right, kCell);
            out.check(adjacent_small.ok() && adjacent_small.value.x() == 2.0 && adjacent_small.value.y() == 0.0
                      && adjacent_small.value.z() == 0.0,
                      "wp.delta.adjacent_cells_small_margin", describe(adjacent_small));
        }

        // ---- 5. 超大整格位移与小局部值：保持局部值，或显式 PrecisionLoss ----
        {
            const ph::WorldPoint start = make_point(0, 0, 0, 1.0f, 0.25f, -0.5f);
            // 2^48 m = 2^40 格：可精确保持 1.0、0.25 等二进分数局部值
            const auto preserved = ph::translate_world_point(start, math::Vec3d{ std::ldexp(1.0, 48), 0.0, 0.0 }, kCell);
            const ph::WorldPoint preserved_expected = make_point(std::int64_t{ 1 } << 40, 0, 0, 1.0f, 0.25f, -0.5f);
            out.check(preserved.ok() && same_point(preserved.value, preserved_expected),
                      "wp.translate.big_cells_preserve_dyadic_local", describe(preserved));
            const auto preserved_delta = ph::world_delta(start, preserved.value, kCell);
            out.check(preserved_delta.ok() && preserved_delta.value.x() == std::ldexp(1.0, 48)
                      && preserved_delta.value.y() == 0.0 && preserved_delta.value.z() == 0.0,
                      "wp.delta.big_cells_exact_back", describe(preserved_delta));

            // 2^55 m = 2^47 格：double 已无法同时表示 2^55 与 1（ulp=8），不得悄悄把局部归零
            const ph::WorldPoint one = make_point(0, 0, 0, 1.0f, 0.25f, -0.5f);
            const ph::WorldPoint one_expected = make_point(std::int64_t{ 1 } << 47, 0, 0, 1.0f, 0.25f, -0.5f);
            const auto one_move = ph::translate_world_point(one, math::Vec3d{ std::ldexp(1.0, 55), 0.0, 0.0 }, kCell);
            const bool one_preserved = one_move.ok() && same_point(one_move.value, one_expected);
            const bool one_refused = failed_with(one_move, ph::WorldPointError::PrecisionLoss);
            out.check(one_preserved || one_refused, "wp.translate.2pow55_keeps_local_or_precision_loss",
                      "局部 x=1 经 2^55 m（2^47 格）位移应保持 1 或返回 PrecisionLoss；不接受成功但局部归零；"
                      + describe(one_move));

            const ph::WorldPoint quarter = make_point(0, 0, 0, 0.25f, 0.0f, 0.0f);
            const ph::WorldPoint quarter_expected = make_point(std::int64_t{ 1 } << 47, 0, 0, 0.25f, 0.0f, 0.0f);
            const auto quarter_move = ph::translate_world_point(quarter, math::Vec3d{ std::ldexp(1.0, 55), 0.0, 0.0 }, kCell);
            const bool quarter_preserved = quarter_move.ok() && same_point(quarter_move.value, quarter_expected);
            const bool quarter_refused = failed_with(quarter_move, ph::WorldPointError::PrecisionLoss);
            out.check(quarter_preserved || quarter_refused, "wp.translate.2pow55_quarter_or_precision_loss",
                      "局部 x=0.25 的同类判定；" + describe(quarter_move));
        }

        // ---- 5b. ±2^61 量级：±2^60 m（±2^52 格）整格必须正确，±(2^53+1) 格必须拒绝 ----
        {
            const ph::WorldPoint origin = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint plus_expected = make_point(std::int64_t{ 1 } << 52, 0, 0, 0.0f, 0.0f, 0.0f);
            const auto plus = ph::translate_world_point(origin, math::Vec3d{ std::ldexp(1.0, 60), 0.0, 0.0 }, kCell);
            out.check(plus.ok() && plus.error == ph::WorldPointError::None && same_point(plus.value, plus_expected),
                      "wp.bigshift.plus_2pow60_exact_cells", describe(plus));
            const ph::WorldPoint minus_expected = make_point(-(std::int64_t{ 1 } << 52), 0, 0, 0.0f, 0.0f, 0.0f);
            const auto minus = ph::translate_world_point(origin, math::Vec3d{ -std::ldexp(1.0, 60), 0.0, 0.0 }, kCell);
            out.check(minus.ok() && minus.error == ph::WorldPointError::None && same_point(minus.value, minus_expected),
                      "wp.bigshift.minus_2pow60_exact_cells", describe(minus));

            const ph::WorldPoint over_neg = make_point(-((std::int64_t{ 1 } << 53) + 1), 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with(ph::world_delta(origin, over_neg, kCell), ph::WorldPointError::PrecisionLoss),
                      "wp.bigshift.delta_minus_2pow53_plus_one_rejected", "−(2^53+1) 格 → PrecisionLoss");
            const ph::WorldPoint over_pos = make_point((std::int64_t{ 1 } << 53) + 1, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with(ph::world_delta(origin, over_pos, kCell), ph::WorldPointError::PrecisionLoss),
                      "wp.bigshift.delta_plus_2pow53_plus_one_rejected", "+(2^53+1) 格 → PrecisionLoss");

            const auto over_translate = ph::translate_world_point(
                origin, math::Vec3d{ -(std::ldexp(1.0, 61) + 512.0), 0.0, 0.0 }, kCell);
            out.check(failed_with(over_translate, ph::WorldPointError::PrecisionLoss),
                      "wp.bigshift.translate_minus_2pow53_plus_two_cells_rejected",
                      "−(2^61+512) m = −(2^53+2) 格 → PrecisionLoss；" + describe(over_translate));
        }

        // ---- 6. 超远差的消失小量：可表示时精确，不可表示时不得伪装保留 ----
        {
            const ph::WorldPoint origin = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint exact_far = make_point(std::int64_t{ 1 } << 40, 0, 0, 1.0f, 0.0f, 0.0f);
            const auto exact_delta = ph::world_delta(origin, exact_far, kCell);
            const double exact_expected = std::ldexp(1.0, 48) + 1.0;   // 2^48 + 1 可精确表示
            out.check(exact_delta.ok() && exact_delta.value.x() == exact_expected
                      && exact_delta.value.y() == 0.0 && exact_delta.value.z() == 0.0,
                      "wp.delta.low_bit_preserved_when_representable", describe(exact_delta));

            const ph::WorldPoint vanished_far = make_point(std::int64_t{ 1 } << 50, 0, 0, 1.0f, 0.0f, 0.0f);
            const auto vanished = ph::world_delta(origin, vanished_far, kCell);   // 2^58 + 1 不可表示
            const bool honest_rounding = vanished.ok() && vanished.value.x() == std::ldexp(1.0, 58)
                && vanished.value.y() == 0.0 && vanished.value.z() == 0.0
                && (vanished.value.x() + 1.0 == vanished.value.x());
            const bool refused = failed_with(vanished, ph::WorldPointError::PrecisionLoss);
            out.check(honest_rounding || refused, "wp.delta.vanishing_small_term_not_faked",
                      "2^58+1 不可由 double 表示：只接受如实舍入到 2^58（小量确不可表示）或 PrecisionLoss；"
                      + describe(vanished));
        }

        // ---- 7. int64 极端格号、受检加减与跨轴失败 ----
        {
            const ph::WorldPoint max_carry = make_point(int64_max, 0, 0, 128.0f, 0.0f, 0.0f);
            out.check(failed_with(ph::normalize_world_point(max_carry, kCell), ph::WorldPointError::CellOverflow),
                      "wp.extreme.int64_max_normalize_overflow", "INT64_MAX 再进一格 → CellOverflow");

            const ph::WorldPoint min_borrow = make_point(0, 0, int64_min, 0.0f, 0.0f, -129.0f);
            out.check(failed_with(ph::normalize_world_point(min_borrow, kCell), ph::WorldPointError::CellOverflow),
                      "wp.extreme.int64_min_normalize_overflow", "INT64_MIN 再退一格 → CellOverflow");

            const ph::WorldPoint max_left = make_point(int64_max, 0, 0, -128.0f, 0.0f, 0.0f);
            out.check(ph::normalize_world_point(max_left, kCell).ok()
                      && same_point(ph::normalize_world_point(max_left, kCell).value, max_left),
                      "wp.extreme.int64_max_left_bound_stays", "INT64_MAX 格内 -128 不需进位");

            // 跨轴失败：x 轴可进位但 y 轴溢出 → 整体失败且返回默认值（无部分写入）
            const ph::WorldPoint cross_fail = make_point(5, int64_max, 7, 200.0f, 128.0f, 10.0f);
            const auto r_cross_fail = ph::normalize_world_point(cross_fail, kCell);
            out.check(failed_with(r_cross_fail, ph::WorldPointError::CellOverflow),
                      "wp.extreme.cross_axis_overflow_default_value", describe(r_cross_fail));

            const ph::WorldPoint translate_up = make_point(int64_max, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with(ph::translate_world_point(translate_up, math::Vec3d{ 256.0, 0.0, 0.0 }, kCell),
                                  ph::WorldPointError::CellOverflow),
                      "wp.extreme.translate_int64_max_overflow", "INT64_MAX + 1 格 → CellOverflow");
            const ph::WorldPoint translate_down = make_point(int64_min, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with(ph::translate_world_point(translate_down, math::Vec3d{ -256.0, 0.0, 0.0 }, kCell),
                                  ph::WorldPointError::CellOverflow),
                      "wp.extreme.translate_int64_min_overflow", "INT64_MIN - 1 格 → CellOverflow");
            const auto down_one = ph::translate_world_point(translate_up, math::Vec3d{ -256.0, 0.0, 0.0 }, kCell);
            const ph::WorldPoint down_one_expected = make_point(int64_max - 1, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(down_one.ok() && same_point(down_one.value, down_one_expected),
                      "wp.extreme.translate_int64_max_minus_one_cell", describe(down_one));

            const ph::WorldPoint min_point = make_point(int64_min, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint max_point = make_point(int64_max, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with(ph::world_delta(min_point, max_point, kCell), ph::WorldPointError::CellOverflow),
                      "wp.extreme.delta_int64_span_overflow", "INT64_MIN→INT64_MAX 格差溢出 → CellOverflow");

            const ph::WorldPoint below_max = make_point(int64_max - 1, 0, 0, 0.0f, 0.0f, 0.0f);
            const auto adjacent = ph::world_delta(below_max, max_point, kCell);
            out.check(adjacent.ok() && adjacent.value.x() == 256.0 && adjacent.value.y() == 0.0
                      && adjacent.value.z() == 0.0,
                      "wp.extreme.delta_adjacent_int64_max", describe(adjacent));

            const ph::WorldPoint zero_point = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint exact_limit = make_point(std::int64_t{ 1 } << 53, 0, 0, 0.0f, 0.0f, 0.0f);
            const auto limit_delta = ph::world_delta(zero_point, exact_limit, kCell);
            out.check(limit_delta.ok() && limit_delta.value.x() == std::ldexp(1.0, 61) && limit_delta.value.y() == 0.0
                      && limit_delta.value.z() == 0.0,
                      "wp.exact.steps_2pow53_allowed", describe(limit_delta));

            const ph::WorldPoint over_limit = make_point((std::int64_t{ 1 } << 53) + 1, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with(ph::world_delta(zero_point, over_limit, kCell), ph::WorldPointError::PrecisionLoss),
                      "wp.exact.steps_2pow53_plus_one_rejected", "格差超 2^53 → PrecisionLoss");

            const double huge_cell = std::ldexp(1.0, 100);
            out.check(ph::is_supported_cell_size(huge_cell), "wp.exact.huge_cell_size_supported", "L=2^100 为合法二次幂");
            out.check(failed_with(ph::world_delta(zero_point, exact_limit, huge_cell), ph::WorldPointError::PrecisionLoss),
                      "wp.extreme.delta_exceeds_float_range", "2^53·2^100 超 float 范围 → PrecisionLoss");
        }

        // ---- 8. NaN/Inf 失败、失败返回默认值、不改输入 ----
        {
            const ph::WorldPoint nan_point = make_point(0, 0, 0, nan_f, 0.0f, 0.0f);
            const auto r_nan = ph::normalize_world_point(nan_point, kCell);
            out.check(failed_with(r_nan, ph::WorldPointError::NonFinite), "wp.nonfinite.normalize_local_nan",
                      describe(r_nan));
            const ph::WorldPoint inf_point = make_point(0, 0, 0, 0.0f, inf_f, 0.0f);
            const auto r_inf = ph::normalize_world_point(inf_point, kCell);
            out.check(failed_with(r_inf, ph::WorldPointError::NonFinite), "wp.nonfinite.normalize_local_inf", describe(r_inf));

            const ph::WorldPoint base = make_point(1, 2, 3, 0.5f, -0.5f, 1.5f);
            const auto r_delta_nan = ph::translate_world_point(
                base, math::Vec3d{ std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0 }, kCell);
            out.check(failed_with(r_delta_nan, ph::WorldPointError::NonFinite), "wp.nonfinite.translate_delta_nan",
                      describe(r_delta_nan));
            const auto r_delta_inf = ph::translate_world_point(
                base, math::Vec3d{ 0.0, 0.0, -std::numeric_limits<double>::infinity() }, kCell);
            out.check(failed_with(r_delta_inf, ph::WorldPointError::NonFinite), "wp.nonfinite.translate_delta_inf",
                      describe(r_delta_inf));

            // 头文件枚举注释：输入含 NaN/inf 属 NonFinite；translate 的局部 NaN 与 world_delta 的局部 NaN 严格按 NonFinite 判定
            const auto r_translate_nan_local = ph::translate_world_point(nan_point, math::Vec3d{ 1.0, 0.0, 0.0 }, kCell);
            out.check(failed_with(r_translate_nan_local, ph::WorldPointError::NonFinite),
                      "wp.nonfinite.translate_local_nan", describe(r_translate_nan_local));

            const auto r_delta_nan_local = ph::world_delta(nan_point, base, kCell);
            out.check(failed_with(r_delta_nan_local, ph::WorldPointError::NonFinite),
                      "wp.nonfinite.delta_local_nan", describe(r_delta_nan_local));

            // 失败不改输入、可重复且无隐藏状态
            const ph::WorldPoint overflow_point = make_point(int64_max, 0, 0, 128.0f, 0.0f, 0.0f);
            const ph::WorldPoint snapshot = overflow_point;
            const auto first_fail = ph::normalize_world_point(overflow_point, kCell);
            const auto second_fail = ph::normalize_world_point(overflow_point, kCell);
            const bool stable = failed_with(first_fail, ph::WorldPointError::CellOverflow)
                && failed_with(second_fail, ph::WorldPointError::CellOverflow)
                && same_point(overflow_point, snapshot);
            out.check(stable, "wp.failure.input_unchanged_and_repeatable",
                      "失败返回默认值、错误码稳定、输入逐值不变；随后合法调用仍可成功："
                      + std::to_string(ph::normalize_world_point(base, kCell).ok() ? 1 : 0));
        }

        // ---- 9. 固定整数 tick 与可精确分数参考 ----
        {
            const ph::WorldPoint tick_start = make_point(0, 0, 0, 0.25f, 0.5f, -0.25f);
            ph::WorldPoint current = tick_start;
            bool ticks_ok = true;
            for (int tick = 0; tick < 1000; ++tick)
            {
                const auto moved = ph::translate_world_point(current, math::Vec3d{ 256.0, 0.0, 0.0 }, kCell);
                if (!moved.ok() || moved.value.cell.x != tick + 1 || moved.value.cell.y != 0 || moved.value.cell.z != 0
                    || moved.value.local.x() != 0.25f || moved.value.local.y() != 0.5f || moved.value.local.z() != -0.25f)
                {
                    ticks_ok = false;
                    break;
                }
                current = moved.value;
            }
            out.check(ticks_ok, "wp.ticks.each_step_exact", "1000 次 +1 格 tick：格号逐次 +1、局部值逐位不变");
            const auto single = ph::translate_world_point(tick_start, math::Vec3d{ 256000.0, 0.0, 0.0 }, kCell);
            const ph::WorldPoint single_expected = make_point(1000, 0, 0, 0.25f, 0.5f, -0.25f);
            out.check(single.ok() && same_point(single.value, single_expected) && same_point(single.value, current),
                      "wp.ticks.single_move_equals_tick_loop", describe(single));
            const auto tick_delta = ph::world_delta(tick_start, current, kCell);
            out.check(tick_delta.ok() && tick_delta.value.x() == 256000.0 && tick_delta.value.y() == 0.0
                      && tick_delta.value.z() == 0.0,
                      "wp.ticks.delta_exact", describe(tick_delta));

            // 可精确分数参考：期望值由整数格与二进分数直接给出，不由被测实现反推
            // 1000.125 = 4·256 − 23.875（shifted=1128.125 → steps=4、remainder=104.125 → local=−23.875）
            const ph::WorldPoint dyadic_pos = make_point(0, 0, 0, 1000.125f, 0.0f, 0.0f);
            const ph::WorldPoint dyadic_pos_expected = make_point(4, 0, 0, -23.875f, 0.0f, 0.0f);
            const auto r_dyadic_pos = ph::normalize_world_point(dyadic_pos, kCell);
            out.check(r_dyadic_pos.ok() && same_point(r_dyadic_pos.value, dyadic_pos_expected),
                      "wp.fraction.positive_dyadic_oracle", describe(r_dyadic_pos));
            const ph::WorldPoint dyadic_neg = make_point(0, 0, 0, -1000.125f, 0.0f, 0.0f);  // -4·256 + 23.875
            const ph::WorldPoint dyadic_neg_expected = make_point(-4, 0, 0, 23.875f, 0.0f, 0.0f);
            const auto r_dyadic_neg = ph::normalize_world_point(dyadic_neg, kCell);
            out.check(r_dyadic_neg.ok() && same_point(r_dyadic_neg.value, dyadic_neg_expected),
                      "wp.fraction.negative_dyadic_oracle", describe(r_dyadic_neg));

            // 小格长 0.5 的可精确分数
            const ph::WorldPoint small_cell_point = make_point(0, 0, 0, 0.25f, 0.0f, 0.0f);
            const ph::WorldPoint small_cell_expected = make_point(1, 0, 0, -0.25f, 0.0f, 0.0f);
            const auto r_small_cell = ph::normalize_world_point(small_cell_point, 0.5);
            out.check(r_small_cell.ok() && same_point(r_small_cell.value, small_cell_expected),
                      "wp.fraction.small_cell_half_exact", describe(r_small_cell));

            const ph::WorldPoint zero_local = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint quarter_local = make_point(0, 0, 0, 0.25f, 0.0f, 0.0f);
            const ph::WorldPoint shifted_half = make_point(1, 0, 0, -0.25f, 0.0f, 0.0f);
            const auto same_world = ph::world_delta(quarter_local, shifted_half, 0.5);
            out.check(same_world.ok() && same_world.value.x() == 0.0 && same_world.value.y() == 0.0
                      && same_world.value.z() == 0.0,
                      "wp.fraction.representation_equivalent_zero_delta", describe(same_world));
            const auto from_cross = ph::world_delta(zero_local, shifted_half, 0.5);
            out.check(from_cross.ok() && from_cross.value.x() == 0.25 && from_cross.value.y() == 0.0
                      && from_cross.value.z() == 0.0,
                      "wp.fraction.small_cell_delta_exact", describe(from_cross));
        }
        // ---- 10. 近 1024 的消失小量/tie/反对称 与 2^-125..2^-127 格长边界 ----
        {
            // 从 (0, 2^-100) 到 (4, -2^-44)、L=256：1024 下方间距为 2^-43，真正的 float/double 中点是 1024−2^-44；
            // 真值 1024 − 2^-44 − 2^-100 严格小于中点，正确舍入应为下邻 nextafter(1024,0)，不得静默给 1024
            const ph::WorldPoint near_from = make_point(0, 0, 0, std::ldexp(1.0f, -100), 0.0f, 0.0f);
            const ph::WorldPoint near_to = make_point(4, 0, 0, -std::ldexp(1.0f, -44), 0.0f, 0.0f);
            const auto near_fwd = ph::world_delta(near_from, near_to, kCell);
            const auto near_bwd = ph::world_delta(near_to, near_from, kCell);
            const double down_1024 = std::nextafter(1024.0, 0.0);
            const bool near_ok = (near_fwd.ok() && near_fwd.value.x() == down_1024
                                  && near_fwd.value.y() == 0.0 && near_fwd.value.z() == 0.0)
                || failed_with(near_fwd, ph::WorldPointError::PrecisionLoss);
            out.check(near_ok, "wp.delta.near_1024_lost_small_term_strict",
                      "真值 1024−2^-44−2^-100（中点下方）：只接受 nextafter(1024,0) 或 PrecisionLoss，不得返回 1024.0；"
                      + describe(near_fwd));
            const bool near_both_failed = !near_fwd.ok() && !near_bwd.ok()
                && near_fwd.error == ph::WorldPointError::PrecisionLoss
                && near_bwd.error == ph::WorldPointError::PrecisionLoss;
            const bool near_antisymmetric = near_fwd.ok() && near_bwd.ok()
                && near_bwd.value.x() == -near_fwd.value.x() && near_bwd.value.y() == 0.0 && near_bwd.value.z() == 0.0;
            out.check(near_both_failed || near_antisymmetric, "wp.delta.near_1024_antisymmetric",
                      "反对称：fwd 与 bwd 同时成功且逐位互为相反数，或同时 PrecisionLoss；fwd=" + describe(near_fwd)
                      + " bwd=" + describe(near_bwd));

            // 真 half-ulp tie：1024 下方间距 2^-43，中点 = 1024 − 2^-44；正负两侧按 ties-to-even（±1024.0）或 PrecisionLoss
            const ph::WorldPoint tie_from = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint tie_to = make_point(4, 0, 0, -std::ldexp(1.0f, -44), 0.0f, 0.0f);
            const auto tie_fwd = ph::world_delta(tie_from, tie_to, kCell);
            const auto tie_bwd = ph::world_delta(tie_to, tie_from, kCell);
            const bool tie_ok = (tie_fwd.ok() && tie_fwd.value.x() == 1024.0
                                 && tie_fwd.value.y() == 0.0 && tie_fwd.value.z() == 0.0)
                || failed_with(tie_fwd, ph::WorldPointError::PrecisionLoss);
            out.check(tie_ok, "wp.delta.half_ulp_tie",
                      "真中点 1024−2^-44（间距 2^-43）：按 IEEE round-to-even 得 1024.0，或 PrecisionLoss；"
                      + describe(tie_fwd));
            const bool tie_symmetric = (tie_fwd.ok() && tie_bwd.ok()
                                        && tie_fwd.value.x() == 1024.0 && tie_bwd.value.x() == -1024.0
                                        && tie_bwd.value.y() == 0.0 && tie_bwd.value.z() == 0.0)
                || (failed_with(tie_fwd, ph::WorldPointError::PrecisionLoss)
                    && failed_with(tie_bwd, ph::WorldPointError::PrecisionLoss));
            out.check(tie_symmetric, "wp.delta.half_ulp_tie_symmetric",
                      "正负对称：±方向上同为 ties-to-even（±1024.0）或同为 PrecisionLoss；fwd=" + describe(tie_fwd)
                      + " bwd=" + describe(tie_bwd));

            // 前一项 −2^-43 恰可表示：1024 − 2^-43 == nextafter(1024,0)，必须精确给出且负向对称
            const ph::WorldPoint prev_from = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint prev_to = make_point(4, 0, 0, -std::ldexp(1.0f, -43), 0.0f, 0.0f);
            const auto prev_fwd = ph::world_delta(prev_from, prev_to, kCell);
            out.check(prev_fwd.ok() && prev_fwd.value.x() == std::nextafter(1024.0, 0.0)
                      && prev_fwd.value.y() == 0.0 && prev_fwd.value.z() == 0.0,
                      "wp.delta.prev_1024_exact_nextafter",
                      "1024−2^-43 恰为 nextafter(1024,0)，应精确成功；" + describe(prev_fwd));
            const auto prev_bwd = ph::world_delta(prev_to, prev_from, kCell);
            out.check(prev_bwd.ok() && prev_bwd.value.x() == -std::nextafter(1024.0, 0.0)
                      && prev_bwd.value.y() == 0.0 && prev_bwd.value.z() == 0.0,
                      "wp.delta.prev_1024_exact_symmetric",
                      "负向对称：−1024+2^-43 == −nextafter(1024,0)；" + describe(prev_bwd));

            // 极微格长：L=2^-125 有效；L=2^-126 与 L=2^-127 按契约（L/2 落到 float 次正规）判无效
            out.check(ph::is_supported_cell_size(std::ldexp(1.0, -125)), "wp.cell_size.tiny_2pow_125_valid",
                      "L=2^-125 有效（L/2=2^-126 仍为 float 正规最小）");
            out.check(!ph::is_supported_cell_size(std::ldexp(1.0, -126)), "wp.cell_size.tiny_2pow_126_invalid",
                      "L=2^-126 无效（L/2=2^-127 落入 float 次正规）");
            out.check(!ph::is_supported_cell_size(std::ldexp(1.0, -127)), "wp.cell_size.tiny_2pow_127_invalid",
                      "L=2^-127 无效（L 与 L/2 均在 float 次正规）");
        }

        // ---- 11. world_delta_float：零预算精确/非精确、预算小/等/大、非法预算、传播与非有限、近二幂舍入 ----
        {
            const ph::WorldPoint origin = make_point(0, 0, 0, 0.0f, 0.0f, 0.0f);

            // 零预算 + 精确可被 float 表示：成功 256.0f
            const ph::WorldPoint one_cell = make_point(1, 0, 0, 0.0f, 0.0f, 0.0f);
            const auto exact_zero_budget = ph::world_delta_float(origin, one_cell, kCell, 0.0);
            out.check(exact_zero_budget.ok() && exact_zero_budget.error == ph::WorldPointError::None
                      && exact_zero_budget.value.x() == 256.0f && exact_zero_budget.value.y() == 0.0f
                      && exact_zero_budget.value.z() == 0.0f,
                      "wp.delta_float.zero_budget_exact_ok", describe(exact_zero_budget));

            // 零预算 + 不可由 float 表示（2^48+1，缩窄误差恰为 1 m）：必须拒绝
            const ph::WorldPoint far_one = make_point(std::int64_t{ 1 } << 40, 0, 0, 1.0f, 0.0f, 0.0f);
            const auto inexact_zero_budget = ph::world_delta_float(origin, far_one, kCell, 0.0);
            out.check(failed_with_float(inexact_zero_budget, ph::WorldPointError::PrecisionLoss),
                      "wp.delta_float.zero_budget_inexact_rejected", describe(inexact_zero_budget));

            // 预算边界（误差独立可算 = 1.0：先有 0，缩窄 |2^48 − (2^48+1)| = 1）
            const auto budget_below = ph::world_delta_float(origin, far_one, kCell, std::nextafter(1.0, 0.0));
            out.check(failed_with_float(budget_below, ph::WorldPointError::PrecisionLoss),
                      "wp.delta_float.budget_small_below_error_rejected", describe(budget_below));
            const auto budget_equal = ph::world_delta_float(origin, far_one, kCell, 1.0);
            out.check(budget_equal.ok() && budget_equal.value.x() == std::ldexp(1.0f, 48)
                      && budget_equal.value.y() == 0.0f && budget_equal.value.z() == 0.0f,
                      "wp.delta_float.budget_equal_error_ok", describe(budget_equal));
            const auto budget_large = ph::world_delta_float(origin, far_one, kCell, 2.0);
            out.check(budget_large.ok() && budget_large.value.x() == std::ldexp(1.0f, 48)
                      && budget_large.value.y() == 0.0f && budget_large.value.z() == 0.0f,
                      "wp.delta_float.budget_large_ok", describe(budget_large));

            // 先有 double 舍入误差边界（2^58+1 → double 2^58，先有误差 0.5·ulp(2^58)=32，缩窄 0）
            const ph::WorldPoint very_far_one = make_point(std::int64_t{ 1 } << 50, 0, 0, 1.0f, 0.0f, 0.0f);
            const auto prior_below = ph::world_delta_float(origin, very_far_one, kCell, std::nextafter(32.0, 0.0));
            out.check(failed_with_float(prior_below, ph::WorldPointError::PrecisionLoss),
                      "wp.delta_float.prior_error_below_rejected", describe(prior_below));
            const auto prior_equal = ph::world_delta_float(origin, very_far_one, kCell, 32.0);
            out.check(prior_equal.ok() && prior_equal.value.x() == std::ldexp(1.0f, 58)
                      && prior_equal.value.y() == 0.0f && prior_equal.value.z() == 0.0f,
                      "wp.delta_float.prior_error_equal_ok", describe(prior_equal));

            // 近二幂舍入反例：值 = 2^48 − 2^23（= (2^40 − 2^15)·256 + 0，规范局部 0），
            // 它是 2^48−2^24 与 2^48 的中点，ties-to-even 得 2^48，缩窄误差恰 2^23
            const ph::WorldPoint near_pow = make_point((std::int64_t{ 1 } << 40) - (std::int64_t{ 1 } << 15), 0, 0,
                                                       0.0f, 0.0f, 0.0f);
            const auto pow_below = ph::world_delta_float(origin, near_pow, kCell, std::nextafter(8388608.0, 0.0));
            out.check(failed_with_float(pow_below, ph::WorldPointError::PrecisionLoss),
                      "wp.delta_float.near_power_tie_budget_below_rejected", describe(pow_below));
            const auto pow_equal = ph::world_delta_float(origin, near_pow, kCell, 8388608.0);
            out.check(pow_equal.ok() && pow_equal.value.x() == std::ldexp(1.0f, 48)
                      && pow_equal.value.y() == 0.0f && pow_equal.value.z() == 0.0f,
                      "wp.delta_float.near_power_tie_budget_equal_ok", describe(pow_equal));

            // 非法预算：负、NaN、+inf → InvalidArgument；-0.0 视为 0 预算合法
            out.check(failed_with_float(ph::world_delta_float(origin, one_cell, kCell, -1.0), ph::WorldPointError::InvalidArgument),
                      "wp.delta_float.budget_negative_invalid_argument", "budget=-1");
            out.check(failed_with_float(ph::world_delta_float(origin, one_cell, kCell,
                                                               std::numeric_limits<double>::quiet_NaN()),
                                        ph::WorldPointError::InvalidArgument),
                      "wp.delta_float.budget_nan_invalid_argument", "budget=NaN");
            out.check(failed_with_float(ph::world_delta_float(origin, one_cell, kCell,
                                                               std::numeric_limits<double>::infinity()),
                                        ph::WorldPointError::InvalidArgument),
                      "wp.delta_float.budget_inf_invalid_argument", "budget=+inf");
            const auto negative_zero_budget = ph::world_delta_float(origin, one_cell, kCell, -0.0);
            out.check(negative_zero_budget.ok() && negative_zero_budget.value.x() == 256.0f,
                      "wp.delta_float.budget_negative_zero_ok", describe(negative_zero_budget));

            // 传播：位置非有限 → NonFinite；格差溢出 → CellOverflow；步长超 2^53 → PrecisionLoss；格长非法 → UnsupportedCellSize
            const ph::WorldPoint nan_point = make_point(0, 0, 0, nan_f, 0.0f, 0.0f);
            const ph::WorldPoint inf_point = make_point(0, 0, 0, 0.0f, inf_f, 0.0f);
            out.check(failed_with_float(ph::world_delta_float(nan_point, origin, kCell, 1.0), ph::WorldPointError::NonFinite),
                      "wp.delta_float.propagate_nonfinite_nan_from", "from.local NaN");
            out.check(failed_with_float(ph::world_delta_float(origin, inf_point, kCell, 1.0), ph::WorldPointError::NonFinite),
                      "wp.delta_float.propagate_nonfinite_inf_to", "to.local +inf");
            const ph::WorldPoint min_point = make_point(int64_min, 0, 0, 0.0f, 0.0f, 0.0f);
            const ph::WorldPoint max_point = make_point(int64_max, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with_float(ph::world_delta_float(min_point, max_point, kCell, 1.0), ph::WorldPointError::CellOverflow),
                      "wp.delta_float.propagate_cell_overflow", "INT64_MIN→INT64_MAX");
            const ph::WorldPoint over_limit = make_point((std::int64_t{ 1 } << 53) + 1, 0, 0, 0.0f, 0.0f, 0.0f);
            out.check(failed_with_float(ph::world_delta_float(origin, over_limit, kCell, 1.0e30),
                                        ph::WorldPointError::PrecisionLoss),
                      "wp.delta_float.propagate_steps_over_2pow53", "预算再大也不接受超 2^53 格步长");
            out.check(failed_with_float(ph::world_delta_float(origin, one_cell, 3.0, 1.0),
                                        ph::WorldPointError::UnsupportedCellSize),
                      "wp.delta_float.propagate_unsupported_cell_size", "L=3.0");

            // 失败不改输入且可重复、无隐藏状态
            const ph::WorldPoint snap_from = origin;
            const ph::WorldPoint snap_to = far_one;
            const auto fail_first = ph::world_delta_float(snap_from, snap_to, kCell, 0.5);
            const auto fail_second = ph::world_delta_float(snap_from, snap_to, kCell, 0.5);
            out.check(failed_with_float(fail_first, ph::WorldPointError::PrecisionLoss)
                      && failed_with_float(fail_second, ph::WorldPointError::PrecisionLoss)
                      && same_point(snap_from, origin) && same_point(snap_to, far_one),
                      "wp.delta_float.failure_keeps_inputs_repeatable",
                      "两次同预算失败结果一致且输入未变；随后足额预算成功："
                      + std::to_string(ph::world_delta_float(snap_from, snap_to, kCell, 1.0).ok() ? 1 : 0));
        }
    }
} // namespace PhysicsPublic
