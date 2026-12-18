#pragma once

/**
 *  数学域正确性用例的编排模板：只做"喂输入 → 调被测接口 → 用本域参考实现与冻结容差比较 →
 *  经 Check 记录"，不含任何数值参考实现。
 *
 *  两个数学域各自以自己的 `Ref`（独立参考实现）与 `Tol`（独立冻结容差表）实例化本模板：
 *  - `math.simd`：`MathSimdReference` + `MathSimdTolerances`（`math_simd_correctness.cpp`）；
 *  - `math.scalar`：`MathScalarReference` + `MathScalarTolerances`（`math_scalar_correctness.cpp`）。
 *  两个翻译单元互不包含对方的参考实现或容差表，证据各自独立。
 *
 *  `Tol` 只提供三类常量，用例里不得再出现裸容差魔数（分类定义见两域容差表表头）：
 *  - 基础判定容差 `Tol::k...`：断言比较阈值，先冻结再判定，超容差即失败、不放宽；
 *  - 派生判定阈值 `Tol::kMatrix*Abs` / `Tol::kMatrixInvertResidualAbs` / `Tol::kParameterPairAbs` /
 *    `Tol::kFrustum*` 与精确零值
 *    `Tol::kConstantExact` / `Tol::kExactZeroRel`：由基础容差按表内注释的误差界倍率或公式推导，
 *    用例只读取，不在用例内写裸倍率、裸零值，也不调用被测库函数计算阈值；
 *  - API 输入容差 `Tol::kInput...`：喂给被测接口（`is_close` / `is_close_zero` / `approx_equal` /
    `is_orthogonal` / `side_of`）的容差实参，属于输入数据，不参与判定。
 *
 *  固定随机输入只用于 CheckVector / CheckMatrix / CheckQuaternion：由固定种子线性同余发生器
 *  （`MathPseudoRandom`，不依赖 `<random>` 实现差异）产生，多尺度（接近 1、亚单位 1e-3、大尺度 1e3），
 *  与独立参考实现比较。其余段落使用写死的字面量夹具，并另有边界 / 退化 / NaN / ±Inf 用例。
 *  失败只经 `Check` 记录，不使用断言宏终止进程；每个用例自包含、不依赖执行顺序。
 */

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "benchmark_support.hpp"
#include "IDMath.hpp"
#include "math_domain.hpp"

namespace ID::Bench::MathCase
{
    // ------------------------------------------------------------ 用例名与判定辅助
    inline std::string Name(std::string_view prefix, std::string_view name)
    {
        std::string result(prefix);
        result += name;
        return result;
    }

    inline void Report(std::string_view prefix, std::string_view name, bool ok, const std::string& detail)
    {
        Check(ok, Name(prefix, name), detail);
    }

    inline bool CloseEnough(double actual, double expected, double abs_tol, double rel_tol) noexcept
    {
        if (std::isnan(actual) || std::isnan(expected))
        {
            return false;
        }
        if (std::isinf(actual) || std::isinf(expected))
        {
            return actual == expected;
        }
        const double difference = std::fabs(actual - expected);
        const double scale = std::fabs(actual) > std::fabs(expected) ? std::fabs(actual) : std::fabs(expected);
        return difference <= abs_tol + rel_tol * scale;
    }

    inline std::string Pair(const std::string& text, double actual, double expected)
    {
        return text + " actual=" + FormatDouble(actual, 6) + " expected=" + FormatDouble(expected, 6);
    }

    inline void ExpectNear(std::string_view prefix, std::string_view name, double actual, double expected,
                           double abs_tol, double rel_tol)
    {
        const bool ok = CloseEnough(actual, expected, abs_tol, rel_tol);
        Report(prefix, name, ok, Pair("冻结容差比较：", actual, expected));
    }

    inline void ExpectTrue(std::string_view prefix, std::string_view name, bool condition, const std::string& detail)
    {
        Report(prefix, name, condition, detail);
    }

    inline void ExpectNaN(std::string_view prefix, std::string_view name, double value, const std::string& detail)
    {
        Report(prefix, name, std::isnan(value), detail + " value=" + FormatDouble(value, 6));
    }

    inline void ExpectMat4Near(std::string_view prefix, std::string_view name, const ID::Math::Mat4& actual,
                               const ID::Math::Mat4& expected, double abs_tol, double rel_tol)
    {
        bool ok = true;
        for (std::size_t index = 0; index < 16; ++index)
        {
            if (!CloseEnough(actual.data()[index], expected.data()[index], abs_tol, rel_tol))
            {
                ok = false;
            }
        }
        Report(prefix, name, ok, "4x4 逐元素冻结容差比较");
    }

    // 契约不变量用的小算术（不是精度参考）：|a - b|² 这类对被测输出的一致性核对
    inline float SquaredGap2(const ID::Math::Geometry2D::Position& a, const ID::Math::Geometry2D::Position& b) noexcept
    {
        const double dx = static_cast<double>(a.x()) - b.x();
        const double dy = static_cast<double>(a.y()) - b.y();
        return static_cast<float>(dx * dx + dy * dy);
    }

    inline float SquaredGap3(const ID::Math::Geometry3D::Position& a, const ID::Math::Geometry3D::Position& b) noexcept
    {
        const double dx = static_cast<double>(a.x()) - b.x();
        const double dy = static_cast<double>(a.y()) - b.y();
        const double dz = static_cast<double>(a.z()) - b.z();
        return static_cast<float>(dx * dx + dy * dy + dz * dz);
    }

    // 点类型没有 operator==（容器只转发下标），逐分量精确相等用本组辅助
    inline bool SamePos2(const ID::Math::Geometry2D::Position& a, const ID::Math::Geometry2D::Position& b) noexcept
    {
        return a.x() == b.x() && a.y() == b.y();
    }

    inline bool SamePos3(const ID::Math::Geometry3D::Position& a, const ID::Math::Geometry3D::Position& b) noexcept
    {
        return a.x() == b.x() && a.y() == b.y() && a.z() == b.z();
    }

    // 固定种子伪随机数（不依赖 <random> 实现差异）：LCG + 映射到 [-1, 1]
    class MathPseudoRandom
    {
    public:
        explicit MathPseudoRandom(std::uint32_t seed) noexcept : m_state(seed) { }

        float NextUnit() noexcept
        {
            m_state = m_state * 1664525u + 1013904223u;
            const std::uint32_t bits = (m_state >> 8) & 0xFFFFFFu;
            return static_cast<float>(static_cast<double>(bits) / static_cast<double>(0xFFFFFFu / 2) - 1.0);
        }

        float NextScaled(float scale) noexcept { return NextUnit() * scale; }

    private:
        std::uint32_t m_state;
    };

    // ------------------------------------------------------------ 常用图元夹具
    using Vec2 = ID::Math::Vec2;
    using Vec3 = ID::Math::Vec3;
    using Vec4 = ID::Math::Vec4;
    using Mat3 = ID::Math::Mat3;
    using Mat4 = ID::Math::Mat4;
    using Quat = ID::Math::Quat;
    using Pos2 = ID::Math::Geometry2D::Position;
    using Pos3 = ID::Math::Geometry3D::Position;
    using Seg2 = ID::Math::Geometry2D::Segment<ID::Math::Geometry2D::SegmentDataStructure::TwoPoints>;
    using Seg3 = ID::Math::Geometry3D::Segment<ID::Math::Geometry3D::SegmentDataStructure::TwoPoints>;
    using Aabb3MinMax = ID::Math::Geometry3D::AABB<ID::Math::Geometry3D::AABBDataStructure::MinMax>;
    using Aabb3Center = ID::Math::Geometry3D::AABB<ID::Math::Geometry3D::AABBDataStructure::CenterAndHalfExtent>;
    using Obb3Axes = ID::Math::Geometry3D::OBB<ID::Math::Geometry3D::OBBDataStructure::CenterAndAxes>;
    using Tri3 = ID::Math::Geometry3D::Triangle<ID::Math::Geometry3D::TriangleDataStructure::ThreePoints>;
    using Tri2 = ID::Math::Geometry2D::Triangle<ID::Math::Geometry2D::TriangleDataStructure::ThreePoints>;
    using PlanePN = ID::Math::Geometry3D::Plane<ID::Math::Geometry3D::PlaneDataStructure::PointAndNormal>;
    using PlaneNO = ID::Math::Geometry3D::Plane<ID::Math::Geometry3D::PlaneDataStructure::NormalAndOffset>;
    using Circle2 = ID::Math::Geometry2D::Circle;
    using Sphere3 = ID::Math::Geometry3D::Sphere;
    using Ray3 = ID::Math::Geometry3D::Ray;
    using Ray2 = ID::Math::Geometry2D::Ray;
    using Line3 = ID::Math::Geometry3D::Line<ID::Math::Geometry3D::LineDataStructure::PointAndDirection>;
    using Line2 = ID::Math::Geometry2D::Line<ID::Math::Geometry2D::LineDataStructure::PointAndDirection>;
    using Frustum = ID::Math::Geometry3D::Frustum;
    using Coordinate = ID::Math::Geometry3D::Coordinate;

    inline Frustum MakeCubeFrustum() noexcept
    {
        const PlanePN left{ Pos3{ -1.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        const PlanePN right{ Pos3{ 1.0f, 0.0f, 0.0f }, Vec3{ -1.0f, 0.0f, 0.0f } };
        const PlanePN bottom{ Pos3{ 0.0f, -1.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
        const PlanePN top{ Pos3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f } };
        const PlanePN near_plane{ Pos3{ 0.0f, 0.0f, -1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const PlanePN far_plane{ Pos3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
        return Frustum{ left, right, bottom, top, near_plane, far_plane };
    }

    // 立方体视锥平移后的版本（中心在 (3,0,0)，半尺寸 1）
    inline Frustum MakeCubeFrustumAt(float center_x) noexcept
    {
        const PlanePN left{ Pos3{ center_x - 1.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        const PlanePN right{ Pos3{ center_x + 1.0f, 0.0f, 0.0f }, Vec3{ -1.0f, 0.0f, 0.0f } };
        const PlanePN bottom{ Pos3{ center_x, -1.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
        const PlanePN top{ Pos3{ center_x, 1.0f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f } };
        const PlanePN near_plane{ Pos3{ center_x, 0.0f, -1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const PlanePN far_plane{ Pos3{ center_x, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
        return Frustum{ left, right, bottom, top, near_plane, far_plane };
    }

    // 缺少 +x 一面的楔形（秩为 3 但区域无界）
    inline Frustum MakeUnboundedFrustum() noexcept
    {
        const PlanePN right{ Pos3{ 1.0f, 0.0f, 0.0f }, Vec3{ -1.0f, 0.0f, 0.0f } };
        const PlanePN bottom{ Pos3{ 0.0f, -1.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
        const PlanePN top{ Pos3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f } };
        const PlanePN near_plane{ Pos3{ 0.0f, 0.0f, -1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const PlanePN far_plane{ Pos3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
        return Frustum{ right, right, bottom, top, near_plane, far_plane };
    }

    // ============================================================ 1. 标量、角度与比较
    template <typename Ref, typename Tol>
    void CheckScalar(std::string_view prefix)
    {
        using namespace ID::Math;
        // 常量族：与 long double 字面量就近舍入到 T 的结果逐位相等
        ExpectTrue(prefix, "scalar.const.pi_float_exact",
                   kPi<float> == static_cast<float>(3.141592653589793238462643383279502884L),
                   "kPi<float> 应为 long double 字面量就近舍入");
        ExpectTrue(prefix, "scalar.const.pi_double_exact",
                   kPi<double> == static_cast<double>(3.141592653589793238462643383279502884L),
                   "kPi<double> 应为 long double 字面量就近舍入");
        ExpectTrue(prefix, "scalar.const.two_pi_exact",
                   kTwoPi<float> == static_cast<float>(6.283185307179586476925286766559005768L),
                   "kTwoPi<float> 取值");
        ExpectTrue(prefix, "scalar.const.half_pi_exact",
                   kHalfPi<double> == static_cast<double>(1.570796326794896619231321691639751442L),
                   "kHalfPi<double> 取值");
        ExpectTrue(prefix, "scalar.const.degrees_to_radians_exact",
                   kDegreesToRadians<float> == static_cast<float>(0.017453292519943295769236907684886127L),
                   "kDegreesToRadians<float> 取值");

        ExpectNear(prefix, "scalar.angle.degrees_to_radians", degrees_to_radians(123.456f),
                   Ref::degrees_to_radians(123.456f), Tol::kConstantExact, Tol::kAngleConversionRel);
        ExpectNear(prefix, "scalar.angle.radians_to_degrees", radians_to_degrees(-7.25f),
                   Ref::radians_to_degrees(-7.25f), Tol::kConstantExact, Tol::kAngleConversionRel);

        // wrap_angle：值域 [-π, π)、π 折回为 -π、极大有限输入与 NaN/inf 返回 NaN
        // 注意：±kPi<float> 恰好落在折回的不连续边界上（float 的 π 不等于数学 π），
        // 不把它们放进逐值比较，边界单独按下一条断言（契约：π 折回为 -π）
        const float wrap_inputs[] = { 0.0f, 0.5f, -0.5f, kPi<float> - 0.1f, -kPi<float> + 0.1f, 3.5f, -3.5f, 100.0f,
                                      -100.0f, kTwoPi<float>, -kTwoPi<float>, 7.0f, -7.0f };
        for (std::size_t index = 0; index < sizeof(wrap_inputs) / sizeof(wrap_inputs[0]); ++index)
        {
            const float input = wrap_inputs[index];
            const float actual = wrap_angle(input);
            const float expected = Ref::wrap_angle(input);
            ExpectNear(prefix, "scalar.wrap_angle.value_" + std::to_string(index), actual, expected, Tol::kWrapAbs, Tol::kExactZeroRel);
            ExpectTrue(prefix, "scalar.wrap_angle.range_" + std::to_string(index),
                       actual >= -kPi<float> && actual < kPi<float>, "值域必须是 [-π, π)");
        }
        ExpectTrue(prefix, "scalar.wrap_angle.pi_folds_to_negative_pi", wrap_angle(kPi<float>) == -kPi<float>,
                   "契约：π 折回为 -π（区间右端开放）");
        ExpectNaN(prefix, "scalar.wrap_angle.nan", wrap_angle(std::numeric_limits<float>::quiet_NaN()), "NaN 输入");
        ExpectNaN(prefix, "scalar.wrap_angle.pos_inf", wrap_angle(std::numeric_limits<float>::infinity()), "+inf 输入");
        ExpectNaN(prefix, "scalar.wrap_angle.neg_inf", wrap_angle(-std::numeric_limits<float>::infinity()), "-inf 输入");
        ExpectNaN(prefix, "scalar.wrap_angle.huge_finite", wrap_angle(1.0e30f), "极大有限输入折回不可靠");
        ExpectNaN(prefix, "scalar.wrap_angle.huge_negative", wrap_angle(-1.0e30f), "极大有限负输入");

        // is_close：三参数相对口径 / 四参数绝对 + 相对口径（容差实参取 Tol::kInput*，不是判定阈值）
        ExpectTrue(prefix, "scalar.is_close.relative_true", is_close(1.0f, 1.0f + 1.0e-6f, Tol::kInputCloseRel), "相对容差内");
        ExpectTrue(prefix, "scalar.is_close.relative_false", !is_close(1.0f, 1.0f + 1.0e-3f, Tol::kInputCloseRel), "超相对容差");
        ExpectTrue(prefix, "scalar.is_close.equal_bits", is_close(0.3f, 0.3f), "相等必须为真");
        ExpectTrue(prefix, "scalar.is_close.nan_false", !is_close(std::numeric_limits<float>::quiet_NaN(), 1.0f),
                   "NaN 输入返回 false");
        ExpectTrue(prefix, "scalar.is_close.abs_rel_true",
                   is_close(1.0e-9f, 2.0e-9f, Tol::kInputCloseAbsTight, Tol::kInputCloseRel), "绝对容差内");
        ExpectTrue(prefix, "scalar.is_close.abs_rel_false",
                   !is_close(1.0f, 1.01f, Tol::kInputCloseAbsTight, Tol::kInputCloseRel), "相对项不含 max(1, …) 下限");
        ExpectTrue(prefix, "scalar.is_close.abs_rel_pos_inf_same", is_close(std::numeric_limits<float>::infinity(),
                                                                           std::numeric_limits<float>::infinity(),
                                                                           Tol::kInputCloseAbsWide, Tol::kInputCloseRel),
                   "两侧同为 +inf 由 a == b 命中");
        ExpectTrue(prefix, "scalar.is_close.abs_rel_one_sided_inf",
                   !is_close(1.0f, std::numeric_limits<float>::infinity(), Tol::kInputCloseAbsWide, Tol::kInputCloseRel),
                   "只有一侧非有限返回 false");
        ExpectTrue(prefix, "scalar.is_close_zero.true", is_close_zero(5.0e-4f, Tol::kInputCloseZeroEps), "|value| <= eps");
        ExpectTrue(prefix, "scalar.is_close_zero.nan",
                   !is_close_zero(std::numeric_limits<float>::quiet_NaN(), Tol::kInputCloseAbsWide), "NaN 输入返回 false");

        ExpectTrue(prefix, "scalar.classify.is_nan", is_nan(std::numeric_limits<float>::quiet_NaN()), "NaN 判定");
        ExpectTrue(prefix, "scalar.classify.is_nan_inf_false", !is_nan(std::numeric_limits<float>::infinity()),
                   "inf 不是 NaN");
        ExpectTrue(prefix, "scalar.classify.is_finite", is_finite(1.0f) && !is_finite(std::numeric_limits<double>::infinity()),
                   "有限性判定");
        ExpectTrue(prefix, "scalar.classify.sign", sign(-3.0f) == -1.0f && sign(3.0f) == 1.0f && sign(0.0f) == 0.0f
                                                        && sign(std::numeric_limits<float>::quiet_NaN()) == 0.0f,
                   "符号函数：正 +1 / 负 -1 / ±0 与 NaN 为 0");

        ExpectNear(prefix, "scalar.interp.inverse_lerp", inverse_lerp(2.0f, 6.0f, 3.0f), 0.25, Tol::kArithmeticAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "scalar.interp.inverse_lerp_degenerate", inverse_lerp(3.0f, 3.0f, 5.0f), 0.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "scalar.interp.smoothstep_mid", smoothstep(0.0f, 1.0f, 0.5f), 0.5, Tol::kArithmeticAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "scalar.interp.smoothstep_low", smoothstep(0.0f, 1.0f, -2.0f), 0.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "scalar.interp.smoothstep_high", smoothstep(0.0f, 1.0f, 3.0f), 1.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "scalar.interp.smoothstep_degenerate", smoothstep(2.0f, 2.0f, 3.0f), 0.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "scalar.sqrt.runtime", ID::Math::sqrt(16.0f), 4.0, Tol::kArithmeticAbs, Tol::kExactZeroRel);
        ExpectNaN(prefix, "scalar.sqrt.negative", ID::Math::sqrt(-1.0f), "负数返回 NaN");
        ExpectNear(prefix, "scalar.basic.clamp", clamp(5.0f, 0.0f, 2.0f), 2.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "scalar.basic.lerp", lerp(2.0f, 6.0f, 0.25f), 3.0, Tol::kArithmeticAbs, Tol::kExactZeroRel);
    }

    // ============================================================ 2. 向量与向量运算
    template <typename Ref, typename Tol>
    void CheckVector(std::string_view prefix)
    {
        using namespace ID::Math;
        MathPseudoRandom random(0x51D00001u);
        const float scales[] = { 1.0f, 1.0e-3f, 1.0e3f };
        for (std::size_t scale_index = 0; scale_index < 3; ++scale_index)
        {
            const float scale = scales[scale_index];
            const std::string tag = std::to_string(scale_index);
            for (int sample = 0; sample < 4; ++sample)
            {
                const Vec3 a{ random.NextScaled(scale), random.NextScaled(scale), random.NextScaled(scale) };
                const Vec3 b{ random.NextScaled(scale), random.NextScaled(scale), random.NextScaled(scale) };
                ExpectNear(prefix, "vector.dot3." + tag + "." + std::to_string(sample), a.dot(b), Ref::dot3(a, b),
                           Tol::kVectorRel * scale * scale, Tol::kVectorRel);
                ExpectNear(prefix, "vector.cross3." + tag + "." + std::to_string(sample),
                           Ref::length3(a.cross(b)), Ref::length3(Ref::cross3(a, b)), Tol::kVectorRel * scale * scale,
                           Tol::kVectorRel);
                ExpectNear(prefix, "vector.length3." + tag + "." + std::to_string(sample), a.length(),
                           Ref::length3(a), Tol::kVectorRel * scale, Tol::kVectorRel);

                Vec3 normalized;
                const bool normalized_ok = a.try_normalized(normalized);
                ExpectTrue(prefix, "vector.try_normalized.ok." + tag + "." + std::to_string(sample), normalized_ok,
                           "非退化输入必须成功");
                ExpectNear(prefix, "vector.try_normalized.component." + tag + "." + std::to_string(sample),
                           Ref::length3(normalized), 1.0, Tol::kNormalizeAbs, Tol::kExactZeroRel);
                const Vec3 expected_unit = Ref::normalize3(a);
                ExpectNear(prefix, "vector.try_normalized.direction." + tag + "." + std::to_string(sample),
                           Ref::length3(Ref::cross3(normalized, expected_unit)), 0.0, Tol::kNormalizeAbs, Tol::kExactZeroRel);

                ExpectNear(prefix, "vector.angle_between." + tag + "." + std::to_string(sample),
                           angle_between(a, b), Ref::angle_between3(a, b), Tol::kAngleAbs, Tol::kExactZeroRel);
            }
        }

        // 零安全入口的失败语义与不修改 out
        Vec3 sentinel{ 7.0f, 8.0f, 9.0f };
        const Vec3 zero{};
        ExpectTrue(prefix, "vector.try_normalized.zero_fails", !zero.try_normalized(sentinel) && sentinel == Vec3{ 7.0f, 8.0f, 9.0f },
                   "零向量返回 false 且不修改 out");
        const Vec3 subnormal{ 1.0e-30f, 0.0f, 0.0f };
        ExpectTrue(prefix, "vector.try_normalized.subnormal_fails",
                   !subnormal.try_normalized(sentinel) && sentinel == Vec3{ 7.0f, 8.0f, 9.0f },
                   "长度平方下溢到 0 返回 false 且不修改 out");
        const Vec3 overflow{ 1.0e30f, 1.0e30f, 1.0e30f };
        ExpectTrue(prefix, "vector.try_normalized.overflow_fails",
                   !overflow.try_normalized(sentinel) && sentinel == Vec3{ 7.0f, 8.0f, 9.0f },
                   "长度平方溢出为 inf 返回 false 且不修改 out（接口版本 8 语义收敛）");
        ExpectTrue(prefix, "vector.normalized_or_zero.overflow_zero",
                   overflow.normalized_or_zero() == Vec3{}, "溢出时返回零向量而不是部分有限值");
        const Vec3 nan_vector{ std::numeric_limits<float>::quiet_NaN(), 1.0f, 1.0f };
        ExpectTrue(prefix, "vector.try_normalized.nan_fails",
                   !nan_vector.try_normalized(sentinel) && sentinel == Vec3{ 7.0f, 8.0f, 9.0f },
                   "NaN 输入返回 false 且不修改 out");
        ExpectTrue(prefix, "vector.normalized.zero_is_nan", std::isnan(zero.normalized().x()), "零向量单位化产生 NaN");
        Vec3 in_place{ 3.0f, 4.0f, 0.0f };
        ExpectTrue(prefix, "vector.try_normalize.in_place", in_place.try_normalize() && CloseEnough(in_place.x(), 0.6, Tol::kNormalizeAbs, Tol::kExactZeroRel)
                                                                && CloseEnough(in_place.y(), 0.8, Tol::kNormalizeAbs, Tol::kExactZeroRel),
                   "就地 try_normalize 成功并写入单位向量");

        // 角度与 2D 辅助：非有限输入返回 NaN（接口版本 8 收敛）
        ExpectNaN(prefix, "vector.angle_between.zero", angle_between(Vec3{}, Vec3{ 1.0f, 0.0f, 0.0f }), "零向量");
        ExpectNaN(prefix, "vector.angle_between.nan", angle_between(nan_vector, Vec3{ 1.0f, 0.0f, 0.0f }), "NaN 输入");
        const Vec2 v2a{ 1.0f, 0.0f };
        const Vec2 v2b{ 0.0f, 1.0f };
        ExpectNear(prefix, "vector.signed_angle_2d.quarter", signed_angle_2d(v2a, v2b), Ref::signed_angle_2d(v2a, v2b),
                   Tol::kConstantExact, Tol::kAngleConversionRel);
        ExpectNear(prefix, "vector.signed_angle_2d.quarter_ccw_positive", signed_angle_2d(v2a, v2b), kHalfPi<float>,
                   Tol::kAngleAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "vector.signed_angle_2d.quarter_clockwise_negative", signed_angle_2d(v2b, v2a), -kHalfPi<float>,
                   Tol::kAngleAbs, Tol::kExactZeroRel);
        ExpectNaN(prefix, "vector.signed_angle_2d.nan",
                  signed_angle_2d(Vec2{ std::numeric_limits<float>::infinity(), 0.0f }, v2b), "非有限输入");
        ExpectTrue(prefix, "vector.perpendicular_2d.ccw", perpendicular_2d(Vec2{ 2.0f, 3.0f }) == Vec2{ -3.0f, 2.0f },
                   "ccw(v) = (-y, x)");
        const Vec2 perpendicular_nan = perpendicular_2d(Vec2{ std::numeric_limits<float>::quiet_NaN(), 1.0f });
        ExpectTrue(prefix, "vector.perpendicular_2d.nan", std::isnan(perpendicular_nan.x()) && std::isnan(perpendicular_nan.y()),
                   "非有限输入两个分量都是 NaN");

        // 投影 / 正交分量：核对"投影平行于目标的单位向量"与"残差与目标正交"两条不变量
        const Vec3 target{ 1.0f, 2.0f, -2.0f };
        const Vec3 value{ 0.5f, -1.5f, 3.0f };
        const Vec3 projected = project_onto(value, target);
        const Vec3 residual = reject_from(value, target);
        ExpectNear(prefix, "vector.project_onto.parallel", Ref::length3(Ref::cross3(projected, Ref::normalize3(target))),
                   0.0, Tol::kNormalizeAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "vector.reject_from.orthogonal", Ref::dot3(residual, target), 0.0, Tol::kNormalizeAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "vector.project_onto.nan",
                   std::isnan(project_onto(Vec3{ std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, target).x()),
                   "非有限输入返回 NaN 分量");

        // orthonormal_basis：右手关系 + 正交单位
        const Vec3 normal = Ref::normalize3(Vec3{ 0.3f, -0.7f, 0.2f });
        const OrthonormalBasis<float> basis = orthonormal_basis(normal);
        ExpectNear(prefix, "vector.orthonormal_basis.tangent_dot", Ref::dot3(basis.tangent, normal), 0.0,
                   Tol::kNormalizeAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "vector.orthonormal_basis.bitangent_dot", Ref::dot3(basis.bitangent, normal), 0.0,
                   Tol::kNormalizeAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "vector.orthonormal_basis.cross_handedness",
                   Ref::length3(Ref::cross3(basis.tangent, basis.bitangent) - normal), 0.0, Tol::kNormalizeAbs, Tol::kExactZeroRel);
        const OrthonormalBasis<float> degenerate_basis = orthonormal_basis(Vec3{});
        ExpectTrue(prefix, "vector.orthonormal_basis.zero_normal_nan", std::isnan(degenerate_basis.tangent.x()),
                   "零法向返回全 NaN 切向量");

        ExpectTrue(prefix, "vector.approx_equal.true", approx_equal(Vec3{ 1.0f, 2.0f, 3.0f }, Vec3{ 1.0f, 2.0f, 3.0f + 1.0e-6f }, Tol::kInputApproxEqualEps),
                   "逐分量容差内");
        ExpectTrue(prefix, "vector.is_finite.flag",
                   is_finite(Vec3{ 1.0f, 2.0f, 3.0f })
                       && !is_finite(Vec3{ std::numeric_limits<float>::infinity(), 0.0f, 0.0f }),
                   "有限性判定：有限向量为真、含 Inf 为假");
    }

    // ============================================================ 3. 矩阵、变换与 TRS
    template <typename Ref, typename Tol>
    void CheckMatrix(std::string_view prefix)
    {
        using namespace ID::Math;
        MathPseudoRandom random(0x51D00002u);

        // 固定旋转 + 平移 + 非均匀缩放的仿射矩阵（多尺度）；独立参考实现在本域参考实现里重算
        const Quat rotation = Ref::q_from_axis_angle(Ref::normalize3(Vec3{ 1.0f, 2.0f, 3.0f }), 0.7f);
        const Mat4 translation_matrix = translation(Vec3{ 1.5f, -2.5f, 0.75f });
        const Mat4 scaling_matrix = scaling(Vec3{ 2.0f, 3.0f, 4.0f });
        const Mat4 affine = translation_matrix * (rotation_quaternion(rotation) * scaling_matrix);
        const Mat4 reference_affine = Ref::mat4_mul(Ref::translation4(Vec3{ 1.5f, -2.5f, 0.75f }),
                                                    Ref::mat4_mul(Ref::quat_to_mat4(rotation),
                                                                  Ref::scaling4(Vec3{ 2.0f, 3.0f, 4.0f })));
        ExpectMat4Near(prefix, "matrix.affine.matches_reference", affine, reference_affine, Tol::kMatrixChainAbs,
                       Tol::kMatrixRel);

        ExpectMat4Near(prefix, "matrix.mat4_mul.affine", Ref::mat4_mul(affine, affine), affine * affine, Tol::kMatrixProductAbs,
                       Tol::kMatrixRel);
        const Mat4d double_left{ 1.5, -2.0, 0.25, 3.0, 0.5, 4.0, -1.0, 2.0, 2.0, 0.0, 1.0, -0.5, 0.0, 0.0, 0.0, 1.0 };
        const Mat4d double_right{ 2.0, 1.0, 0.0, -1.0, 0.0, 3.0, 0.5, 2.0, -2.0, 0.5, 4.0, 1.0, 1.0, 0.0, 0.0, 1.0 };
        const Mat4d double_product = double_left * double_right;
        const Mat4d double_reference = Ref::mat4d_mul(double_left, double_right);
        bool double_ok = true;
        for (std::size_t index = 0; index < 16; ++index)
        {
            if (!CloseEnough(double_product.data()[index], double_reference.data()[index], Tol::kConstantExact, Tol::kMatrixDoubleRel))
            {
                double_ok = false;
            }
        }
        ExpectTrue(prefix, "matrix.mat4d_mul.identity", double_ok, "double 4x4 乘法与独立参考实现一致");

        const Mat3 linear{ 2.0f, 0.5f, -1.0f, 1.0f, 3.0f, 0.25f, -0.5f, 2.0f, 4.0f };
        const Mat3 linear_squared = linear * linear;
        const Mat3 linear_reference = Ref::mat3_mul(linear, linear);
        bool mat3_ok = true;
        for (std::size_t index = 0; index < 9; ++index)
        {
            if (!CloseEnough(linear_squared.data()[index], linear_reference.data()[index], Tol::kMatrixProductAbs,
                             Tol::kMatrixRel))
            {
                mat3_ok = false;
            }
        }
        ExpectTrue(prefix, "matrix.mat3_mul.identity", mat3_ok, "3x3 乘法与独立参考实现一致");

        // 固定种子随机多尺度输入（≈1 / 1e-3 / 1e3）：3x3 乘法对独立参考实现
        const float matrix_random_scales[] = { 1.0f, 1.0e-3f, 1.0e3f };
        for (std::size_t scale_index = 0; scale_index < 3; ++scale_index)
        {
            const float random_scale = matrix_random_scales[scale_index];
            const std::string random_tag = std::to_string(scale_index);
            for (int random_sample = 0; random_sample < 2; ++random_sample)
            {
                const Mat3 random_left{ random.NextScaled(random_scale), random.NextScaled(random_scale),
                                        random.NextScaled(random_scale), random.NextScaled(random_scale),
                                        random.NextScaled(random_scale), random.NextScaled(random_scale),
                                        random.NextScaled(random_scale), random.NextScaled(random_scale),
                                        random.NextScaled(random_scale) };
                const Mat3 random_right{ random.NextScaled(random_scale), random.NextScaled(random_scale),
                                         random.NextScaled(random_scale), random.NextScaled(random_scale),
                                         random.NextScaled(random_scale), random.NextScaled(random_scale),
                                         random.NextScaled(random_scale), random.NextScaled(random_scale),
                                         random.NextScaled(random_scale) };
                const Mat3 random_product = random_left * random_right;
                const Mat3 random_reference = Ref::mat3_mul(random_left, random_right);
                bool       random_ok = true;
                for (std::size_t index = 0; index < 9; ++index)
                {
                    if (!CloseEnough(random_product.data()[index], random_reference.data()[index],
                                     Tol::kMatrixRel * random_scale * random_scale, Tol::kMatrixRel))
                    {
                        random_ok = false;
                    }
                }
                ExpectTrue(prefix, "matrix.mat3_mul.random." + random_tag + "." + std::to_string(random_sample), random_ok,
                           "固定种子随机 3x3 乘法对独立参考实现一致");
            }
        }

        ExpectNear(prefix, "matrix.determinant.affine", affine.determinant(), Ref::mat4_determinant(affine),
                   Tol::kMatrixAggregateAbs, Tol::kMatrixRel);

        // 仿射求逆：与独立参考实现逐元素比较，并核对 M * M⁻¹ ≈ I
        Mat4 inverse{};
        const bool inverse_ok = affine.invert(inverse);
        ExpectTrue(prefix, "matrix.invert.affine_ok", inverse_ok, "仿射矩阵可逆");
        Mat4 inverse_reference{};
        Ref::mat4_invert(affine, inverse_reference);
        ExpectMat4Near(prefix, "matrix.invert.affine_matches_reference", inverse, inverse_reference,
                       Tol::kMatrixInvertResidualAbs, Tol::kMatrixInvertRel);
        const Mat4 identity = Mat4::identity();
        ExpectMat4Near(prefix, "matrix.invert.affine_product_identity", Ref::mat4_mul(affine, inverse), identity,
                       Tol::kMatrixInvertResidualAbs, Tol::kMatrixInvertRel);

        // 通用（非仿射）4x4 求逆走通用分支
        Mat4 general = affine;
        general(3, 0) = 0.25f;
        general(3, 1) = -0.5f;
        Mat4 general_inverse{};
        const bool general_ok = general.invert(general_inverse);
        Mat4 general_reference{};
        Ref::mat4_invert(general, general_reference);
        ExpectTrue(prefix, "matrix.invert.general_ok", general_ok, "末行非 (0,0,0,1) 走通用分支且可逆");
        ExpectMat4Near(prefix, "matrix.invert.general_matches_reference", general_inverse, general_reference,
                       Tol::kMatrixInvertResidualAbs, Tol::kMatrixInvertRel);

        // 奇异矩阵：失败不修改 out；inverted() 返回零矩阵
        Mat4 singular{};
        singular(0, 0) = 1.0f;
        singular(1, 1) = 1.0f;
        Mat4 sentinel = Mat4::identity();
        sentinel(0, 3) = 5.0f;
        const Mat4 sentinel_copy = sentinel;
        ExpectTrue(prefix, "matrix.invert.singular_fails_unmodified", !singular.invert(sentinel) && sentinel == sentinel_copy,
                   "奇异矩阵返回 false 且不修改 out");
        ExpectTrue(prefix, "matrix.inverted.singular_zero", singular.inverted() == Mat4{}, "inverted() 奇异返回零矩阵");

        // 伴随矩阵恒等式 M * adjugate(M) == det(M) * I
        const Mat4 adjugate = affine.adjugate();
        const Mat4 adjugate_product = Ref::mat4_mul(affine, adjugate);
        const float determinant = affine.determinant();
        bool adjugate_ok = true;
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t col = 0; col < 4; ++col)
            {
                const float expected = (row == col) ? determinant : 0.0f;
                if (!CloseEnough(adjugate_product(row, col), expected, Tol::kMatrixAggregateAbs, Tol::kMatrixRel))
                {
                    adjugate_ok = false;
                }
            }
        }
        ExpectTrue(prefix, "matrix.adjugate.identity", adjugate_ok, "M * adjugate(M) == det(M) * I");
        // 余子式展开恒等式：沿第 0 行求和 a(0, j) * cofactor(0, j) == det(M)
        float cofactor_sum = 0.0f;
        for (std::size_t col = 0; col < 4; ++col)
        {
            cofactor_sum += affine(0, col) * affine.cofactor(0, col);
        }
        ExpectNear(prefix, "matrix.cofactor.laplace_row_zero", cofactor_sum, determinant, Tol::kMatrixAggregateAbs,
                   Tol::kMatrixRel);
        const float reference_trace = reference_affine(0, 0) + reference_affine(1, 1) + reference_affine(2, 2)
                                      + reference_affine(3, 3);
        ExpectNear(prefix, "matrix.trace.value", affine.trace(), reference_trace, Tol::kMatrixProductAbs, Tol::kMatrixRel);
        ExpectTrue(prefix, "matrix.transposed.round_trip", affine.transposed().transposed() == affine, "转置两次恢复");

        // 列正交化：成功与失败通道
        Mat3 skewed{ 2.0f, 0.2f, -0.1f, 0.4f, 3.0f, 0.3f, -0.2f, 0.1f, 4.0f };
        Mat3 orthonormal{};
        const bool orthonormal_ok = skewed.try_orthonormalize(orthonormal);
        ExpectTrue(prefix, "matrix.try_orthonormalize.ok", orthonormal_ok, "满秩矩阵列正交化成功");
        ExpectTrue(prefix, "matrix.try_orthonormalize.is_orthogonal", orthonormal.is_orthogonal(Tol::kInputOrthogonalEps),
                   "结果列两两正交且单位长度");
        Mat3 collinear{ 1.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
        Mat3 orthonormal_sentinel = Mat3::identity();
        ExpectTrue(prefix, "matrix.try_orthonormalize.collinear_fails",
                   !collinear.try_orthonormalize(orthonormal_sentinel) && orthonormal_sentinel == Mat3::identity(),
                   "线性相关列返回 false 且不修改 out");

        // 变换构造与点 / 方向 / 齐次变换
        ExpectMat4Near(prefix, "matrix.rotation_z", rotation_z_radians(0.37f), Ref::rotation_z4(0.37f), Tol::kMatrixRel,
                       Tol::kMatrixRel);
        const Mat4 axis_matrix = rotation_axis_angle(Vec3{ 0.0f, 0.0f, 2.0f }, 0.37f);
        ExpectMat4Near(prefix, "matrix.rotation_axis_angle", axis_matrix, Ref::rotation_z4(0.37f), Tol::kMatrixRel,
                       Tol::kMatrixRel);
        const Mat4 quaternion_matrix = rotation_quaternion(rotation);
        ExpectMat4Near(prefix, "matrix.rotation_quaternion", quaternion_matrix, Ref::quat_to_mat4(rotation), Tol::kMatrixRel,
                       Tol::kMatrixRel);
        ExpectMat4Near(prefix, "matrix.translation", translation_matrix, Ref::translation4(Vec3{ 1.5f, -2.5f, 0.75f }), Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectMat4Near(prefix, "matrix.scaling", scaling_matrix, Ref::scaling4(Vec3{ 2.0f, 3.0f, 4.0f }), Tol::kConstantExact, Tol::kExactZeroRel);

        const Pos3 point{ 1.25f, -0.5f, 2.0f };
        const Pos3 transformed = Ref::transform_point(affine, point);
        Pos3 transformed_out{};
        const bool transformed_ok = transform_point(affine, point, transformed_out);
        ExpectTrue(prefix, "matrix.transform_point.ok", transformed_ok, "仿射变换成功");
        ExpectNear(prefix, "matrix.transform_point.x", transformed_out.x(), Ref::transform_point(affine, point).x(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "matrix.transform_point.y", transformed_out.y(), Ref::transform_point(affine, point).y(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "matrix.transform_point.z", transformed_out.z(), Ref::transform_point(affine, point).z(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectTrue(prefix, "matrix.transform_point.value_form",
                   CloseEnough(transform_point(affine, point).y(), transformed.y(), Tol::kGeometryAbs, Tol::kGeometryRel),
                   "值返回重载与出参重载一致");
        const Vec3 direction_transformed = transform_direction(affine, Vec3{ 1.0f, 0.0f, -1.0f });
        const Vec3 direction_reference = Ref::transform_direction(affine, Vec3{ 1.0f, 0.0f, -1.0f });
        ExpectNear(prefix, "matrix.transform_direction.x", direction_transformed.x(), direction_reference.x(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "matrix.transform_direction.z", direction_transformed.z(), direction_reference.z(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        const Vec4 homogeneous_reference = Ref::transform_homogeneous(affine, Vec4{ 1.0f, 2.0f, 3.0f, 1.0f });
        const Vec4 homogeneous_actual = transform_homogeneous(affine, Vec4{ 1.0f, 2.0f, 3.0f, 1.0f });
        ExpectNear(prefix, "matrix.transform_homogeneous.w", homogeneous_actual.w(), homogeneous_reference.w(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);

        // 齐次退化：w == 0 的点变换失败且不修改 out；值返回 NaN
        Mat4 projected{};
        projected(0, 0) = 1.0f;
        projected(1, 1) = 1.0f;
        projected(2, 2) = 1.0f;
        projected(3, 3) = 0.0f;
        Pos3 degenerate_out{ 4.0f, 5.0f, 6.0f };
        ExpectTrue(prefix, "matrix.transform_point.degenerate_w_fails",
                   !transform_point(projected, point, degenerate_out) && degenerate_out.x() == 4.0f,
                   "|w| <= 阈值返回 false 且不修改 out");
        ExpectTrue(prefix, "matrix.transform_point.degenerate_w_value_nan",
                   std::isnan(transform_point(projected, point).x()), "值返回重载给出 NaN 分量");

        ExpectTrue(prefix, "matrix.is_affine.affine_true", is_affine(affine), "仿射矩阵判定为真");
        ExpectTrue(prefix, "matrix.is_affine.non_affine_false", !is_affine(general), "末行非 (0,0,0,1) 判定为假");
        ExpectTrue(prefix, "matrix.homogeneous_tolerance.match",
                   homogeneous_w_tolerance<float>() == kHomogeneousWTolerance, "模板阈值与 float 常量一致");

        // 法线矩阵与批量法线变换
        Mat3 normal_matrix{};
        const bool normal_ok = try_normal_matrix(affine, normal_matrix);
        ExpectTrue(prefix, "matrix.normal_matrix.ok", normal_ok, "可逆仿射矩阵的法线矩阵成功");
        const Mat3 normal_reference = Ref::normal_matrix(affine);
        const Vec3 normal_input{ 0.25f, -1.0f, 0.75f };
        const Vec3 normal_actual = transform_normal(normal_matrix, normal_input);
        const Vec3 normal_expected = Ref::mat3_vec(normal_reference, normal_input);
        ExpectNear(prefix, "matrix.normal_batch.x", normal_actual.x(), normal_expected.x(), Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        ExpectNear(prefix, "matrix.normal_batch.y", normal_actual.y(), normal_expected.y(), Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        Vec3 normal_from_matrix{};
        const bool normal_direct_ok = transform_normal(affine, normal_input, normal_from_matrix);
        ExpectTrue(prefix, "matrix.transform_normal.direct_ok", normal_direct_ok, "4x4 法线变换成功");
        ExpectNear(prefix, "matrix.transform_normal.direct_matches_batch", Ref::length3(normal_from_matrix - normal_actual),
                   0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        Mat3 normal_sentinel = Mat3::identity();
        ExpectTrue(prefix, "matrix.normal_matrix.singular_fails",
                   !try_normal_matrix(singular, normal_sentinel) && normal_sentinel == Mat3::identity(),
                   "奇异矩阵返回 false 且不修改 out");

        // TRS 复合与分解
        Trs<float> trs{};
        trs.translation = Vec3{ 1.5f, -2.5f, 0.75f };
        trs.rotation = rotation;
        trs.scale = Vec3{ 2.0f, 3.0f, 4.0f };
        const Mat4 composed = compose_trs(trs);
        ExpectMat4Near(prefix, "matrix.compose_trs.matches_reference", composed, affine, Tol::kMatrixChainAbs,
                       Tol::kMatrixRel);
        Trs<float> decomposed{};
        const bool decompose_ok = try_decompose_trs(composed, decomposed);
        ExpectTrue(prefix, "matrix.try_decompose_trs.ok", decompose_ok, "无剪切 R*S 矩阵分解成功");
        ExpectMat4Near(prefix, "matrix.try_decompose_trs.round_trip", compose_trs(decomposed), composed,
                       Tol::kMatrixProductAbs, Tol::kMatrixRel);
        ExpectNear(prefix, "matrix.try_decompose_trs.scale_x", decomposed.scale.x(), 2.0, Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        ExpectNear(prefix, "matrix.try_decompose_trs.scale_y", decomposed.scale.y(), 3.0, Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        ExpectNear(prefix, "matrix.try_decompose_trs.scale_z", decomposed.scale.z(), 4.0, Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        const Vec3 rotated_probe = decomposed.rotation.rotate(Vec3{ 0.3f, -0.5f, 0.75f });
        const Vec3 rotated_expected = Ref::qrotate(rotation, Vec3{ 0.3f, -0.5f, 0.75f });
        ExpectNear(prefix, "matrix.try_decompose_trs.rotation", Ref::length3(rotated_probe - rotated_expected), 0.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);

        // 反射约定：det < 0 时 scale.x 取负、scale.y/z 非负
        Trs<float> mirrored{};
        mirrored.translation = Vec3{ 0.0f, 0.0f, 0.0f };
        mirrored.rotation = Quat::identity();
        mirrored.scale = Vec3{ -2.0f, 3.0f, 4.0f };
        Trs<float> mirrored_decomposed{};
        const bool mirrored_ok = try_decompose_trs(compose_trs(mirrored), mirrored_decomposed);
        ExpectTrue(prefix, "matrix.try_decompose_trs.mirror_ok", mirrored_ok, "负缩放矩阵分解成功");
        ExpectTrue(prefix, "matrix.try_decompose_trs.mirror_scale_sign",
                   mirrored_decomposed.scale.x() < 0.0f && mirrored_decomposed.scale.y() >= 0.0f
                       && mirrored_decomposed.scale.z() >= 0.0f,
                   "反射统一归入 scale.x 符号，scale.y/z 非负");

        // 分解失败通道：剪切 / 非仿射 / 零列，失败不修改 out
        Mat4 shear = affine;
        shear(0, 1) += 0.75f;
        Trs<float> decompose_sentinel{};
        decompose_sentinel.translation = Vec3{ 9.0f, 9.0f, 9.0f };
        ExpectTrue(prefix, "matrix.try_decompose_trs.shear_fails",
                   !try_decompose_trs(shear, decompose_sentinel) && decompose_sentinel.translation == Vec3{ 9.0f, 9.0f, 9.0f },
                   "含剪切返回 false 且不修改 out");
        Mat4 zero_column = affine;
        zero_column(0, 0) = 0.0f;
        zero_column(1, 0) = 0.0f;
        zero_column(2, 0) = 0.0f;
        ExpectTrue(prefix, "matrix.try_decompose_trs.zero_column_fails", !try_decompose_trs(zero_column, decompose_sentinel),
                   "零列返回 false");
        ExpectTrue(prefix, "matrix.try_decompose_trs.non_affine_fails", !try_decompose_trs(general, decompose_sentinel),
                   "非仿射矩阵返回 false");
        Mat4 nan_matrix = affine;
        nan_matrix(0, 0) = std::numeric_limits<float>::quiet_NaN();
        ExpectTrue(prefix, "matrix.try_decompose_trs.nan_fails", !try_decompose_trs(nan_matrix, decompose_sentinel),
                   "非有限元素返回 false");

        // 2D 仿射
        const Mat3 translation2d = translation_2d(Vec2{ 1.5f, -0.5f });
        const Mat3 rotation2d = rotation_2d_radians(0.6f);
        const Mat3 scaling2d = scaling_2d(Vec2{ 2.0f, 0.5f });
        const Mat3 affine2d = translation2d * (rotation2d * scaling2d);
        const Mat3 reference_2d = Ref::mat3_mul(Ref::translation_2d(Vec2{ 1.5f, -0.5f }),
                                                Ref::mat3_mul(Ref::rotation_2d(0.6f), Ref::scaling_2d(Vec2{ 2.0f, 0.5f })));
        bool affine_2d_ok = true;
        for (std::size_t index = 0; index < 9; ++index)
        {
            if (!CloseEnough(affine2d.data()[index], reference_2d.data()[index], Tol::kMatrixChainAbs, Tol::kMatrixRel))
            {
                affine_2d_ok = false;
            }
        }
        ExpectTrue(prefix, "matrix.affine_2d.matches_reference", affine_2d_ok, "2D 仿射组合与独立参考实现一致");
        const Pos2 point2d{ 0.75f, -1.25f };
        const Pos2 transformed2d = transform_point(affine2d, point2d);
        const Pos2 expected2d = Ref::transform_point_2d(reference_2d, point2d);
        ExpectNear(prefix, "matrix.transform_point_2d.x", transformed2d.x(), expected2d.x(), Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        ExpectNear(prefix, "matrix.transform_point_2d.y", transformed2d.y(), expected2d.y(), Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        const Vec2 direction2d = transform_direction(affine2d, Vec2{ 1.0f, 0.5f });
        ExpectNear(prefix, "matrix.transform_direction_2d.x", direction2d.x(), Ref::transform_direction_2d(affine2d, Vec2{ 1.0f, 0.5f }).x(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        Pos2 degenerate2d{ 3.0f, 4.0f };
        Mat3 projective2d{ 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        ExpectTrue(prefix, "matrix.transform_point_2d.degenerate_w_fails",
                   !transform_point(projective2d, point2d, degenerate2d) && degenerate2d.x() == 3.0f,
                   "2D 齐次退化返回 false 且不修改 out");
    }

    // ============================================================ 4. 四元数
    template <typename Ref, typename Tol>
    void CheckQuaternion(std::string_view prefix)
    {
        using namespace ID::Math;
        MathPseudoRandom random(0x51D00003u);

        // from_axis_angle / rotate / to_matrix3 对独立参考实现
        const Vec3 axis = Vec3{ 0.3f, -0.8f, 0.5f };
        const float angle = 1.234f;
        const Quat q = Quat::from_axis_angle(axis, angle);
        const Quat q_reference = Ref::q_from_axis_angle(axis, angle);
        const Vec3 probe{ 0.5f, -1.25f, 2.0f };
        const Vec3 rotated = q.rotate(probe);
        const Vec3 rotated_reference = Ref::qrotate(q_reference, probe);
        ExpectNear(prefix, "quat.from_axis_angle.rotate.x", rotated.x(), rotated_reference.x(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_axis_angle.rotate.y", rotated.y(), rotated_reference.y(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_axis_angle.rotate.z", rotated.z(), rotated_reference.z(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_axis_angle.w", q.w(), q_reference.w(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Mat3 rotation_matrix = q.to_matrix3();
        const Mat3 rotation_reference = Ref::qmat3(q_reference);
        bool matrix_ok = true;
        for (std::size_t index = 0; index < 9; ++index)
        {
            if (!CloseEnough(rotation_matrix.data()[index], rotation_reference.data()[index], Tol::kQuaternionAbs, Tol::kExactZeroRel))
            {
                matrix_ok = false;
            }
        }
        ExpectTrue(prefix, "quat.to_matrix3.matches_reference", matrix_ok, "to_matrix3 与独立参考实现一致");

        // Hamilton 积与共轭 / 逆
        const Quat qa = Quat::from_axis_angle(Vec3{ 1.0f, 0.0f, 0.0f }, 0.4f);
        const Quat qb = Quat::from_axis_angle(Vec3{ 0.0f, 1.0f, 0.0f }, -0.9f);
        const Quat product = qa * qb;
        const Quat product_reference = Ref::qmul(qa, qb);
        ExpectNear(prefix, "quat.mul.x", product.x(), product_reference.x(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.mul.w", product.w(), product_reference.w(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Vec3 product_rotated = product.rotate(probe);
        const Vec3 sequential_rotated = qa.rotate(qb.rotate(probe));
        ExpectNear(prefix, "quat.mul.order_first_rhs", Ref::length3(product_rotated - sequential_rotated), 0.0,
                   Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Quat identity_round_trip = qa * qa.conjugate();
        ExpectNear(prefix, "quat.conjugate.identity", Ref::length3(identity_round_trip.imaginary()), 0.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.conjugate.identity_w", identity_round_trip.w(), 1.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);

        // 固定种子随机多尺度输入（≈1 / 1e-3 / 1e3）：Hamilton 积与旋转对独立参考实现
        const float quaternion_random_scales[] = { 1.0f, 1.0e-3f, 1.0e3f };
        for (std::size_t scale_index = 0; scale_index < 3; ++scale_index)
        {
            const float random_scale = quaternion_random_scales[scale_index];
            const std::string random_tag = std::to_string(scale_index);
            for (int random_sample = 0; random_sample < 2; ++random_sample)
            {
                const Quat first_unit = Quat::from_axis_angle(Vec3{ 0.3f, -0.8f, 0.5f }, random.NextUnit() * kPi<float>);
                const Quat second_unit = Quat::from_axis_angle(Vec3{ 0.0f, 1.0f, 0.0f }, random.NextUnit() * kPi<float>);
                const Quat random_first{ first_unit.x() * random_scale, first_unit.y() * random_scale,
                                         first_unit.z() * random_scale, first_unit.w() * random_scale };
                const Quat random_second{ second_unit.x() * random_scale, second_unit.y() * random_scale,
                                          second_unit.z() * random_scale, second_unit.w() * random_scale };
                const Quat random_product = random_first * random_second;
                const Quat random_reference = Ref::qmul(random_first, random_second);
                ExpectNear(prefix, "quat.mul.random.x." + random_tag + "." + std::to_string(random_sample),
                           random_product.x(), random_reference.x(), Tol::kQuaternionAbs * random_scale * random_scale,
                           Tol::kQuaternionAbs);
                ExpectNear(prefix, "quat.mul.random.w." + random_tag + "." + std::to_string(random_sample),
                           random_product.w(), random_reference.w(), Tol::kQuaternionAbs * random_scale * random_scale,
                           Tol::kQuaternionAbs);
                const Vec3 random_rotated = random_first.rotate(probe);
                const Vec3 random_rotated_reference = Ref::qrotate(random_first, probe);
                ExpectNear(prefix, "quat.rotate.random.z." + random_tag + "." + std::to_string(random_sample),
                           random_rotated.z(), random_rotated_reference.z(),
                           Tol::kQuaternionAbs * random_scale * random_scale, Tol::kQuaternionAbs);
            }
        }

        // 欧拉角：与独立参考实现一致；万向锁附近用旋转重建核对
        const float euler_x = 0.35f, euler_y = -0.9f, euler_z = 1.1f;
        const Quat from_euler = Quat::from_euler_xyz(euler_x, euler_y, euler_z);
        const Vec3 euler_rotated = from_euler.rotate(probe);
        const Vec3 euler_reference = Ref::qrotate(Ref::q_from_euler_xyz(euler_x, euler_y, euler_z), probe);
        ExpectNear(prefix, "quat.from_euler_xyz.x", euler_rotated.x(), euler_reference.x(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_euler_xyz.y", euler_rotated.y(), euler_reference.y(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_euler_xyz.z", euler_rotated.z(), euler_reference.z(), Tol::kQuaternionAbs, Tol::kExactZeroRel);

        const EulerAngles<float> extracted = from_euler.to_euler_xyz();
        const Quat reconstructed = Quat::from_euler_xyz(extracted.x, extracted.y, extracted.z);
        ExpectNear(prefix, "quat.to_euler_xyz.round_trip", Ref::length3(reconstructed.rotate(probe) - euler_rotated), 0.0,
                   Tol::kAngleAbs, Tol::kExactZeroRel);

        // 万向锁附近（pitch = π/2 - 1e-5）：角度有限，重建的旋转与原旋转一致
        const float near_lock_pitch = kHalfPi<float> - 1.0e-5f;
        const Quat lock_quat = Quat::from_euler_xyz(0.7f, near_lock_pitch, -0.4f);
        const EulerAngles<float> lock_euler = lock_quat.to_euler_xyz();
        ExpectTrue(prefix, "quat.to_euler_xyz.near_gimbal_finite",
                   is_finite(lock_euler.x) && is_finite(lock_euler.y) && is_finite(lock_euler.z),
                   "万向锁附近三个角必须有限");
        const Quat lock_reconstructed = Quat::from_euler_xyz(lock_euler.x, lock_euler.y, lock_euler.z);
        ExpectNear(prefix, "quat.to_euler_xyz.near_gimbal_reconstruct",
                   Ref::length3(lock_reconstructed.rotate(probe) - lock_quat.rotate(probe)), 0.0, Tol::kAngleAbs, Tol::kExactZeroRel);
        const EulerAngles<float> exact_lock = Quat::from_euler_xyz(0.0f, kHalfPi<float>, 0.0f).to_euler_xyz();
        ExpectNear(prefix, "quat.to_euler_xyz.gimbal_lock_pitch", exact_lock.y, kHalfPi<float>, Tol::kAngleAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.to_euler_xyz.gimbal_lock_yaw_zero", exact_lock.z, 0.0, Tol::kAngleAbs, Tol::kExactZeroRel);

        // from_matrix3 / from_matrix4 往返
        const Quat from_matrix = Quat::from_matrix3(q.to_matrix3());
        ExpectNear(prefix, "quat.from_matrix3.round_trip", Ref::length3(from_matrix.rotate(probe) - rotated), 0.0,
                   Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Quat from_matrix4 = Quat::from_matrix4(rotation_quaternion(q));
        ExpectNear(prefix, "quat.from_matrix4.round_trip", Ref::length3(from_matrix4.rotate(probe) - rotated), 0.0,
                   Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Quat matrix_nan = Quat::from_matrix3(Mat3{ std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 0.0f, 1.0f,
                                                         0.0f, 0.0f, 0.0f, 1.0f });
        ExpectTrue(prefix, "quat.from_matrix3.nan", std::isnan(matrix_nan.w()), "非有限输入返回 NaN 四元数");

        // from_to：常规 / 同向 / 反向
        const Vec3 from_direction = Ref::normalize3(Vec3{ 0.3f, 0.9f, -0.25f });
        const Vec3 to_direction = Ref::normalize3(Vec3{ -0.6f, 0.1f, 0.8f });
        const Quat shortest = Quat::from_to(from_direction, to_direction);
        const Vec3 mapped = shortest.rotate(from_direction);
        ExpectNear(prefix, "quat.from_to.direction.x", mapped.x(), to_direction.x(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_to.direction.y", mapped.y(), to_direction.y(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_to.direction.z", mapped.z(), to_direction.z(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_to.same_is_identity", Ref::quat_dot(Quat::from_to(from_direction, from_direction), Quat::identity()),
                   1.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Vec3 opposite_from{ 1.0f, 0.0f, 0.0f };
        const Vec3 opposite_to{ -1.0f, 0.0f, 0.0f };
        const Quat opposite = Quat::from_to(opposite_from, opposite_to);
        const Vec3 opposite_mapped = opposite.rotate(opposite_from);
        ExpectNear(prefix, "quat.from_to.opposite.x", opposite_mapped.x(), -1.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.from_to.opposite_imaginary_norm", opposite.imaginary().length(), 1.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "quat.from_to.zero_nan", std::isnan(Quat::from_to(Vec3{}, to_direction).w()),
                   "零方向返回 NaN 四元数");

        // slerp：端点精确、最短路径、|angle| ≈ π、非有限退化
        const Quat slerp_from = Quat::from_axis_angle(Vec3{ 0.0f, 0.0f, 1.0f }, 0.3f);
        const Quat slerp_to = Quat::from_axis_angle(Vec3{ 1.0f, 0.0f, 0.0f }, -1.2f);
        ExpectTrue(prefix, "quat.slerp.t0_exact", Quat::slerp(slerp_from, slerp_to, 0.0f) == slerp_from,
                   "t == 0 精确返回 from");
        const Quat slerp_end = Quat::slerp(slerp_from, slerp_to, 1.0f);
        const Quat slerp_end_reference = Ref::q_slerp(slerp_from, slerp_to, 1.0f);
        ExpectNear(prefix, "quat.slerp.t1_matches_reference", Ref::quat_dot(slerp_end, slerp_end_reference), 1.0,
                   Tol::kSlerpAbs, Tol::kExactZeroRel);
        const Quat slerp_mid = Quat::slerp(slerp_from, slerp_to, 0.35f);
        const Quat slerp_mid_reference = Ref::q_slerp(slerp_from, slerp_to, 0.35f);
        const float sign = Ref::quat_dot(slerp_mid, slerp_mid_reference) >= 0.0f ? 1.0f : -1.0f;
        ExpectNear(prefix, "quat.slerp.mid", Ref::length3((slerp_mid * sign).imaginary() - slerp_mid_reference.imaginary()),
                   0.0, Tol::kSlerpAbs, Tol::kExactZeroRel);
        const Quat slerp_negated = slerp_from * -1.0f;
        const Quat antipodal_end = Quat::slerp(slerp_from, slerp_negated, 1.0f);
        ExpectNear(prefix, "quat.slerp.antipodal_shortest_path", Ref::quat_dot(antipodal_end, slerp_from), 1.0,
                   Tol::kSlerpAbs, Tol::kExactZeroRel);
        const Quat slerp_unstable = Quat::slerp(slerp_from, Quat{ std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 1.0f },
                                                0.5f);
        ExpectTrue(prefix, "quat.slerp.non_finite", std::isnan(slerp_unstable.w()) || std::isnan(slerp_unstable.x()),
                   "非有限输入返回 NaN 分量");
        const Quat nlerp_mid = Quat::nlerp(slerp_from, slerp_to, 0.5f);
        ExpectNear(prefix, "quat.nlerp.unit_length", Ref::quat_dot(nlerp_mid, nlerp_mid), 1.0, Tol::kSlerpAbs, Tol::kExactZeroRel);

        // exp / log（主分支）
        const Vec3 rotation_vector{ 0.3f, -0.4f, 0.2f };
        const Quat pure{ rotation_vector, 0.0f };
        const Quat exp_pure = pure.exp();
        const Quat exp_reference = Ref::q_exp(pure);
        ExpectNear(prefix, "quat.exp.matches_reference", Ref::quat_dot(exp_pure, exp_reference), 1.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Quat log_exp = exp_pure.log();
        ExpectNear(prefix, "quat.log.exp_round_trip.x", log_exp.x(), rotation_vector.x(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.log.exp_round_trip.y", log_exp.y(), rotation_vector.y(), Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "quat.log.identity_zero", Quat::identity().log() == Quat{ 0.0f, 0.0f, 0.0f, 0.0f },
                   "零旋转 log 为零四元数");
        const Quat half_turn = Quat{ 0.0f, 0.0f, 0.0f, -1.0f };
        const Quat half_turn_log = half_turn.log();
        ExpectNear(prefix, "quat.log.half_turn_angle", Ref::length3(half_turn_log.imaginary()), kPi<float>, Tol::kAngleAbs, Tol::kExactZeroRel);
        ExpectNaN(prefix, "quat.log.zero_nan", Quat{ 0.0f, 0.0f, 0.0f, 0.0f }.log().w(), "零四元数 log 返回 NaN");
        ExpectNaN(prefix, "quat.exp.non_finite", Quat{ std::numeric_limits<float>::infinity(), 0.0f, 0.0f, 0.0f }.exp().x(),
                  "非有限输入 exp 返回 NaN");

        // 轴角表示
        const AxisAngle<float> axis_angle = q.to_axis_angle();
        ExpectNear(prefix, "quat.to_axis_angle.angle", axis_angle.angle, angle, Tol::kAngleAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.to_axis_angle.axis", Ref::length3(axis_angle.axis - Ref::normalize3(axis)), 0.0,
                   Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const AxisAngle<float> identity_angle = Quat::identity().to_axis_angle();
        ExpectTrue(prefix, "quat.to_axis_angle.identity_axis", identity_angle.axis == Vec3{ 0.0f, 0.0f, 1.0f }
                                                                  && identity_angle.angle == 0.0f,
                   "零旋转约定轴 (0,0,1)、角 0");
        const Quat negative_real{ Ref::normalize3(axis) * 0.7071f, -0.7071f };
        ExpectNear(prefix, "quat.to_axis_angle.angle_nonnegative", negative_real.to_axis_angle().angle, kHalfPi<float>,
                   Tol::kAngleAbs, Tol::kExactZeroRel);

        // twist-swing：常规、奇异（w == 0）、容差带内（w != 0）、零轴 / 零四元数
        const Vec3 twist_axis = Ref::normalize3(Vec3{ 0.0f, 0.0f, 1.0f });
        const Quat twist_source = Quat::from_axis_angle(Ref::normalize3(Vec3{ 1.0f, 1.0f, 1.0f }), 0.9f);
        const TwistSwing<float> split = twist_source.twist_swing(twist_axis);
        const Quat rejoined = Ref::qmul(split.swing, split.twist);
        const float sign_split = Ref::quat_dot(rejoined, twist_source) >= 0.0f ? 1.0f : -1.0f;
        ExpectNear(prefix, "quat.twist_swing.recompose", Ref::length3((rejoined * sign_split).imaginary() - twist_source.imaginary()),
                   0.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.twist_swing.twist_parallel", Ref::length3(Ref::cross3(split.twist.imaginary(), twist_axis)),
                   0.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Quat singular_source{ 0.0f, 1.0f, 0.0f, 0.0f };
        const TwistSwing<float> singular_split = singular_source.twist_swing(Vec3{ 0.0f, 0.0f, 1.0f });
        ExpectTrue(prefix, "quat.twist_swing.singular_w_zero_fallback",
                   singular_split.twist == Quat::identity() && singular_split.swing == singular_source,
                   "w == 0 且投影退化时约定 twist = identity、swing = q（可观察回退）");
        const Quat tolerance_band_source{ 0.7071f, 0.0f, 0.0f, 1.0e-8f };
        const TwistSwing<float> tolerance_band_split = tolerance_band_source.twist_swing(Vec3{ 0.0f, 0.0f, 1.0f });
        ExpectTrue(prefix, "quat.twist_swing.tolerance_band_nan", std::isnan(tolerance_band_split.twist.x())
                                                                       && std::isnan(tolerance_band_split.swing.w()),
                   "w != 0 但投影落容差带内返回 NaN 分量");
        const TwistSwing<float> zero_axis_split = twist_source.twist_swing(Vec3{});
        ExpectTrue(prefix, "quat.twist_swing.zero_axis_nan", std::isnan(zero_axis_split.twist.w()), "零轴返回 NaN");
        const TwistSwing<float> zero_quat_split = Quat{ 0.0f, 0.0f, 0.0f, 0.0f }.twist_swing(twist_axis);
        ExpectTrue(prefix, "quat.twist_swing.zero_quat_nan", std::isnan(zero_quat_split.swing.w()), "零四元数返回 NaN");

        // 零安全入口与失败语义
        Quat sentinel{ 0.5f, 0.5f, 0.5f, 0.5f };
        const Quat zero_quat{ 0.0f, 0.0f, 0.0f, 0.0f };
        ExpectTrue(prefix, "quat.try_normalize.zero_fails", !zero_quat.try_normalized(sentinel) && sentinel.w() == 0.5f,
                   "零四元数返回 false 且不修改 out");
        const Quat overflow_quat{ 1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f };
        ExpectTrue(prefix, "quat.try_normalize.overflow_fails", !overflow_quat.try_normalized(sentinel) && sentinel.w() == 0.5f,
                   "长度平方溢出为 inf 返回 false 且不修改 out（接口版本 8 收敛）");
        ExpectTrue(prefix, "quat.try_inverted.zero_fails", !zero_quat.try_inverted(sentinel) && sentinel.w() == 0.5f,
                   "零四元数求逆返回 false 且不修改 out");
        const Quat overflow_inverse{ 1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f };
        Quat overflow_inverse_out{ 0.25f, 0.25f, 0.25f, 0.25f };
        ExpectTrue(prefix, "quat.try_inverted.overflow_documented_behaviour",
                   overflow_inverse.try_inverted(overflow_inverse_out) && overflow_inverse_out == Quat{ 0.0f, 0.0f, 0.0f, 0.0f },
                   "已知限制（README §7.5）：长度平方溢出时 try_inverted 返回 true 并写出零四元数");
        Quat axis_angle_out{ 0.25f, 0.25f, 0.25f, 0.25f };
        ExpectTrue(prefix, "quat.try_from_axis_angle.zero_axis_fails",
                   !Quat::try_from_axis_angle(Vec3{}, 1.0f, axis_angle_out) && axis_angle_out.w() == 0.25f,
                   "零轴返回 false 且不修改 out");
        ExpectTrue(prefix, "quat.try_from_axis_angle.nan_angle_fails",
                   !Quat::try_from_axis_angle(axis, std::numeric_limits<float>::quiet_NaN(), axis_angle_out),
                   "非有限角度返回 false");
        ExpectTrue(prefix, "quat.try_normalize.in_place", (Quat{ 0.0f, 0.0f, 0.0f, 2.0f }).try_normalize(),
                   "非零四元数就地单位化成功");
        ExpectTrue(prefix, "quat.normalized.zero_nan", std::isnan(zero_quat.normalized().w()), "零四元数单位化产生 NaN");
        ExpectNaN(prefix, "quat.angle_between.zero", Quat::angle_between(zero_quat, Quat::identity()), "零四元数");
        const Quat half_radian_turn = Quat::from_axis_angle(Vec3{ 0.0f, 0.0f, 1.0f }, 0.5f);
        ExpectNear(prefix, "quat.angle_between.half_radian", Quat::angle_between(Quat::identity(), half_radian_turn), 0.5f,
                   Tol::kAngleAbs, Tol::kExactZeroRel);
        const Quat half_turn_quat = Quat::from_axis_angle(Vec3{ 0.0f, 0.0f, 1.0f }, kPi<float>);
        ExpectNear(prefix, "quat.angle_between.half_turn", Quat::angle_between(Quat::identity(), half_turn_quat), kPi<float>,
                   Tol::kAngleAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "quat.angle_between.antipodal_zero", Quat::angle_between(Quat::identity(), Quat{ 0.0f, 0.0f, 0.0f, -1.0f }),
                   0.0, Tol::kAngleAbs, Tol::kExactZeroRel);
    }

    // ============================================================ 5. 点与标架
    template <typename Ref, typename Tol>
    void CheckPositionCoordinate(std::string_view prefix)
    {
        using namespace ID::Math;
        const Pos2 a2{ 1.0f, -2.0f };
        const Pos2 b2{ 4.0f, 2.0f };
        ExpectNear(prefix, "position2d.distance", distance(a2, b2), Ref::dist_pos2(a2, b2), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "position2d.distance_squared", distance_squared(a2, b2), 25.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Vec2 delta2 = b2 - a2;
        ExpectTrue(prefix, "position2d.sub_is_vector", delta2 == Vec2{ 3.0f, 4.0f }, "点 − 点 = 向量");
        ExpectTrue(prefix, "position2d.add_displacement", SamePos2(a2 + delta2, b2), "点 + 位移 = 点");
        ExpectNear(prefix, "position2d.scalar_literal", (a2 * 2).x(), 2.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "position2d.lerp_half", lerp(a2, b2, 0.5).y(), 0.0, Tol::kArithmeticAbs, Tol::kExactZeroRel);

        const Pos3 a3{ 1.0f, -2.0f, 3.0f };
        const Pos3 b3{ 4.0f, 2.0f, -1.0f };
        ExpectNear(prefix, "position3d.distance", distance(a3, b3), Ref::dist_pos3(a3, b3), Tol::kGeometryAbs, Tol::kGeometryRel);
        const Pos3 lerped3 = lerp(a3, b3, 0.25f);
        const Pos3 lerped_reference = Ref::lerp_pos3(a3, b3, 0.25f);
        ExpectNear(prefix, "position3d.lerp.x", lerped3.x(), lerped_reference.x(), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectTrue(prefix, "position3d.projection.xy", SamePos2(a3.xy(), Geometry2D::Position{ 1.0f, -2.0f }), "xy() 取 (x, y)");
        ExpectTrue(prefix, "position3d.projection.xz", SamePos2(a3.xz(), Geometry2D::Position{ 1.0f, 3.0f }), "xz() 取 (x, z)");
        ExpectTrue(prefix, "position3d.projection.yz", SamePos2(a3.yz(), Geometry2D::Position{ -2.0f, 3.0f }), "yz() 取 (y, z)");
        const Pos3 from_2d{ a3.xy(), 7.0f };
        ExpectTrue(prefix, "position3d.from_2d_and_z", SamePos3(from_2d, Pos3{ 1.0f, -2.0f, 7.0f }), "2D 位置 + z 构造");

        // 标架：构造族
        const Quat orientation = Quat::from_axis_angle(Ref::normalize3(Vec3{ 1.0f, 0.5f, -0.5f }), 1.1f);
        const Coordinate frame{ Pos3{ 2.0f, -1.0f, 0.5f }, orientation };
        const Coordinate identity_frame = Coordinate::identity();
        ExpectTrue(prefix, "coordinate.identity", SamePos3(identity_frame.origin(), Pos3{}) && identity_frame.orientation() == Quat::identity(),
                   "默认标架为单位标架");
        ExpectTrue(prefix, "coordinate.constructor_normalizes", CloseEnough(frame.orientation().w(), orientation.w(), Tol::kNormalizeAbs, Tol::kExactZeroRel),
                   "构造就地归一化朝向");
        const Coordinate from_euler = Coordinate::from_euler_xyz(Pos3{ 1.0f, 2.0f, 3.0f }, 0.3f, -0.4f, 0.5f);
        const Vec3 euler_probe{ 0.4f, -0.2f, 0.9f };
        ExpectNear(prefix, "coordinate.from_euler_xyz.direction",
                   Ref::length3(from_euler.to_parent(euler_probe)
                                - Ref::coord_to_parent_dir(Coordinate{ Pos3{ 1.0f, 2.0f, 3.0f },
                                                                       Ref::q_from_euler_xyz(0.3f, -0.4f, 0.5f) },
                                                           euler_probe)),
                   0.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        Coordinate axis_frame_out{};
        ExpectTrue(prefix, "coordinate.try_from_axis_angle.ok",
                   Coordinate::try_from_axis_angle(Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f }, 0.5f, axis_frame_out),
                   "零安全轴角构造成功");
        Coordinate axis_sentinel{};
        axis_sentinel.set_origin(Pos3{ 9.0f, 9.0f, 9.0f });
        ExpectTrue(prefix, "coordinate.try_from_axis_angle.zero_axis_fails",
                   !Coordinate::try_from_axis_angle(Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{}, 0.5f, axis_sentinel)
                       && SamePos3(axis_sentinel.origin(), Pos3{ 9.0f, 9.0f, 9.0f }),
                   "零轴返回 false 且不修改 out");

        // 三轴基：右手基成功、左手基拒绝
        Coordinate from_axes{};
        ExpectTrue(prefix, "coordinate.try_from_axes.right_handed",
                   Coordinate::try_from_axes(Pos3{}, Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                             from_axes),
                   "右手基构造成功");
        ExpectNear(prefix, "coordinate.try_from_axes.identity_orientation", from_axes.orientation().w(), 1.0,
                   Tol::kQuaternionAbs, Tol::kExactZeroRel);
        Coordinate left_handed{};
        ExpectTrue(prefix, "coordinate.try_from_axes.left_handed_rejected",
                   !Coordinate::try_from_axes(Pos3{}, Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, -1.0f },
                                               left_handed),
                   "左手基（z·(x×y) < 0）返回 false");
        ExpectTrue(prefix, "coordinate.try_from_axes.parallel_rejected",
                   !Coordinate::try_from_axes(Pos3{}, Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 2.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                               left_handed),
                   "x 与 y 平行导致 Gram–Schmidt 退化，返回 false");

        // forward / up：常规、平行、极小模长（长度平方下溢）、近阈值
        Coordinate forward_frame{};
        ExpectTrue(prefix, "coordinate.try_from_forward_up.ok",
                   Coordinate::try_from_forward_up(Pos3{}, Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 1.0f, 0.2f }, forward_frame),
                   "常规 forward / up 构造成功");
        const Vec3 forward_mapped = forward_frame.to_parent(Vec3{ 0.0f, 0.0f, 1.0f });
        ExpectNear(prefix, "coordinate.try_from_forward_up.forward_exact", Ref::length3(forward_mapped - Vec3{ 0.0f, 0.0f, 1.0f }),
                   0.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);
        const Vec3 up_mapped = forward_frame.to_parent(Vec3{ 0.0f, 1.0f, 0.0f });
        ExpectNear(prefix, "coordinate.try_from_forward_up.up_orthogonal", Ref::dot3(up_mapped, Vec3{ 0.0f, 0.0f, 1.0f }), 0.0,
                   Tol::kQuaternionAbs, Tol::kExactZeroRel);
        Coordinate forward_sentinel{};
        forward_sentinel.set_origin(Pos3{ 5.0f, 5.0f, 5.0f });
        ExpectTrue(prefix, "coordinate.try_from_forward_up.parallel_fails",
                   !Coordinate::try_from_forward_up(Pos3{}, Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, 1.0f }, forward_sentinel)
                       && SamePos3(forward_sentinel.origin(), Pos3{ 5.0f, 5.0f, 5.0f }),
                   "平行输入返回 false 且不修改 out");
        ExpectTrue(prefix, "coordinate.try_from_forward_up.tiny_magnitude_fails",
                   !Coordinate::try_from_forward_up(Pos3{}, Vec3{ 1.0e-25f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, forward_sentinel),
                   "模长小到长度平方下溢为 0 的输入按零向量失败");
        ExpectTrue(prefix, "coordinate.try_from_forward_up.near_parallel_fails",
                   !Coordinate::try_from_forward_up(Pos3{}, Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 1.0e-8f, 1.0f }, forward_sentinel),
                   "夹角过小（单位化后叉积退化）返回 false");

        // mirrored：z 取反、四元数 (-x, -y, z, w)
        const Coordinate mirrored = frame.mirrored();
        ExpectNear(prefix, "coordinate.mirrored.origin_z", mirrored.origin().z(), -frame.origin().z(), Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "coordinate.mirrored.orientation_x", mirrored.orientation().x(), -frame.orientation().x(), Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "coordinate.mirrored.orientation_y", mirrored.orientation().y(), -frame.orientation().y(), Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "coordinate.mirrored.orientation_z", mirrored.orientation().z(), frame.orientation().z(), Tol::kConstantExact, Tol::kExactZeroRel);

        // 点 / 方向往返与组合
        const Pos3 local_point{ 0.75f, -1.5f, 2.25f };
        const Pos3 parent_point = frame.to_parent(local_point);
        const Pos3 parent_reference = Ref::coord_to_parent(frame, local_point);
        ExpectNear(prefix, "coordinate.to_parent.x", parent_point.x(), parent_reference.x(), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "coordinate.to_parent.z", parent_point.z(), parent_reference.z(), Tol::kGeometryAbs, Tol::kGeometryRel);
        const Pos3 local_round_trip = frame.to_local(parent_point);
        ExpectNear(prefix, "coordinate.to_local.round_trip", Ref::length3(local_round_trip.underlying() - local_point.underlying()),
                   0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Vec3 local_direction{ 0.25f, 0.5f, -0.75f };
        const Vec3 parent_direction = frame.to_parent(local_direction);
        ExpectNear(prefix, "coordinate.to_parent_direction.x", parent_direction.x(), Ref::coord_to_parent_dir(frame, local_direction).x(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        const Vec3 local_direction_round_trip = frame.to_local(parent_direction);
        ExpectNear(prefix, "coordinate.to_local_direction.round_trip",
                   Ref::length3(local_direction_round_trip - local_direction), 0.0, Tol::kQuaternionAbs, Tol::kExactZeroRel);

        const Coordinate other{ Pos3{ -0.5f, 2.0f, 1.0f }, Quat::from_axis_angle(Vec3{ 1.0f, 0.0f, 0.0f }, 0.6f) };
        const Coordinate composed = compose(frame, other);
        const Pos3 composed_point = composed.to_parent(local_point);
        const Pos3 composed_reference = Ref::coord_compose(frame, other).to_parent(local_point);
        ExpectNear(prefix, "coordinate.compose.x", composed_point.x(), Ref::coord_to_parent(Ref::coord_compose(frame, other), local_point).x(),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "coordinate.compose.z", composed_point.z(), composed_reference.z(), Tol::kGeometryAbs, Tol::kGeometryRel);
        const Coordinate relative = frame.relative_to(other);
        const Pos3 relative_point = other.to_parent(relative.to_parent(local_point));
        ExpectNear(prefix, "coordinate.relative_to.round_trip", Ref::length3(relative_point.underlying() - parent_point.underlying()),
                   0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Coordinate inverted = frame.inverted();
        const Pos3 inverted_point = inverted.to_parent(parent_point);
        ExpectNear(prefix, "coordinate.inverted.round_trip", Ref::length3(inverted_point.underlying() - local_point.underlying()), 0.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Coordinate half = lerp(identity_frame, frame, 0.5f);
        const Pos3 half_origin = half.origin();
        const Pos3 expected_half = Ref::lerp_pos3(Pos3{}, frame.origin(), 0.5f);
        ExpectNear(prefix, "coordinate.lerp.origin", Ref::length3(half_origin.underlying() - expected_half.underlying()), 0.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "coordinate.lerp.unit_orientation", Ref::quat_dot(half.orientation(), half.orientation()), 1.0,
                   Tol::kQuaternionAbs, Tol::kExactZeroRel);

        // to_matrix4 与 transform_point 一致
        const Mat4 frame_matrix = frame.to_matrix4();
        const Pos3 matrix_point = Ref::transform_point(frame_matrix, local_point);
        ExpectNear(prefix, "coordinate.to_matrix4.matches_to_parent", Ref::length3(matrix_point.underlying() - parent_point.underlying()),
                   0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
    }

    // ============================================================ 6. 图元：构造、查询、度量与拓扑
    template <typename Ref, typename Tol>
    void CheckPrimitives(std::string_view prefix)
    {
        using namespace ID::Math;
        // ---- AABB 3D
        const Aabb3MinMax box3{ Pos3{ -1.0f, 0.0f, 0.0f }, Pos3{ 1.0f, 2.0f, 2.0f } };
        const Aabb3Center box3_center = Geometry3D::convert_structure<Geometry3D::AABBDataStructure::MinMax,
                                                                     Geometry3D::AABBDataStructure::CenterAndHalfExtent>(box3);
        ExpectNear(prefix, "aabb3.convert_structure.center_x", box3_center.center.x(), 0.0, Tol::kArithmeticAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "aabb3.convert_structure.half_extent_y", box3_center.half_extent.y(), 1.0, Tol::kArithmeticAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "aabb3.volume", Geometry3D::volume(box3), 8.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "aabb3.surface_area", Geometry3D::surface_area(box3), 2.0 * (2.0 * 2.0 + 2.0 * 2.0 + 2.0 * 2.0),
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "aabb3.is_degenerate.valid", !Geometry3D::is_degenerate(box3), "min <= max 非退化");
        const Aabb3MinMax inverted_box{ Pos3{ 1.0f, 0.0f, 0.0f }, Pos3{ -1.0f, 1.0f, 1.0f } };
        ExpectTrue(prefix, "aabb3.is_degenerate.min_gt_max", Geometry3D::is_degenerate(inverted_box), "min > max 退化");
        ExpectTrue(prefix, "aabb3.contains.degenerate_false", !Geometry3D::contains(inverted_box, Pos3{ 0.0f, 0.5f, 0.5f }),
                   "退化 AABB 的 contains 返回 false");
        ExpectNaN(prefix, "aabb3.closest_point.degenerate_nan", Geometry3D::closest_point(inverted_box, Pos3{}).x(),
                  "退化 AABB 的数值查询返回 NaN");
        const Pos3 outside_point{ 3.0f, -2.0f, 5.0f };
        ExpectNear(prefix, "aabb3.distance_squared", Geometry3D::distance_squared(box3, outside_point),
                   Ref::aabb3_distance_sq(box3, outside_point), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "aabb3.distance", Geometry3D::distance(box3, outside_point),
                   std::sqrt(Ref::aabb3_distance_sq(box3, outside_point)), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectTrue(prefix, "aabb3.contains.inside", Geometry3D::contains(box3, Pos3{ 0.0f, 1.0f, 1.0f }), "内部点包含");
        ExpectTrue(prefix, "aabb3.contains.outside", !Geometry3D::contains(box3, outside_point), "外部点不包含");
        const Aabb3MinMax merged_box = Geometry3D::merged(box3, Aabb3MinMax{ Pos3{ 2.0f, 0.0f, 0.0f }, Pos3{ 3.0f, 1.0f, 1.0f } });
        ExpectNear(prefix, "aabb3.merged.max_x", merged_box.max.x(), 3.0, Tol::kConstantExact, Tol::kExactZeroRel);
        const Aabb3MinMax expanded_box = Geometry3D::expanded(box3, Vec3{ 0.5f, 0.5f, 0.5f });
        ExpectNear(prefix, "aabb3.expanded.min_x", expanded_box.min.x(), -1.5, Tol::kConstantExact, Tol::kExactZeroRel);
        const Pos3 corner_one = Geometry3D::corner(box3, 7);
        ExpectTrue(prefix, "aabb3.corner.index7", SamePos3(corner_one, Pos3{ 1.0f, 2.0f, 2.0f }), "corner(7) 为 (max, max, max)");
        const Pos3 points3[] = { Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 1.0f, -1.0f, 2.0f }, Pos3{ -2.0f, 0.5f, 0.25f } };
        const Aabb3MinMax from_points_box = Geometry3D::from_points(points3);
        ExpectNear(prefix, "aabb3.from_points.min_x", from_points_box.min.x(), -2.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectNear(prefix, "aabb3.from_points.max_z", from_points_box.max.z(), 2.0, Tol::kConstantExact, Tol::kExactZeroRel);

        // 旋转 45° 的 AABB：包围盒按 ±√2 * 特征长度 扩张
        const Mat4 rotate45 = rotation_z_radians(kQuarterPi<float>);
        const Aabb3MinMax rotated_box = Geometry3D::transformed(rotate45, Aabb3MinMax{ Pos3{ -1.0f, -1.0f, 0.0f }, Pos3{ 1.0f, 1.0f, 0.0f } });
        ExpectNear(prefix, "aabb3.transformed.rotated_max_x", rotated_box.max.x(), std::sqrt(2.0f), Tol::kGeometryAbs, Tol::kExactZeroRel);

        // ---- OBB 3D（CenterAndAxes，正交单位轴）
        const Quat obb_orientation = Quat::from_axis_angle(Ref::normalize3(Vec3{ 1.0f, 1.0f, 0.0f }), 0.6f);
        const Mat3 obb_rotation = obb_orientation.to_matrix3();
        const Obb3Axes obb{ Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{ obb_rotation(0, 0), obb_rotation(1, 0), obb_rotation(2, 0) },
                            Vec3{ obb_rotation(0, 1), obb_rotation(1, 1), obb_rotation(2, 1) },
                            Vec3{ obb_rotation(0, 2), obb_rotation(1, 2), obb_rotation(2, 2) }, Vec3{ 1.0f, 2.0f, 0.5f } };
        ExpectNear(prefix, "obb3.volume", Geometry3D::volume(obb), 8.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "obb3.surface_area", Geometry3D::surface_area(obb), 28.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Pos3 obb_outside = Ref::coord_to_parent(Coordinate{ obb.center, obb_orientation }, Pos3{ 2.0f, 3.0f, 0.0f });
        ExpectNear(prefix, "obb3.distance_squared", Geometry3D::distance_squared(obb, obb_outside),
                   Ref::obb3_distance_sq(obb, obb_outside), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectTrue(prefix, "obb3.contains.inside",
                   Geometry3D::contains(obb, Ref::coord_to_parent(Coordinate{ obb.center, obb_orientation }, Pos3{ 0.5f, 1.0f, 0.25f })),
                   "OBB 内部点包含");
        ExpectTrue(prefix, "obb3.contains.outside", !Geometry3D::contains(obb, obb_outside), "OBB 外部点不包含");
        ExpectTrue(prefix, "obb3.contains.matches_reference",
                   Geometry3D::contains(obb, Ref::coord_to_parent(Coordinate{ obb.center, obb_orientation }, Pos3{ 1.0f, 2.0f, 0.5f }))
                       == Ref::obb3_contains(obb, Ref::coord_to_parent(Coordinate{ obb.center, obb_orientation }, Pos3{ 1.0f, 2.0f, 0.5f })),
                   "contains 与独立参考实现一致");
        ExpectTrue(prefix, "obb3.is_degenerate.negative_extent",
                   Geometry3D::is_degenerate(Obb3Axes{ Pos3{}, Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f },
                                                      Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ -1.0f, 1.0f, 1.0f } }),
                   "负半尺寸判退化");

        // ---- Triangle（3D）：面积、相对退化判据、最近点
        const Tri3 triangle{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 3.0f, 0.0f, 0.0f }, Pos3{ 0.0f, 4.0f, 0.0f } };
        ExpectNear(prefix, "triangle3.area", Geometry3D::area(triangle), Ref::triangle3_area(triangle), Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "triangle3.perimeter", Geometry3D::perimeter(triangle), 12.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "triangle3.is_degenerate.valid", !Geometry3D::is_degenerate(triangle), "常规三角形非退化");
        const Pos3 triangle_outside{ 1.0f, 1.0f, 2.0f };
        ExpectNear(prefix, "triangle3.distance_squared", Geometry3D::distance_squared(triangle, triangle_outside),
                   Ref::triangle3_distance_sq(triangle, triangle_outside), Tol::kGeometryAbs, Tol::kGeometryRel);
        const Pos3 closest = Geometry3D::closest_point(triangle, triangle_outside);
        const Pos3 closest_reference = Ref::triangle3_closest_point(triangle, triangle_outside);
        ExpectNear(prefix, "triangle3.closest_point.x", closest.x(), closest_reference.x(), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "triangle3.closest_point.y", closest.y(), closest_reference.y(), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectTrue(prefix, "triangle3.contains.inside_projected",
                   Geometry3D::contains(triangle, Pos3{ 1.0f, 1.0f, 0.0f }), "平面上内部点包含");
        const Vec3 normal3 = Geometry3D::triangle_normal(triangle);
        ExpectNear(prefix, "triangle3.normal.unit_z", normal3.z(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "triangle3.normal.unit_length", Ref::length3(normal3), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const PlanePN triangle_plane = Geometry3D::plane_of(triangle);
        ExpectNear(prefix, "triangle3.plane_of.signed_distance", Ref::plane_signed_distance(triangle_plane, Pos3{ 1.0f, 1.0f, 5.0f }),
                   5.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Vec3 barycentric_point = Geometry3D::barycentric(triangle, Pos3{ 1.0f, 1.0f, 0.0f });
        ExpectNear(prefix, "triangle3.barycentric.sum", barycentric_point.x() + barycentric_point.y() + barycentric_point.z(), 1.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "triangle3.quality", Geometry3D::quality(triangle), 0.8313843876, Tol::kGeometryAbs, Tol::kExactZeroRel);

        // 相对退化判据（D6 / 接口版本 8）：微小但非共线 → 非退化；大尺度近共线 → 退化
        const Tri3 tiny_triangle{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 5.0e-4f, 0.0f, 0.0f }, Pos3{ 0.0f, 5.0e-4f, 0.0f } };
        ExpectTrue(prefix, "triangle3.is_degenerate.tiny_relative_non_degenerate", !Geometry3D::is_degenerate(tiny_triangle),
                   "微小尺度非共线三角形按相对判据非退化（旧绝对 1e-12 阈值会误判退化）");
        const Tri3 large_near_collinear{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 1000.0f, 0.0f, 0.0f },
                                         Pos3{ 1000.0f, 1.0e-3f, 0.0f } };
        ExpectTrue(prefix, "triangle3.is_degenerate.large_relative_degenerate", Geometry3D::is_degenerate(large_near_collinear),
                   "大尺度近共线三角形按尺度无关相对判据退化（|cross| <= eps * |ab| * |ac|）");
        ExpectNaN(prefix, "triangle3.distance_nan.degenerate", Geometry3D::distance(large_near_collinear, Pos3{}),
                  "退化三角形数值查询返回 NaN");

        // ---- Triangle（2D）：有符号面积、内心、外心（3-4-5 直角三角形）
        const Tri2 triangle2{ Pos2{ 0.0f, 0.0f }, Pos2{ 3.0f, 0.0f }, Pos2{ 0.0f, 4.0f } };
        ExpectNear(prefix, "triangle2.signed_area.positive_ccw", Geometry2D::signed_area(triangle2), 6.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "triangle2.area", Geometry2D::area(triangle2), 6.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Tri2 triangle2_cw{ Pos2{ 0.0f, 0.0f }, Pos2{ 0.0f, 4.0f }, Pos2{ 3.0f, 0.0f } };
        ExpectNear(prefix, "triangle2.signed_area.negative_cw", Geometry2D::signed_area(triangle2_cw), -6.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Pos2 incenter = Geometry2D::incenter(triangle2);
        ExpectNear(prefix, "triangle2.incenter.x", incenter.x(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "triangle2.incenter.y", incenter.y(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Pos2 circumcenter = Geometry2D::circumcenter(triangle2);
        ExpectNear(prefix, "triangle2.circumcenter.x", circumcenter.x(), 1.5, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "triangle2.circumcenter.y", circumcenter.y(), 2.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "triangle2.contains.inside", Geometry2D::contains(triangle2, Pos2{ 0.5f, 0.5f }), "内部点包含");
        ExpectTrue(prefix, "triangle2.contains.outside", !Geometry2D::contains(triangle2, Pos2{ 2.5f, 2.5f }), "外部点不包含");
        const Geometry2D::TriangleEdges edges2 = Geometry2D::edges(triangle2);
        ExpectNear(prefix, "triangle2.edges.ab_length", Ref::dist_pos2(edges2.ab.start, edges2.ab.end), 3.0, Tol::kGeometryAbs, Tol::kExactZeroRel);

        // ---- Polygon（2D）：L 形凹多边形（奇偶规则）
        const std::vector<Pos2> polygon_vertices = { Pos2{ 0.0f, 0.0f }, Pos2{ 4.0f, 0.0f }, Pos2{ 4.0f, 2.0f },
                                                     Pos2{ 2.0f, 2.0f }, Pos2{ 2.0f, 4.0f }, Pos2{ 0.0f, 4.0f } };
        const Geometry2D::Polygon polygon{ polygon_vertices };
        ExpectNear(prefix, "polygon2.area", Geometry2D::area(polygon), Ref::polygon2_area(polygon_vertices), Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        ExpectNear(prefix, "polygon2.signed_area", Geometry2D::signed_area(polygon),
                   Ref::polygon2_signed_area(polygon_vertices), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "polygon2.perimeter", Geometry2D::perimeter(polygon), Ref::polygon2_perimeter(polygon_vertices),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        const Pos2 concave_point{ 3.0f, 3.0f };
        ExpectTrue(prefix, "polygon2.contains.notch_excluded", !Geometry2D::contains(polygon, concave_point),
                   "凹口内的点在多边形外（奇偶规则）");
        ExpectTrue(prefix, "polygon2.contains.inside", Geometry2D::contains(polygon, Pos2{ 1.0f, 1.0f }), "填充区内点包含");
        ExpectTrue(prefix, "polygon2.contains.matches_reference",
                   Geometry2D::contains(polygon, Pos2{ 1.0f, 3.0f }) == Ref::polygon2_contains(polygon_vertices, Pos2{ 1.0f, 3.0f }),
                   "contains 与独立参考实现一致");
        ExpectTrue(prefix, "polygon2.is_ccw", Geometry2D::is_ccw(polygon), "逆时针环绕");
        ExpectTrue(prefix, "polygon2.is_convex.concave_false", !Geometry2D::is_convex(polygon), "L 形非凸");
        ExpectTrue(prefix, "polygon2.is_self_intersecting.false", !Geometry2D::is_self_intersecting(polygon), "简单多边形不自交");
        ExpectTrue(prefix, "polygon2.contains_boundary.on_edge", Geometry2D::contains_boundary(polygon, Pos2{ 2.0f, 3.0f }),
                   "边上的点命中边界包含（竖边 x = 2）");
        ExpectTrue(prefix, "polygon2.contains_boundary.interior_false", !Geometry2D::contains_boundary(polygon, Pos2{ 1.0f, 1.0f }),
                   "内部点不命中只查边界的 contains_boundary");
        ExpectNear(prefix, "polygon2.edge_count", static_cast<double>(Geometry2D::edge_count(polygon)), 6.0, Tol::kConstantExact, Tol::kExactZeroRel);
        const Pos2 boundary_closest = Geometry2D::closest_point_on_boundary(polygon, Pos2{ 3.0f, 3.5f });
        ExpectTrue(prefix, "polygon2.closest_point_on_boundary.corner", SamePos2(boundary_closest, Pos2{ 2.0f, 3.5f }),
                   "凹口点 (3, 3.5) 到闭合边界的最近点为竖边上的 (2, 3.5)（避开等距拐角）");
        ExpectNear(prefix, "polygon2.distance_squared.exterior", Geometry2D::distance_squared(polygon, concave_point), 1.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "polygon2.distance.interior", Geometry2D::distance(polygon, Pos2{ 1.0f, 1.0f }), 0.0, Tol::kConstantExact, Tol::kExactZeroRel);

        // 退化语义（D6）：NaN 顶点判退化、共线多边形非退化且 area == 0
        const std::vector<Pos2> nan_vertices = { Pos2{ 0.0f, 0.0f }, Pos2{ 1.0f, 0.0f },
                                                 Pos2{ std::numeric_limits<float>::quiet_NaN(), 1.0f } };
        const Geometry2D::Polygon nan_polygon{ nan_vertices };
        ExpectTrue(prefix, "polygon2.is_degenerate.nan_vertex", Geometry2D::is_degenerate(nan_polygon), "任一顶点非有限判退化");
        ExpectTrue(prefix, "polygon2.contains.nan_vertex_false", !Geometry2D::contains(nan_polygon, Pos2{ 0.5f, 0.5f }),
                   "退化多边形 contains 返回 false");
        ExpectNaN(prefix, "polygon2.area.nan_vertex", Geometry2D::area(nan_polygon), "退化多边形数值查询返回 NaN");
        const std::vector<Pos2> collinear_vertices = { Pos2{ 0.0f, 0.0f }, Pos2{ 1.0f, 0.0f }, Pos2{ 2.0f, 0.0f } };
        const Geometry2D::Polygon collinear_polygon{ collinear_vertices };
        ExpectTrue(prefix, "polygon2.is_degenerate.collinear_not_degenerate", !Geometry2D::is_degenerate(collinear_polygon),
                   "共线多边形非退化（D6 约定）");
        ExpectNear(prefix, "polygon2.area.collinear_zero", Geometry2D::area(collinear_polygon), 0.0, Tol::kConstantExact, Tol::kExactZeroRel);
        const std::vector<Pos2> two_vertices = { Pos2{ 0.0f, 0.0f }, Pos2{ 1.0f, 0.0f } };
        ExpectTrue(prefix, "polygon2.is_degenerate.too_few", Geometry2D::is_degenerate(Geometry2D::Polygon{ two_vertices }),
                   "顶点数 < 3 判退化");

        // Polygon::transformed 的失败判据
        std::vector<Pos2> transformed_buffer(polygon_vertices.size());
        const Mat3 polygon_matrix = Ref::mat3_mul(Ref::translation_2d(Vec2{ 1.0f, -1.0f }), Ref::rotation_2d(0.5f));
        ExpectTrue(prefix, "polygon2.transformed.ok",
                   Geometry2D::transformed(polygon_matrix, polygon, std::span<Pos2>(transformed_buffer)),
                   "仿射变换写满调用方缓冲");
        const Pos2 expected_first = Ref::transform_point_2d(
            Ref::mat3_mul(Ref::translation_2d(Vec2{ 1.0f, -1.0f }), Ref::rotation_2d(0.5f)), polygon_vertices[3]);
        ExpectNear(prefix, "polygon2.transformed.vertex", transformed_buffer[3].x(), expected_first.x(), Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        std::vector<Pos2> short_buffer(2);
        ExpectTrue(prefix, "polygon2.transformed.size_mismatch_fails",
                   !Geometry2D::transformed(polygon_matrix, polygon, std::span<Pos2>(short_buffer)),
                   "输出缓冲长度不符返回 false");
        Mat3 non_affine{ 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.0f, 1.0f };
        ExpectTrue(prefix, "polygon2.transformed.non_affine_fails",
                   !Geometry2D::transformed(non_affine, polygon, std::span<Pos2>(transformed_buffer)),
                   "非仿射矩阵返回 false");
        ExpectTrue(prefix, "polygon2.transformed.degenerate_polygon_fails",
                   !Geometry2D::transformed(polygon_matrix, nan_polygon, std::span<Pos2>(transformed_buffer)),
                   "退化多边形返回 false");

        // ---- Circle / Sphere：退化口径与外部点距离（含一次开方）
        const Circle2 circle{ Pos2{ 0.0f, 0.0f }, 2.0f };
        ExpectNear(prefix, "circle.area", Geometry2D::area(circle), 4.0 * kPi<float>, Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "circle.circumference", Geometry2D::circumference(circle), 4.0 * kPi<float>, Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        ExpectNear(prefix, "circle.diameter", Geometry2D::diameter(circle), 4.0, Tol::kConstantExact, Tol::kExactZeroRel);
        ExpectTrue(prefix, "circle.is_degenerate.zero_radius", Geometry2D::is_degenerate(Circle2{ Pos2{}, 0.0f }),
                   "零半径判退化（!(radius > 0)）");
        ExpectTrue(prefix, "circle.is_degenerate.negative_radius", Geometry2D::is_degenerate(Circle2{ Pos2{}, -1.0f }),
                   "负半径判退化");
        ExpectTrue(prefix, "circle.is_degenerate.tiny_positive_radius", !Geometry2D::is_degenerate(Circle2{ Pos2{}, 1.0e-7f }),
                   "正小半径不套零容差，非退化");
        const Pos2 circle_outside{ 6.0f, 0.0f };
        ExpectNear(prefix, "circle.distance_squared.outside", Geometry2D::distance_squared(circle, circle_outside),
                   Ref::circle2_distance_sq(circle, circle_outside), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "circle.distance_squared.outside_value", Geometry2D::distance_squared(circle, circle_outside), 16.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "circle.distance_squared.inside", Geometry2D::distance_squared(circle, Pos2{ 1.0f, 0.0f }), 0.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "circle.contains.boundary_tolerance", Geometry2D::contains(circle, Pos2{ 2.0f, 0.0f }), "边界点包含");
        const Pos2 boundary_point = Geometry2D::closest_point_on_boundary(circle, Pos2{ 5.0f, 0.0f });
        ExpectNear(prefix, "circle.closest_point_on_boundary.x", boundary_point.x(), 2.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNaN(prefix, "circle.distance.degenerate_nan", Geometry2D::distance(Circle2{ Pos2{}, 0.0f }, Pos2{ 1.0f, 0.0f }),
                  "退化圆数值查询返回 NaN");

        const Sphere3 sphere{ Pos3{ 0.0f, 0.0f, 0.0f }, 3.0f };
        ExpectNear(prefix, "sphere.volume", Geometry3D::volume(sphere), 36.0 * kPi<float>, Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "sphere.surface_area", Geometry3D::surface_area(sphere), 36.0 * kPi<float>, Tol::kGeometryAbs,
                   Tol::kGeometryRel);
        const Pos3 sphere_outside{ 0.0f, 7.0f, 0.0f };
        ExpectNear(prefix, "sphere.distance_squared.outside", Geometry3D::distance_squared(sphere, sphere_outside),
                   Ref::sphere3_distance_sq(sphere, sphere_outside), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "sphere.distance_squared.outside_value", Geometry3D::distance_squared(sphere, sphere_outside), 16.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "sphere.is_degenerate.nan_radius", Geometry3D::is_degenerate(Sphere3{ Pos3{}, std::numeric_limits<float>::quiet_NaN() }),
                   "NaN 半径判退化");

        // transformed 的失败判据：均匀缩放 * 右手旋转成功；非均匀 / 镜像 / 非仿射返回 NaN
        const Mat4 uniform = Ref::mat4_mul(Ref::translation4(Vec3{ 1.0f, 2.0f, 3.0f }),
                                           Ref::mat4_mul(rotation_quaternion(Quat::from_axis_angle(Vec3{ 0.0f, 0.0f, 1.0f }, 0.4f)),
                                                         Ref::scaling4(Vec3{ 2.0f, 2.0f, 2.0f })));
        const Sphere3 transformed_sphere = Geometry3D::transformed(uniform, sphere);
        ExpectNear(prefix, "sphere.transformed.radius", transformed_sphere.radius, 6.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "sphere.transformed.center_x", transformed_sphere.center.x(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Mat4 non_uniform = Ref::scaling4(Vec3{ 2.0f, 1.0f, 1.0f });
        ExpectNaN(prefix, "sphere.transformed.non_uniform_nan", Geometry3D::transformed(non_uniform, sphere).radius,
                  "非均匀缩放返回 NaN 结果");
        const Mat4 mirror = Ref::scaling4(Vec3{ -1.0f, 1.0f, 1.0f });
        ExpectNaN(prefix, "sphere.transformed.mirror_nan", Geometry3D::transformed(mirror, sphere).radius,
                  "镜像（det <= 0）返回 NaN 结果");
        ExpectNaN(prefix, "sphere.transformed.degenerate_nan", Geometry3D::transformed(uniform, Sphere3{ Pos3{}, 0.0f }).radius,
                  "退化图元返回 NaN 结果");
        const Circle2 transformed_circle = Geometry2D::transformed(Ref::scaling_2d(Vec2{ -1.0f, 1.0f }), circle);
        ExpectNaN(prefix, "circle.transformed.mirror_nan", transformed_circle.radius, "2D 镜像返回 NaN 结果");

        // ---- Plane：完整代数
        const PlanePN plane{ Pos3{ 0.0f, 0.0f, 2.0f }, Vec3{ 0.0f, 0.0f, 2.0f } };
        ExpectNear(prefix, "plane.signed_distance", Geometry3D::signed_distance(plane, Pos3{ 1.0f, 1.0f, 5.0f }),
                   Ref::plane_signed_distance(plane, Pos3{ 1.0f, 1.0f, 5.0f }), Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "plane.signed_distance.negative_side", Geometry3D::signed_distance(plane, Pos3{ 0.0f, 0.0f, 0.0f }), -2.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "plane.side_of.positive", Geometry3D::side_of(plane, Pos3{ 0.0f, 0.0f, 5.0f }, Tol::kInputSideOfEps) == PlaneSide::Positive,
                   "正侧分类");
        ExpectTrue(prefix, "plane.side_of.negative", Geometry3D::side_of(plane, Pos3{ 0.0f, 0.0f, -1.0f }, Tol::kInputSideOfEps) == PlaneSide::Negative,
                   "负侧分类");
        ExpectTrue(prefix, "plane.side_of.on_plane", Geometry3D::side_of(plane, Pos3{ 0.0f, 0.0f, 2.0f }, Tol::kInputSideOfEps) == PlaneSide::OnPlane,
                   "平面上分类");
        const PlaneNO normalized_plane = Geometry3D::normalized(plane);
        ExpectNear(prefix, "plane.normalized.normal_z", normalized_plane.normal.z(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "plane.normalized.offset", normalized_plane.offset, -2.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "plane.flipped.offset", Geometry3D::offset(Geometry3D::flipped(plane)), 4.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const PlanePN from_points_plane = Geometry3D::from_points(Pos3{ 0.0f, 0.0f, 2.0f }, Pos3{ 1.0f, 0.0f, 2.0f }, Pos3{ 0.0f, 1.0f, 2.0f });
        ExpectNear(prefix, "plane.from_points.normal_z", from_points_plane.normal.z(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const PlanePN collinear_plane = Geometry3D::from_points(Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 1.0f, 1.0f, 1.0f }, Pos3{ 2.0f, 2.0f, 2.0f });
        ExpectTrue(prefix, "plane.from_points.collinear_nan", std::isnan(collinear_plane.normal.x()), "三点共线返回 NaN 平面");
        const Vec3 projected_vector = Geometry3D::project_vector(plane, Vec3{ 1.0f, 2.0f, 3.0f });
        ExpectTrue(prefix, "plane.project_vector.removes_normal", projected_vector == Vec3{ 1.0f, 2.0f, 0.0f }, "去掉法向分量");
        const Vec3 reflected_vector = Geometry3D::reflect_vector(plane, Vec3{ 1.0f, 2.0f, 3.0f });
        ExpectTrue(prefix, "plane.reflect_vector.flips_normal", reflected_vector == Vec3{ 1.0f, 2.0f, -3.0f }, "法向分量取反");
        const PlaneNO transformed_plane = Geometry3D::transformed(Ref::scaling4(Vec3{ 2.0f, 2.0f, 2.0f }), plane);
        // plane.normal = (0,0,2)、offset = -4；均匀缩放 2 倍的法线矩阵是 0.5·I → 法向 (0,0,1)；
        // 平面上点 (0,0,2) 变换到 (0,0,4) → 新 offset = -dot((0,0,1), (0,0,4)) = -4
        ExpectNear(prefix, "plane.transformed.scaled_normal", Ref::length3(transformed_plane.normal), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "plane.transformed.scaled_offset", transformed_plane.offset, -4.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNaN(prefix, "plane.transformed.non_affine_nan",
                  Geometry3D::transformed(Mat4{ 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
                                          plane).offset,
                  "非仿射矩阵返回 NaN 平面");
        const PlanePN degenerate_plane{ Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{} };
        ExpectTrue(prefix, "plane.is_degenerate.zero_normal", Geometry3D::is_degenerate(degenerate_plane), "零法向判退化");
        ExpectTrue(prefix, "plane.contains.degenerate_false", !Geometry3D::contains(degenerate_plane, Pos3{}), "退化平面 contains 为 false");
        ExpectNaN(prefix, "plane.signed_distance.degenerate_nan", Geometry3D::signed_distance(degenerate_plane, Pos3{}),
                  "退化平面 signed_distance 为 NaN");

        // ---- 线性图元：参数映射与 2D 侧判定
        const Line3 line3{ Pos3{ 1.0f, 2.0f, 3.0f }, Vec3{ 2.0f, 0.0f, 0.0f } };
        const Pos3 line_point = Geometry3D::point_at(line3, 1.5f);
        ExpectTrue(prefix, "line3.point_at", SamePos3(line_point, Pos3{ 4.0f, 2.0f, 3.0f }), "point_at(t) = origin + t * direction");
        ExpectNear(prefix, "line3.parameter_of.round_trip", Geometry3D::parameter_of(line3, line_point), 1.5, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "line3.origin_of", SamePos3(Geometry3D::origin_of(line3), Pos3{ 1.0f, 2.0f, 3.0f }), "origin_of 取参数 0 点");
        ExpectTrue(prefix, "line3.is_degenerate.zero_direction", Geometry3D::is_degenerate(Line3{ Pos3{}, Vec3{} }), "零方向判退化");
        const Ray2 ray2{ Pos2{ 1.0f, 1.0f }, Vec2{ 1.0f, 0.0f } };
        ExpectNear(prefix, "ray2.parameter_of", Geometry2D::parameter_of(ray2, Pos2{ 4.0f, 1.0f }), 3.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        const Seg2 segment2{ Pos2{ 0.0f, 0.0f }, Pos2{ 4.0f, 0.0f } };
        ExpectNear(prefix, "segment2.parameter_of", Geometry2D::parameter_of(segment2, Pos2{ 1.0f, 0.0f }), 0.25, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "segment2.midpoint.x", Geometry2D::midpoint(segment2).x(), 2.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "segment2.left_normal", Geometry2D::left_normal(segment2) == Vec2{ 0.0f, 1.0f },
                   "左法向 = ccw(direction) = (0,1)");
        ExpectNear(prefix, "segment2.signed_distance.left_positive", Geometry2D::signed_distance(segment2, Pos2{ 1.0f, 2.0f }), 2.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "segment2.side_of.positive", Geometry2D::side_of(segment2, Pos2{ 1.0f, 2.0f }, Tol::kInputSideOfEps) == PlaneSide::Positive,
                   "左侧分类为正");
        ExpectTrue(prefix, "segment2.side_of.on_line", Geometry2D::side_of(segment2, Pos2{ 1.0f, 0.0f }, Tol::kInputSideOfEps) == PlaneSide::OnPlane,
                   "所在直线上分类为 OnPlane");
    }

    // ============================================================ 7. D6 失败语义与边界
    template <typename Ref, typename Tol>
    void CheckFailureSemantics(std::string_view prefix)
    {
        using namespace ID::Math;
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        const Pos3 nan_point{ nan, 0.0f, 0.0f };
        const Aabb3MinMax box{ Pos3{ -1.0f, -1.0f, -1.0f }, Pos3{ 1.0f, 1.0f, 1.0f } };
        const Tri3 triangle{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 1.0f, 0.0f, 0.0f }, Pos3{ 0.0f, 1.0f, 0.0f } };

        // NaN / Inf 输入：contains 为 false、数值查询为 NaN（D6 / R1）
        ExpectTrue(prefix, "failure.aabb3.contains_nan", !Geometry3D::contains(box, nan_point), "NaN 点不包含");
        ExpectNaN(prefix, "failure.aabb3.closest_point_nan", Geometry3D::closest_point(box, nan_point).x(), "NaN 输入返回 NaN");
        ExpectNaN(prefix, "failure.aabb3.distance_nan", Geometry3D::distance(box, Pos3{ inf, 0.0f, 0.0f }), "Inf 输入返回 NaN");
        ExpectNaN(prefix, "failure.triangle3.distance_nan", Geometry3D::distance(triangle, nan_point), "NaN 输入返回 NaN");
        ExpectNaN(prefix, "failure.triangle3.closest_point_nan", Geometry3D::closest_point(triangle, nan_point).y(), "NaN 输入返回 NaN");
        ExpectTrue(prefix, "failure.triangle3.contains_nan", !Geometry3D::contains(triangle, nan_point), "NaN 点不包含");
        const Ray3 nan_ray{ nan_point, Vec3{ 1.0f, 0.0f, 0.0f } };
        ExpectNaN(prefix, "failure.ray3.closest_point_nan", Geometry3D::closest_point(nan_ray, Pos3{ 5.0f, 0.0f, 0.0f }).x(),
                  "Ray NaN 传播：closest_point 返回 NaN（R4 收敛，不再把参数归零）");
        ExpectNaN(prefix, "failure.ray3.distance_nan", Geometry3D::distance(nan_ray, Pos3{ 5.0f, 0.0f, 0.0f }),
                  "Ray NaN 输入返回 NaN");
        ExpectTrue(prefix, "failure.ray3.contains_nan", !Geometry3D::contains(nan_ray, Pos3{ 5.0f, 0.0f, 0.0f }), "NaN 射线不包含任何点");
        const Sphere3 sphere{ Pos3{}, 1.0f };
        ExpectNaN(prefix, "failure.sphere3.distance_nan", Geometry3D::distance(sphere, nan_point), "NaN 输入返回 NaN");
        ExpectTrue(prefix, "failure.sphere3.contains_nan", !Geometry3D::contains(sphere, nan_point), "NaN 点不包含");
        const Circle2 circle{ Pos2{}, 1.0f };
        ExpectTrue(prefix, "failure.circle.contains_nan", !Geometry2D::contains(circle, Pos2{ nan, 0.0f }), "NaN 点不包含");
        ExpectNaN(prefix, "failure.circle.distance_inf", Geometry2D::distance(circle, Pos2{ inf, 0.0f }), "Inf 输入返回 NaN");
        const Seg3 segment3{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 2.0f, 0.0f, 0.0f } };
        ExpectNaN(prefix, "failure.segment3.distance_nan", Geometry3D::distance(segment3, nan_point), "NaN 输入返回 NaN");

        // Frustum 退化与无界语义
        const Frustum cube_frustum = MakeCubeFrustum();
        ExpectTrue(prefix, "frustum.is_degenerate.valid", !Geometry3D::is_degenerate(cube_frustum), "立方体视锥非退化");
        const Frustum nan_frustum{ PlanePN{ Pos3{}, Vec3{ nan, 0.0f, 0.0f } }, cube_frustum.right, cube_frustum.bottom,
                                   cube_frustum.top, cube_frustum.near_plane, cube_frustum.far_plane };
        ExpectTrue(prefix, "frustum.is_degenerate.nan_plane", Geometry3D::is_degenerate(nan_frustum), "含 NaN 平面的视锥判退化");
        ExpectTrue(prefix, "frustum.contains.degenerate_false", !Geometry3D::contains(nan_frustum, Pos3{}), "退化视锥 contains 为 false");
        ExpectNaN(prefix, "frustum.distance.degenerate_nan", Geometry3D::distance(nan_frustum, Pos3{}), "退化视锥距离为 NaN");
        const Frustum unbounded = MakeUnboundedFrustum();
        ExpectTrue(prefix, "frustum.is_degenerate.unbounded_not_degenerate", !Geometry3D::is_degenerate(unbounded),
                   "缺一面的楔形视锥非退化");
        ExpectTrue(prefix, "frustum.unbounded.contains_inside", Geometry3D::contains(unbounded, Pos3{ 0.0f, 0.0f, 0.0f }),
                   "无界视锥对区域内点仍为真");
        ExpectNaN(prefix, "frustum.unbounded.distance_nan", Geometry3D::distance(unbounded, Pos3{ 5.0f, 0.0f, 0.0f }),
                  "无界视锥的距离走失败通道");
        ExpectNaN(prefix, "frustum.unbounded.bounds_nan", Geometry3D::bounds_of(unbounded).min.x(), "无界视锥 bounds_of 全 NaN");

        // 量级前提：try_normalized / orthonormal_basis / from_to 溢出
        ExpectTrue(prefix, "failure.orthonormal_basis.overflow_nan",
                   std::isnan(orthonormal_basis(Vec3{ 1.0e30f, 0.0f, 0.0f }).bitangent.x()),
                   "极大分量使 length_squared 溢出时返回 NaN 切向量");
        ExpectTrue(prefix, "failure.from_to.overflow_nan",
                   std::isnan(Quat::from_to(Vec3{ 1.0e30f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }).w()),
                   "极大分量按零方向返回 NaN 四元数");
    }

    // ============================================================ 8. 图元对最近点 / 距离（抽样）
    template <typename Ref, typename Tol>
    void CheckProximity(std::string_view prefix)
    {
        using namespace ID::Math;
        // 2D 线段 × 线段（平行 / 相交）
        const Seg2 seg_a{ Pos2{ 0.0f, 0.0f }, Pos2{ 4.0f, 0.0f } };
        const Seg2 seg_b{ Pos2{ 0.0f, 3.0f }, Pos2{ 4.0f, 3.0f } };
        const Geometry2D::ProximityResult parallel_result = Geometry2D::closest_points(seg_a, seg_b);
        ExpectNear(prefix, "proximity2d.segment_segment.parallel", parallel_result.distance_squared,
                   Ref::seg2_seg2_distance_sq(seg_a, seg_b), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "proximity2d.segment_segment.parallel_distance", Geometry2D::distance(seg_a, seg_b), 3.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "proximity2d.segment_segment.witness_consistency",
                   CloseEnough(SquaredGap2(parallel_result.point_a, parallel_result.point_b), parallel_result.distance_squared,
                               Tol::kGeometryAbs, Tol::kGeometryRel),
                   "distance_squared 恒等于 |point_a - point_b|²");
        ExpectTrue(prefix, "proximity2d.segment_segment.parameter_in_unit_range",
                   parallel_result.parameter_a >= -Tol::kParameterAbs && parallel_result.parameter_a <= 1.0f + Tol::kParameterAbs,
                   "线段参数落在 [0, 1]");

        const Seg2 crossing_a{ Pos2{ -1.0f, 0.0f }, Pos2{ 1.0f, 0.0f } };
        const Seg2 crossing_b{ Pos2{ 0.0f, -1.0f }, Pos2{ 0.0f, 1.0f } };
        const Geometry2D::ProximityResult crossing_result = Geometry2D::closest_points(crossing_a, crossing_b);
        ExpectNear(prefix, "proximity2d.segment_segment.crossing", crossing_result.distance_squared, 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "proximity2d.segment_segment.crossing_shared_witness",
                   SamePos2(crossing_result.point_a, crossing_result.point_b), "重叠 / 相交时两侧见证为同一公共点");

        // 3D 线段 × AABB
        const Seg3 segment3{ Pos3{ -3.0f, 0.0f, 0.0f }, Pos3{ 3.0f, 4.0f, 0.0f } };
        const Aabb3MinMax box{ Pos3{ -1.0f, -1.0f, -1.0f }, Pos3{ 1.0f, 1.0f, 1.0f } };
        const Geometry3D::ProximityResult segment_box = Geometry3D::closest_points(segment3, box);
        ExpectNear(prefix, "proximity3d.segment_aabb.distance_squared", segment_box.distance_squared,
                   Ref::seg3_aabb3_distance_sq(segment3, box), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "proximity3d.segment_aabb.distance", Geometry3D::distance(segment3, box),
                   std::sqrt(Ref::seg3_aabb3_distance_sq(segment3, box)), Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectTrue(prefix, "proximity3d.segment_aabb.witness_consistency",
                   CloseEnough(SquaredGap3(segment_box.point_a, segment_box.point_b), segment_box.distance_squared,
                               Tol::kGeometryAbs, Tol::kGeometryRel),
                   "distance_squared 恒等于 |point_a - point_b|²");
        const Seg3 inside_segment{ Pos3{ -0.5f, 0.0f, 0.0f }, Pos3{ 0.5f, 0.0f, 0.0f } };
        ExpectNear(prefix, "proximity3d.segment_aabb.inside_zero", Geometry3D::closest_points(inside_segment, box).distance_squared,
                   0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);

        // 3D 球 × 三角形
        const Tri3 triangle{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 2.0f, 0.0f, 0.0f }, Pos3{ 0.0f, 2.0f, 0.0f } };
        const Sphere3 sphere{ Pos3{ 1.0f, 1.0f, 3.0f }, 1.0f };
        const Geometry3D::ProximityResult sphere_triangle = Geometry3D::closest_points(triangle, sphere);
        ExpectNear(prefix, "proximity3d.sphere_triangle.distance_squared", sphere_triangle.distance_squared,
                   Ref::sphere3_triangle3_distance_sq(sphere, triangle), Tol::kGeometryAbs, Tol::kGeometryRel);
        const Sphere3 overlapping_sphere{ Pos3{ 1.0f, 1.0f, 2.5f }, 3.0f };
        ExpectNear(prefix, "proximity3d.sphere_triangle.overlap_zero",
                   Geometry3D::closest_points(triangle, overlapping_sphere).distance_squared, 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);

        // 3D AABB × OBB（沿 +x 分离 1）
        const Obb3Axes obb{ Pos3{ 3.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f },
                            Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 1.0f, 1.0f, 1.0f } };
        const Geometry3D::ProximityResult box_obb = Geometry3D::closest_points(box, obb);
        ExpectNear(prefix, "proximity3d.aabb_obb.distance_squared", box_obb.distance_squared, 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "proximity3d.aabb_obb.point_a", box_obb.point_a.x(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "proximity3d.aabb_obb.point_b", box_obb.point_b.x(), 2.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "proximity3d.aabb_obb.parameter_is_nan", std::isnan(box_obb.parameter_a) && std::isnan(box_obb.parameter_b),
                   "非参数图元的参数恒为 NaN");

        // Frustum × Sphere / Frustum × Frustum（立方体视锥）
        const Frustum cube_frustum = MakeCubeFrustum();
        const Sphere3 far_sphere{ Pos3{ 3.0f, 0.0f, 0.0f }, 1.0f };
        const Geometry3D::ProximityResult frustum_sphere = Geometry3D::closest_points(cube_frustum, far_sphere);
        ExpectNear(prefix, "proximity3d.frustum_sphere.distance_squared", frustum_sphere.distance_squared, 1.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "proximity3d.frustum_sphere.parameter_nan", std::isnan(frustum_sphere.parameter_a),
                   "Frustum 侧参数恒为 NaN");
        const Frustum shifted_frustum = MakeCubeFrustumAt(3.0f);
        const Geometry3D::ProximityResult frustum_frustum = Geometry3D::closest_points(cube_frustum, shifted_frustum);
        const Aabb3MinMax frustum_box = Aabb3MinMax{ Pos3{ -1.0f, -1.0f, -1.0f }, Pos3{ 1.0f, 1.0f, 1.0f } };
        const Aabb3MinMax shifted_box = Aabb3MinMax{ Pos3{ 2.0f, -1.0f, -1.0f }, Pos3{ 4.0f, 1.0f, 1.0f } };
        // Frustum 的顶点 / 棱由按 tol = geometry_tolerance(scale) 外扩的半空间裁剪得到（契约容差口径）；
        // 组合判定阈值（几何尺度、两侧外移、d² 的误差传播与几何绝对容差）全部登记在两域容差表的
        // kFrustum* 常量里，用例只读取，不在用例内复算、也不调用被测库函数
        ExpectNear(prefix, "proximity3d.frustum_frustum.distance_squared", frustum_frustum.distance_squared,
                   Ref::aabb3_aabb3_distance_sq(frustum_box, shifted_box), Tol::kFrustumDistanceSquaredBound,
                   Tol::kExactZeroRel);
        const Frustum unbounded = MakeUnboundedFrustum();
        const Geometry3D::ProximityResult unbounded_result = Geometry3D::closest_points(unbounded, far_sphere);
        ExpectTrue(prefix, "proximity3d.frustum_unbounded_nan",
                   std::isnan(unbounded_result.distance_squared) && std::isnan(unbounded_result.point_a.x()),
                   "无界视锥的 9 对距离返回五字段全 NaN 结果");

        // 退化输入：五字段全 NaN
        const Geometry3D::ProximityResult degenerate_result =
            Geometry3D::closest_points(Seg3{ Pos3{}, Pos3{} }, box);
        ExpectTrue(prefix, "proximity3d.degenerate_input_nan",
                   std::isnan(degenerate_result.distance_squared) && std::isnan(degenerate_result.parameter_a)
                       && std::isnan(degenerate_result.point_a.x()),
                   "退化输入返回五字段全 NaN 的结果");
    }

    // ============================================================ 9. 相交（既有与新配对、三态结果）
    template <typename Ref, typename Tol>
    void CheckIntersect(std::string_view prefix)
    {
        using namespace ID::Math;
        // ---- 2D 线性 × 线性：点交、共线重叠、共线重合
        const Line2 line_x{ Pos2{ 0.0f, 0.0f }, Vec2{ 1.0f, 0.0f } };
        const Line2 line_y{ Pos2{ 2.0f, 0.0f }, Vec2{ 0.0f, 1.0f } };
        Geometry2D::LinearIntersection linear_out{};
        const bool linear_ok = Geometry2D::intersect(line_x, line_y, linear_out);
        ExpectTrue(prefix, "intersect2d.line_line.crossing", linear_ok, "两条直线相交返回 true");
        ExpectNear(prefix, "intersect2d.line_line.t", linear_out.t, 2.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect2d.line_line.point_y", linear_out.point.y(), 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Geometry2D::LinearPairIntersection line_pair = Geometry2D::intersect_pair(line_x, line_y);
        ExpectTrue(prefix, "intersect2d.line_pair.state_point", line_pair.state == IntersectionState::Point,
                   "相交直线富结果状态为 Point");
        ExpectNear(prefix, "intersect2d.line_pair.distance_zero", line_pair.distance_squared, 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);

        const Seg2 overlap_a{ Pos2{ 0.0f, 0.0f }, Pos2{ 3.0f, 0.0f } };
        const Seg2 overlap_b{ Pos2{ 1.0f, 0.0f }, Pos2{ 5.0f, 0.0f } };
        Geometry2D::LinearIntersection overlap_out{};
        ExpectTrue(prefix, "intersect2d.segment_collinear.intersect_false",
                   !Geometry2D::intersect(overlap_a, overlap_b, overlap_out), "共线重叠无唯一见证：intersect 返回 false");
        ExpectTrue(prefix, "intersect2d.segment_collinear.intersects_false",
                   !Geometry2D::intersects(overlap_a, overlap_b), "intersects 与 intersect 共用同一判据");
        const Geometry2D::LinearPairIntersection overlap_pair = Geometry2D::intersect_pair(overlap_a, overlap_b);
        ExpectTrue(prefix, "intersect2d.segment_collinear.state_overlap", overlap_pair.state == IntersectionState::Overlap,
                   "共线重叠富结果状态为 Overlap");
        ExpectNear(prefix, "intersect2d.segment_collinear.t_near", overlap_pair.t_near, 1.0 / 3.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect2d.segment_collinear.t_far", overlap_pair.t_far, 1.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect2d.segment_collinear.s_near", overlap_pair.s_near, 0.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect2d.segment_collinear.s_far", overlap_pair.s_far, 0.5, Tol::kParameterAbs, Tol::kExactZeroRel);
        const Seg2 coincident_a{ Pos2{ 0.0f, 0.0f }, Pos2{ 2.0f, 0.0f } };
        const Seg2 coincident_b{ Pos2{ 0.0f, 0.0f }, Pos2{ 2.0f, 0.0f } };
        const Geometry2D::LinearPairIntersection coincident_pair = Geometry2D::intersect_pair(coincident_a, coincident_b);
        ExpectTrue(prefix, "intersect2d.segment_coincident.state_coincident",
                   coincident_pair.state == IntersectionState::Coincident, "点集完全相同富结果状态为 Coincident");

        // 2D 线性 × AABB 区间（slab）：线段 (−2,0)→(2,0) 穿过 [−1,1]²
        const Geometry2D::AABB<Geometry2D::AABBDataStructure::MinMax> box2d{ Pos2{ -1.0f, -1.0f }, Pos2{ 1.0f, 1.0f } };
        const Seg2 slab_segment{ Pos2{ -2.0f, 0.0f }, Pos2{ 2.0f, 0.0f } };
        Geometry2D::LinearInterval interval2d{};
        const bool slab_ok = Geometry2D::intersect(slab_segment, box2d, interval2d);
        ExpectTrue(prefix, "intersect2d.segment_aabb.hit", slab_ok, "线段穿过 AABB 返回 true");
        ExpectNear(prefix, "intersect2d.segment_aabb.t_near", interval2d.t_near, 0.25, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect2d.segment_aabb.t_far", interval2d.t_far, 0.75, Tol::kParameterAbs, Tol::kExactZeroRel);
        const Seg2 miss_segment{ Pos2{ -2.0f, 5.0f }, Pos2{ 2.0f, 5.0f } };
        ExpectTrue(prefix, "intersect2d.segment_aabb.miss", !Geometry2D::intersects(miss_segment, box2d), "相离返回 false");

        // 2D 线性 × 圆：相切判定（R7 相对容差口径，容差带内给单点近似见证）
        const Circle2 tangent_circle{ Pos2{ 0.0f, 0.0f }, 1.0f };
        const Line2 tangent_line{ Pos2{ -5.0f, 1.0f }, Vec2{ 1.0f, 0.0f } };
        Geometry2D::LinearInterval tangent_interval{};
        const bool tangent_ok = Geometry2D::intersect(tangent_line, tangent_circle, tangent_interval);
        ExpectTrue(prefix, "intersect2d.line_circle.tangent_hit", tangent_ok, "相切返回 true（相对容差半径 + tol）");
        ExpectNear(prefix, "intersect2d.line_circle.tangent_single_point", tangent_interval.t_near, tangent_interval.t_far,
                   Tol::kParameterPairAbs, Tol::kExactZeroRel);
        const Line2 miss_line{ Pos2{ -5.0f, 2.0f }, Vec2{ 1.0f, 0.0f } };
        ExpectTrue(prefix, "intersect2d.line_circle.miss", !Geometry2D::intersects(miss_line, tangent_circle), "相离返回 false");

        // 2D 圆 × 圆：外切给单点近似见证
        const Circle2 other_circle{ Pos2{ 2.0f, 0.0f }, 1.0f };
        Geometry2D::CircleIntersection circle_circle{};
        const bool circle_circle_ok = Geometry2D::intersect(tangent_circle, other_circle, circle_circle);
        ExpectTrue(prefix, "intersect2d.circle_circle.tangent_hit", circle_circle_ok, "外切返回 true");
        ExpectNear(prefix, "intersect2d.circle_circle.tangent_point_x", circle_circle.point0.x(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "intersect2d.circle_circle.tangent_single_point", SamePos2(circle_circle.point0, circle_circle.point1),
                   "相切时 point0 == point1（单点近似见证）");

        // 2D 线性 × 凹多边形：intersects 精确奇偶 vs interval 包络
        const std::vector<Pos2> concave_vertices = { Pos2{ 0.0f, 0.0f }, Pos2{ 4.0f, 0.0f }, Pos2{ 4.0f, 2.0f },
                                                     Pos2{ 2.0f, 2.0f }, Pos2{ 2.0f, 4.0f }, Pos2{ 0.0f, 4.0f } };
        const Geometry2D::Polygon concave{ concave_vertices };
        const Line2 through_notch{ Pos2{ 0.0f, 3.0f }, Vec2{ 1.0f, 0.0f } };
        ExpectTrue(prefix, "intersect2d.line_polygon.intersects_true", Geometry2D::intersects(through_notch, concave),
                   "直线穿过凹多边形（其中一段）返回 true");
        Geometry2D::LinearInterval polygon_interval{};
        ExpectTrue(prefix, "intersect2d.line_polygon.interval_envelope", Geometry2D::intersect(through_notch, concave, polygon_interval),
                   "区间入口给出包络");
        ExpectTrue(prefix, "intersect2d.line_polygon.interval_covers_gap",
                   polygon_interval.t_near <= 2.0f + Tol::kParameterAbs && polygon_interval.t_far >= 2.0f - Tol::kParameterAbs,
                   "包络覆盖凹口（不区分中间间隙）");

        // ---- 3D 线性 × 平面：唯一交点 / 平行
        const PlanePN plane_z{ Pos3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const Line3 vertical{ Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 2.0f } };
        Geometry3D::LinearIntersection line_plane{};
        const bool line_plane_ok = Geometry3D::intersect(vertical, plane_z, line_plane);
        ExpectTrue(prefix, "intersect3d.line_plane.hit", line_plane_ok, "直线穿过平面返回 true");
        ExpectNear(prefix, "intersect3d.line_plane.t", line_plane.t, 0.5, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.line_plane.point_z", line_plane.point.z(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Line3 parallel_to_plane{ Pos3{ 0.0f, 0.0f, 5.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        Geometry3D::LinearIntersection parallel_out{};
        parallel_out.t = 42.0f;
        ExpectTrue(prefix, "intersect3d.line_plane.parallel_fails_unmodified",
                   !Geometry3D::intersect(parallel_to_plane, plane_z, parallel_out) && parallel_out.t == 42.0f,
                   "平行返回 false 且不修改 out");

        // ---- 3D 平面 × 平面：交线 / 平行 / 重合
        const PlanePN plane_x{ Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        const Geometry3D::PlanePairIntersection plane_pair = Geometry3D::intersect_pair(plane_z, plane_x);
        ExpectTrue(prefix, "intersect3d.plane_plane.state_line", plane_pair.state == IntersectionState::Line,
                   "两相交平面富结果状态为 Line");
        ExpectNear(prefix, "intersect3d.plane_plane.direction_y", Ref::length3(plane_pair.direction), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.plane_plane.direction_z", plane_pair.direction.z(), 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.plane_plane.point_on_plane", Ref::plane_signed_distance(plane_z, plane_pair.point), 0.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        const PlanePN parallel_plane{ Pos3{ 0.0f, 0.0f, 4.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        ExpectTrue(prefix, "intersect3d.plane_plane.state_none_parallel",
                   Geometry3D::intersect_pair(plane_z, parallel_plane).state == IntersectionState::None, "平行不重合状态为 None");
        ExpectTrue(prefix, "intersect3d.plane_plane.state_coincident",
                   Geometry3D::intersect_pair(plane_z, PlanePN{ Pos3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, 2.0f } }).state
                       == IntersectionState::Coincident,
                   "同一点集状态为 Coincident");

        // ---- 3D 射线 × AABB：slab 区间；NaN / Inf 失败（R1 收敛）
        const Aabb3MinMax box{ Pos3{ -1.0f, -1.0f, -1.0f }, Pos3{ 1.0f, 1.0f, 1.0f } };
        const Ray3 ray{ Pos3{ -3.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        Geometry3D::LinearInterval slab_out{};
        const bool slab_hit = Geometry3D::intersect(ray, box, slab_out);
        ExpectTrue(prefix, "intersect3d.ray_aabb.hit", slab_hit, "射线穿过 AABB 返回 true");
        float reference_near = 0.0f, reference_far = 0.0f;
        const bool reference_hit = Ref::ray3_aabb3_interval(ray, box, reference_near, reference_far);
        ExpectTrue(prefix, "intersect3d.ray_aabb.reference_hit", reference_hit, "独立参考实现判定命中");
        ExpectNear(prefix, "intersect3d.ray_aabb.t_near", slab_out.t_near, reference_near, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.ray_aabb.t_far", slab_out.t_far, reference_far, Tol::kParameterAbs, Tol::kExactZeroRel);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        const Ray3 nan_origin_ray{ Pos3{ nan, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        Geometry3D::LinearInterval nan_slab_out{};
        nan_slab_out.t_near = 7.0f;
        ExpectTrue(prefix, "intersect3d.ray_aabb.nan_origin_fails",
                   !Geometry3D::intersect(nan_origin_ray, box, nan_slab_out) && nan_slab_out.t_near == 7.0f,
                   "NaN 原点一律失败且不修改 out（消除 3D slab 失败开放）");
        ExpectTrue(prefix, "intersect3d.ray_aabb.nan_origin_intersects_false",
                   !Geometry3D::intersects(nan_origin_ray, box), "intersects 同样返回 false");
        const Line3 inf_point_line{ Pos3{ inf, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        ExpectTrue(prefix, "intersect3d.line_aabb.inf_point_fails", !Geometry3D::intersects(inf_point_line, box),
                   "独立存放的 Inf 原点也按非有限输入失败");
        const Ray3 miss_ray{ Pos3{ -3.0f, 5.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        ExpectTrue(prefix, "intersect3d.ray_aabb.miss", !Geometry3D::intersects(miss_ray, box), "相离返回 false");

        // ---- 3D 线段 × 三角形：三参数富结果
        const Tri3 triangle{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 2.0f, 0.0f, 0.0f }, Pos3{ 0.0f, 2.0f, 0.0f } };
        const Seg3 crossing_segment{ Pos3{ 0.5f, 0.5f, -1.0f }, Pos3{ 0.5f, 0.5f, 1.0f } };
        Geometry3D::LinearTriangleIntersection triangle_hit{};
        const bool triangle_ok = Geometry3D::intersect(crossing_segment, triangle, triangle_hit);
        ExpectTrue(prefix, "intersect3d.segment_triangle.hit", triangle_ok, "线段穿过三角形返回 true");
        ExpectNear(prefix, "intersect3d.segment_triangle.t", triangle_hit.t, 0.5, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.segment_triangle.u", triangle_hit.u, 0.25, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.segment_triangle.v", triangle_hit.v, 0.25, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.segment_triangle.point_z", triangle_hit.point.z(), 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Seg3 above_segment{ Pos3{ 0.5f, 0.5f, 1.0f }, Pos3{ 0.5f, 0.5f, 3.0f } };
        ExpectTrue(prefix, "intersect3d.segment_triangle.miss", !Geometry3D::intersects(above_segment, triangle), "相离返回 false");

        // ---- 3D 区域重叠：AABB×AABB、OBB×OBB（SAT）、Sphere×Triangle、Sphere×Sphere
        const Aabb3MinMax box_b{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 2.0f, 2.0f, 2.0f } };
        ExpectTrue(prefix, "intersect3d.aabb_aabb.overlap", Geometry3D::intersects(box, box_b), "重叠盒返回 true");
        const Aabb3MinMax box_far{ Pos3{ 5.0f, 5.0f, 5.0f }, Pos3{ 6.0f, 6.0f, 6.0f } };
        ExpectTrue(prefix, "intersect3d.aabb_aabb.separated", !Geometry3D::intersects(box, box_far), "分离盒返回 false");
        const Obb3Axes obb_a{ Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f },
                              Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 1.0f, 1.0f, 1.0f } };
        const Quat obb_turn = Quat::from_axis_angle(Vec3{ 0.0f, 0.0f, 1.0f }, kQuarterPi<float>);
        const Mat3 obb_turn_matrix = obb_turn.to_matrix3();
        const Obb3Axes obb_b{ Pos3{ 1.5f, 0.0f, 0.0f },
                              Vec3{ obb_turn_matrix(0, 0), obb_turn_matrix(1, 0), obb_turn_matrix(2, 0) },
                              Vec3{ obb_turn_matrix(0, 1), obb_turn_matrix(1, 1), obb_turn_matrix(2, 1) },
                              Vec3{ obb_turn_matrix(0, 2), obb_turn_matrix(1, 2), obb_turn_matrix(2, 2) },
                              Vec3{ 1.0f, 1.0f, 1.0f } };
        ExpectTrue(prefix, "intersect3d.obb_obb.sat_overlap", Geometry3D::intersects(obb_a, obb_b), "SAT 判定重叠");
        ExpectTrue(prefix, "intersect3d.obb_obb.sat_matches_reference",
                   Geometry3D::intersects(obb_a, obb_b) == Ref::obb3_obb3_sat(obb_a, obb_b),
                   "SAT 与独立参考实现（15 轴）一致");
        const Obb3Axes obb_c{ Pos3{ 2.5f, 0.0f, 0.0f },
                              Vec3{ obb_turn_matrix(0, 0), obb_turn_matrix(1, 0), obb_turn_matrix(2, 0) },
                              Vec3{ obb_turn_matrix(0, 1), obb_turn_matrix(1, 1), obb_turn_matrix(2, 1) },
                              Vec3{ obb_turn_matrix(0, 2), obb_turn_matrix(1, 2), obb_turn_matrix(2, 2) },
                              Vec3{ 1.0f, 1.0f, 1.0f } };
        ExpectTrue(prefix, "intersect3d.obb_obb.sat_separated_matches_reference",
                   Geometry3D::intersects(obb_a, obb_c) == Ref::obb3_obb3_sat(obb_a, obb_c), "分离情形同样与参考实现一致");
        const Sphere3 sphere{ Pos3{ 0.5f, 0.5f, 0.0f }, 0.25f };
        ExpectTrue(prefix, "intersect3d.sphere_triangle.overlap", Geometry3D::intersects(sphere, triangle), "球与三角形重叠");
        const Sphere3 far_sphere{ Pos3{ 0.5f, 0.5f, 5.0f }, 1.0f };
        ExpectTrue(prefix, "intersect3d.sphere_triangle.separated", !Geometry3D::intersects(far_sphere, triangle), "相离返回 false");
        ExpectTrue(prefix, "intersect3d.sphere_sphere.overlap",
                   Geometry3D::intersects(sphere, Sphere3{ Pos3{ 0.5f, 0.5f, 0.5f }, 0.5f }), "两球相交");
        ExpectTrue(prefix, "intersect3d.sphere_sphere.separated",
                   !Geometry3D::intersects(sphere, Sphere3{ Pos3{ 0.5f, 0.5f, 3.0f }, 0.5f }), "两球相离");

        // ---- Frustum 相交：线性裁剪区间与区域重叠；无界视锥
        const Frustum cube_frustum = MakeCubeFrustum();
        const Line3 axis_line{ Pos3{ -5.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        Geometry3D::LinearInterval clip_out{};
        const bool clip_ok = Geometry3D::intersect(cube_frustum, axis_line, clip_out);
        ExpectTrue(prefix, "intersect3d.frustum_line.clip", clip_ok, "视锥线性裁剪返回 true");
        ExpectNear(prefix, "intersect3d.frustum_line.t_near", clip_out.t_near, 4.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "intersect3d.frustum_line.t_far", clip_out.t_far, 6.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "intersect3d.frustum_aabb.overlap", Geometry3D::intersects(cube_frustum, box), "视锥与盒重叠");
        ExpectTrue(prefix, "intersect3d.frustum_aabb.separated", !Geometry3D::intersects(cube_frustum, box_far), "视锥与盒相离");
        ExpectTrue(prefix, "intersect3d.frustum_sphere.overlap",
                   Geometry3D::intersects(cube_frustum, Sphere3{ Pos3{ 1.5f, 0.0f, 0.0f }, 1.0f }), "视锥与球重叠");
        const Frustum unbounded = MakeUnboundedFrustum();
        Geometry3D::LinearInterval unbounded_clip{};
        ExpectTrue(prefix, "intersect3d.frustum_unbounded.clip_ok",
                   Geometry3D::intersect(unbounded, axis_line, unbounded_clip), "无界视锥的线性裁剪仍可用");
        // 缺 +x 一面 → 半空间为 x <= 1；直线从 (-5,0,0) 沿 +x：t <= 6，下界无界，按契约端点可为 -infinity
        ExpectNear(prefix, "intersect3d.frustum_unbounded.clip_t_far", unbounded_clip.t_far, 6.0, Tol::kParameterAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "intersect3d.frustum_unbounded.clip_t_near_unbounded",
                   unbounded_clip.t_near == -std::numeric_limits<float>::infinity(),
                   "契约：无界视锥的线性裁剪端点可为 ±infinity");
        ExpectTrue(prefix, "intersect3d.frustum_unbounded.region_false",
                   !Geometry3D::intersects(unbounded, box), "无界视锥与区域的相交返回 false（距离平方为 NaN）");
        const Frustum shifted_frustum = MakeCubeFrustumAt(5.0f);
        ExpectTrue(prefix, "intersect3d.frustum_frustum.separated",
                   !Geometry3D::intersects(cube_frustum, shifted_frustum), "两分离视锥不相交");

        // 退化 / 非有限输入（相交层 R1 收敛）
        const Tri3 degenerate_triangle{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 1.0f, 1.0f, 1.0f }, Pos3{ 2.0f, 2.0f, 2.0f } };
        ExpectTrue(prefix, "intersect3d.segment_triangle.degenerate_false", !Geometry3D::intersects(crossing_segment, degenerate_triangle),
                   "退化三角形一律失败");
        const PlanePN nan_plane{ Pos3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, nan, 0.0f } };
        ExpectTrue(prefix, "intersect3d.line_plane.nan_fails", !Geometry3D::intersects(vertical, nan_plane), "NaN 平面失败");
        const Geometry3D::PlanePairIntersection nan_pair = Geometry3D::intersect_pair(nan_plane, plane_x);
        ExpectTrue(prefix, "intersect3d.plane_plane.nan_state_none",
                   nan_pair.state == IntersectionState::None && std::isnan(nan_pair.direction.x()),
                   "富结果对非有限输入返回 state == None 且其余字段全 NaN");
        ExpectTrue(prefix, "intersect3d.state.sentinel_count",
                   static_cast<int>(IntersectionState::Count) == 5, "IntersectionState::Count 是哨兵（5 个合法状态）");
    }

    // ============================================================ 10. Frustum 查询
    template <typename Ref, typename Tol>
    void CheckFrustum(std::string_view prefix)
    {
        using namespace ID::Math;
        const Frustum cube = MakeCubeFrustum();
        ExpectTrue(prefix, "frustum.contains.inside", Geometry3D::contains(cube, Pos3{ 0.25f, -0.5f, 0.75f }), "内部点包含");
        ExpectTrue(prefix, "frustum.contains.outside", !Geometry3D::contains(cube, Pos3{ 2.0f, 0.0f, 0.0f }), "外部点不包含");
        const Pos3 probe{ 2.0f, 0.0f, 0.0f };
        ExpectNear(prefix, "frustum.distance_squared", Geometry3D::distance_squared(cube, probe), Ref::cube_frustum_distance_sq(probe),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "frustum.distance", Geometry3D::distance(cube, probe), std::sqrt(Ref::cube_frustum_distance_sq(probe)),
                   Tol::kGeometryAbs, Tol::kGeometryRel);
        ExpectNear(prefix, "frustum.distance_inside_zero", Geometry3D::distance(cube, Pos3{}), 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Pos3 closest = Geometry3D::closest_point(cube, probe);
        ExpectNear(prefix, "frustum.closest_point.x", closest.x(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "frustum.closest_point.y", closest.y(), 0.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Pos3 diagonal_probe{ 2.0f, 3.0f, 0.0f };
        ExpectNear(prefix, "frustum.distance_diagonal", Geometry3D::distance(cube, diagonal_probe),
                   std::sqrt(Ref::cube_frustum_distance_sq(diagonal_probe)), Tol::kGeometryAbs, Tol::kGeometryRel);
        const Pos3 inside_probe{ 0.25f, -0.5f, 0.75f };
        ExpectTrue(prefix, "frustum.closest_point.inside_is_self", SamePos3(Geometry3D::closest_point(cube, inside_probe), inside_probe),
                   "区域内点的最近点为其自身");
        ExpectTrue(prefix, "frustum.contains.matches_reference",
                   Geometry3D::contains(cube, probe) == Ref::cube_frustum_contains(probe), "contains 与独立参考实现一致");
        const Geometry3D::AABB<Geometry3D::AABBDataStructure::MinMax> bounds = Geometry3D::bounds_of(cube);
        ExpectNear(prefix, "frustum.bounds.min_x", bounds.min.x(), -1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectNear(prefix, "frustum.bounds.max_z", bounds.max.z(), 1.0, Tol::kGeometryAbs, Tol::kExactZeroRel);
        const Frustum shifted = MakeCubeFrustumAt(3.0f);
        // 平移后中心 (3,0,0) 半尺寸 1 → x ∈ [2,4]；到原点的距离 = 2
        ExpectNear(prefix, "frustum.distance_shifted", Geometry3D::distance(shifted, Pos3{ 0.0f, 0.0f, 0.0f }), 2.0,
                   Tol::kGeometryAbs, Tol::kExactZeroRel);
        ExpectTrue(prefix, "frustum.contains.plane_order_independent",
                   Geometry3D::contains(Frustum{ cube.far_plane, cube.near_plane, cube.top, cube.bottom, cube.right, cube.left },
                                        Pos3{ 0.1f, 0.1f, 0.1f }),
                   "平面顺序不约束");
    }

    // ============================================================ 入口
    template <typename Ref, typename Tol>
    void RunMathCorrectness(std::string_view prefix)
    {
        // 本构建未选中的另一个后端：显式记录为 Skip（对象与组合都写明），不给结论
        Skip(Name(prefix, "domain.other_backend_unselected"),
             std::string("本构建组合未选中 ") + BENCHMARK_MATH_OTHER_BACKEND
                 + "（被测对象=" + BENCHMARK_MATH_DOMAIN_NAME + "，后端=" + BENCHMARK_MATH_BACKEND + "）");

        CheckScalar<Ref, Tol>(prefix);
        CheckVector<Ref, Tol>(prefix);
        CheckMatrix<Ref, Tol>(prefix);
        CheckQuaternion<Ref, Tol>(prefix);
        CheckPositionCoordinate<Ref, Tol>(prefix);
        CheckPrimitives<Ref, Tol>(prefix);
        CheckFailureSemantics<Ref, Tol>(prefix);
        CheckProximity<Ref, Tol>(prefix);
        CheckIntersect<Ref, Tol>(prefix);
        CheckFrustum<Ref, Tol>(prefix);

        // 布局与平凡可拷贝契约由本翻译单元的 static_assert 覆盖（见各域的 correctness .cpp）
        Check(true, Name(prefix, "layout.static_asserts_compiled"),
              "sizeof / alignof / trivially_copyable / standard_layout 的契约由本翻译单元的 static_assert 在编译期钉住");
    }
} // namespace ID::Bench::MathCase
