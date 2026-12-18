// `math.simd` 域正确性用例（只在未定义 ID_MATH_NO_SIMD 的默认构建里产生实现）
#if !defined(ID_MATH_NO_SIMD)

#include "math_correctness_template.hpp"
#include "math_reference_simd.hpp"
#include "math_tolerance_simd.hpp"

/**
 *  `math.simd` 域：默认 Release 构建（编译期 SIMD 路径）下的 IDMath 正确性用例。
 *
 *  本翻译单元只包含本域的独立参考实现（`math_reference_simd.hpp`）与冻结容差表
 *  （`math_tolerance_simd.hpp`），与 `math.scalar` 域的实现文件互不包含。
 *
 *  布局与可平凡拷贝契约（README §4）在本文件以 static_assert 钉住；`static_assert` 是编译期
 *  求值，属于契约自检的复核，不是运行期用例（运行用例见 `MathCorrectnessTest`）。
 */

namespace
{
    using namespace ID::Math;
    namespace G2 = ID::Math::Geometry2D;
    namespace G3 = ID::Math::Geometry3D;

    // ---- 容器与四元数
    static_assert(sizeof(Vec2) == 8 && alignof(Vec2) == 4, "Vec2 布局");
    static_assert(sizeof(Vec3) == 12 && alignof(Vec3) == 4, "Vec3 保持 12 字节自然对齐");
    static_assert(sizeof(Vec4) == 16 && alignof(Vec4) == 16, "Vec4 布局");
    static_assert(sizeof(Vec2d) == 16 && sizeof(Vec3d) == 24 && sizeof(Vec4d) == 32, "double 向量布局");
    static_assert(alignof(Vec3d) == 8 && alignof(Vec4d) == 16, "double 向量对齐");
    static_assert(sizeof(Mat2) == 16 && alignof(Mat2) == 16, "Mat2 布局");
    static_assert(sizeof(Mat3) == 36 && alignof(Mat3) == 4, "Mat3 布局");
    static_assert(sizeof(Mat4) == 64 && alignof(Mat4) == 16, "Mat4 布局");
    static_assert(sizeof(Mat2d) == 32 && sizeof(Mat3d) == 72 && sizeof(Mat4d) == 128, "double 矩阵布局");
    static_assert(sizeof(Quat) == 16 && alignof(Quat) == 16 && std::is_trivially_copyable_v<Quat>, "Quat 布局");
    static_assert(sizeof(Quatd) == 32 && alignof(Quatd) == 16, "Quatd 布局");
    static_assert(sizeof(AxisAngle<float>) == 16 && sizeof(EulerAngles<float>) == 12, "轴角 / 欧拉角载体布局");
    static_assert(sizeof(TwistSwing<float>) == 32 && sizeof(OrthonormalBasis<float>) == 24, "twist-swing / 正交基载体布局");
    static_assert(sizeof(Trs<float>) == 48 && alignof(Trs<float>) == 16, "Trs 布局");
    static_assert(sizeof(G2::Position) == 8 && sizeof(G3::Position) == 12, "点布局与同维向量一致");
    static_assert(sizeof(G3::Coordinate) == 32 && alignof(G3::Coordinate) == 16, "标架布局");
    static_assert(sizeof(PlaneSide) == 1 && sizeof(IntersectionState) == 1, "枚举底层类型为 1 字节");

    // ---- 图元数据载体
    static_assert(sizeof(G2::Ray) == 16 && sizeof(G2::Triangle<G2::TriangleDataStructure::ThreePoints>) == 24, "2D 线性 / 三角形布局");
    static_assert(sizeof(G2::AABB<G2::AABBDataStructure::MinMax>) == 16, "2D AABB 布局");
    static_assert(sizeof(G2::OBB<G2::OBBDataStructure::CenterAndAxes>) == 32, "2D OBB 布局");
    static_assert(sizeof(G2::Circle) == 12, "2D 圆布局");
    static_assert(sizeof(G3::Ray) == 24 && sizeof(G3::Plane<G3::PlaneDataStructure::PointAndNormal>) == 24, "3D 线性 / 平面布局");
    static_assert(sizeof(G3::Plane<G3::PlaneDataStructure::NormalAndOffset>) == 16, "3D 平面（法向 + 偏移）布局");
    static_assert(sizeof(G3::Triangle<G3::TriangleDataStructure::ThreePoints>) == 36, "3D 三角形布局");
    static_assert(sizeof(G3::AABB<G3::AABBDataStructure::MinMax>) == 24, "3D AABB 布局");
    static_assert(sizeof(G3::OBB<G3::OBBDataStructure::CenterAndAxes>) == 60, "3D OBB（轴表示）布局");
    static_assert(sizeof(G3::OBB<G3::OBBDataStructure::CenterHalfExtentOrientation>) == 48
                      && alignof(G3::OBB<G3::OBBDataStructure::CenterHalfExtentOrientation>) == 16,
                  "3D OBB（朝向表示）布局");
    static_assert(sizeof(G3::Sphere) == 16 && sizeof(G3::Frustum) == 144, "3D 球 / 视锥布局");
    static_assert(std::is_trivially_copyable_v<G3::Frustum> && std::is_standard_layout_v<G3::Frustum>, "视锥是平凡可拷贝 standard layout");

    // ---- 相交与最近点结果
    static_assert(sizeof(G2::LinearIntersection) == 16 && sizeof(G2::CircleIntersection) == 16, "2D 相交结果布局");
    static_assert(sizeof(G2::LinearInterval) == 8 && sizeof(G3::LinearInterval) == 8, "区间结果布局");
    static_assert(sizeof(G3::LinearIntersection) == 16 && sizeof(G3::LinearTriangleIntersection) == 24, "3D 相交结果布局");
    static_assert(sizeof(G2::LinearPairIntersection) == 40 && std::is_trivially_copyable_v<G2::LinearPairIntersection>,
                  "2D 三态富结果形态");
    static_assert(sizeof(G3::LinearPairIntersection) == 48 && std::is_trivially_copyable_v<G3::LinearPairIntersection>,
                  "3D 三态富结果形态");
    static_assert(sizeof(G3::PlanePairIntersection) == 28 && std::is_trivially_copyable_v<G3::PlanePairIntersection>,
                  "平面 × 平面结果形态");
    static_assert(sizeof(G2::ProximityResult) == 28 && sizeof(G3::ProximityResult) == 36, "最近点结果布局");
    static_assert(std::is_trivially_copyable_v<G3::ProximityResult> && std::is_standard_layout_v<G3::ProximityResult>,
                  "最近点结果是平凡可拷贝 standard layout");
} // namespace

namespace ID::Bench
{
    void MathCorrectnessTest() noexcept
    {
        MathCase::RunMathCorrectness<MathSimdReference, MathSimdTolerances>(BENCHMARK_MATH_CASE_PREFIX);
    }
} // namespace ID::Bench

#endif
