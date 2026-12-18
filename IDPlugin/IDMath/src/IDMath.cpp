/**
 *  IDMath 的契约自检翻译单元。
 *
 *  本插件是“模板与 constexpr 留在头里、少量运行期实现放在 src”的混合形态，本 TU 只做两件事：
 *  1. 作为库目标的锚点翻译单元（插件构建要求每个目标至少有一个源文件）；
 *  2. 把 README 里承诺过的公开契约变成 `static_assert`：布局（`sizeof` / `alignof`）、
 *     平凡可拷贝、standard layout，以及“标量实现可在常量表达式里求值”（含标量常量 / 角度
 *     折回 / 分类、向量与四元数零安全入口、POD 载体、点与标架模板化、TRS 分解往返、
 *     2D / 3D 齐次变换与法线矩阵、标架往返与仿射求逆）；图元的数据表示同样按这三类断言固定，
 *     并额外断言 `convert_structure` 的常量表达式往返；图元运算（退化判定、包围盒、包含、
 *     最近点、距离 / 面积 / 法线 / 重心坐标）、图元对最近点 / 距离（`ProximityResult` 与
 *     2D / 3D 代表对）、图元相交的结果类型 / 三态富结果与常量表达式代表例、`Frustum` 查询 /
 *     相交 / 距离与几何容差口径也在常量表达式里自检。
 *     这些承诺一旦被后来的改动破坏，在构建库的时候就会先失败，
 *     而不是等到消费者在别的配置下踩坑。
 *
 *  真正的运行期实现只有 `src/Container/Quaternion.cpp`：`from_axis_angle` /
 *  `try_from_axis_angle` / `from_euler_xyz` / `slerp` / `angle_between` / `to_axis_angle` /
 *  `to_euler_xyz` / `exp` / `log`（依赖 sin/cos/acos/atan2/exp），文件末尾为 `float` /
 *  `double` 显式实例化。
 */

#include "IDMath.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <span>

namespace ID::Math::Detail
{
    // ---------------------------------------------------------------- 布局契约
    // Vec4 / Mat4 / Mat2 / Quat 对齐到 16；Vec3 保持 12 字节自然对齐（可直接上传顶点缓冲）。
    static_assert(sizeof(Vec2) == 8 && alignof(Vec2) == alignof(float));
    static_assert(sizeof(Vec3) == 12 && alignof(Vec3) == alignof(float));
    static_assert(sizeof(Vec4) == 16 && alignof(Vec4) == 16);

    static_assert(sizeof(Vec2d) == 16 && alignof(Vec2d) == alignof(double));
    static_assert(sizeof(Vec3d) == 24 && alignof(Vec3d) == alignof(double));
    static_assert(sizeof(Vec4d) == 32 && alignof(Vec4d) == 16);

    static_assert(sizeof(Mat2) == 16 && alignof(Mat2) == 16);
    static_assert(sizeof(Mat3) == 36 && alignof(Mat3) == alignof(float));
    static_assert(sizeof(Mat4) == 64 && alignof(Mat4) == 16);

    static_assert(sizeof(Mat2d) == 32 && alignof(Mat2d) == 16);
    static_assert(sizeof(Mat3d) == 72 && alignof(Mat3d) == alignof(double));
    static_assert(sizeof(Mat4d) == 128 && alignof(Mat4d) == 16);

    static_assert(sizeof(Quat) == 16 && alignof(Quat) == 16);
    static_assert(sizeof(Quatd) == 32 && alignof(Quatd) == 16);

    // ContainerWrapper 系列与内层容器布局一致，可以直接 memcpy / 上传
    static_assert(sizeof(Geometry2D::Position) == sizeof(Vec2));
    static_assert(sizeof(Geometry3D::Position) == sizeof(Vec3));

    // 刚体标架：Quat（16B、alignas(16)）在前、Position（12B、自然对齐）在后
    static_assert(sizeof(Geometry3D::Coordinate) == 32 && alignof(Geometry3D::Coordinate) == 16);

    // ---------------------------------------------------------------- 平凡可拷贝与 standard layout
    static_assert(std::is_trivially_copyable_v<Vec4>);
    static_assert(std::is_trivially_copyable_v<Mat4>);
    static_assert(std::is_trivially_copyable_v<Quat>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::Position>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Position>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Coordinate>);

    static_assert(std::is_standard_layout_v<Geometry2D::Position>);
    static_assert(std::is_standard_layout_v<Geometry3D::Position>);
    static_assert(std::is_standard_layout_v<Geometry3D::Coordinate>);

    // ---------------------------------------------------------------- 常量表达式
    // C++20 的 std::sqrt 不是 constexpr，这里验证库内的常量版本确实可用。
    static_assert(Vec3{ 3, 4, 0 }.length() == 5.0f);
    static_assert(Vec3d{ 0, 3, 4 }.length() == 5.0);
    static_assert(Mat3::identity().determinant() == 1.0f);
    static_assert(Quat::identity().w() == 1.0f);

    // 标架往返：local -> parent -> local 是恒等。用 180° 绕 Z 的朝向
    // （旋转分量全为 ±1），整条链路都是精确运算，因此可以逐位比较。
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Coordinate frame{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, Quat{ 0.0f, 0.0f, 1.0f, 0.0f } };
        constexpr Geometry3D::Position local{ 7.0f, 11.0f, 13.0f };
        const Geometry3D::Position back = frame.to_local(frame.to_parent(local));
        return back.x() == local.x() && back.y() == local.y() && back.z() == local.z();
    }());

    // 仿射求逆：identity 与平移必须逐位精确，一般仿射（旋转 × 缩放 × 平移）必须满足 M·M⁻¹ ≈ I。
    // 三条输入都满足 is_affine，因此走的是 4x4 的仿射快路径。
    static_assert([]() constexpr noexcept -> bool {
        Mat4 identity_inverse;
        if (!Mat4::identity().invert(identity_inverse))
        {
            return false;
        }
        for (std::size_t i = 0; i < 16; ++i)
        {
            if (identity_inverse.data()[i] != Mat4::identity().data()[i])
            {
                return false;
            }
        }

        Mat4 translation_inverse;
        if (!translation(Vec3{ 1.0f, 2.0f, 3.0f }).invert(translation_inverse))
        {
            return false;
        }
        if (translation_inverse(0, 3) != -1.0f || translation_inverse(1, 3) != -2.0f || translation_inverse(2, 3) != -3.0f)
        {
            return false;
        }

        const Mat4 affine = translation(Vec3{ 4.0f, -2.0f, 7.0f })
                          * scaling(Vec3{ 2.0f, 0.5f, 3.0f })
                          * Quat{ 0.0f, 0.0f, 1.0f, 0.0f }.to_matrix4();
        Mat4 affine_inverse;
        if (!affine.invert(affine_inverse))
        {
            return false;
        }

        // 往返乘积的舍入上界：单精度下 3x3 求逆 + 两次乘法链，给 1e-5 的余量
        const Mat4  product = affine * affine_inverse;
        const Mat4  unit    = Mat4::identity();
        const float tolerance = 1e-5f;
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t col = 0; col < 4; ++col)
            {
                if (!is_close(product(row, col), unit(row, col), tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }());

    // ---------------------------------------------------------------- 图元布局契约
    // 2D：位置 8 字节、Vec2 8 字节，均自然对齐
    static_assert(sizeof(Geometry2D::Ray) == 16 && alignof(Geometry2D::Ray) == alignof(float));
    static_assert(sizeof(Geometry2D::Line2P) == 16 && alignof(Geometry2D::Line2P) == alignof(float));
    static_assert(sizeof(Geometry2D::LinePV) == 16 && alignof(Geometry2D::LinePV) == alignof(float));
    static_assert(sizeof(Geometry2D::LinePN) == 16 && alignof(Geometry2D::LinePN) == alignof(float));
    static_assert(sizeof(Geometry2D::Triangle3P) == 24 && alignof(Geometry2D::Triangle3P) == alignof(float));
    static_assert(sizeof(Geometry2D::TrianglePE) == 24 && alignof(Geometry2D::TrianglePE) == alignof(float));
    static_assert(sizeof(Geometry2D::AABBMinMax) == 16 && alignof(Geometry2D::AABBMinMax) == alignof(float));
    static_assert(sizeof(Geometry2D::AABBCenterHalfExtent) == 16 && alignof(Geometry2D::AABBCenterHalfExtent) == alignof(float));
    static_assert(sizeof(Geometry2D::OBBCenterAxes) == 32 && alignof(Geometry2D::OBBCenterAxes) == alignof(float));
    static_assert(sizeof(Geometry2D::OBBCenterXAxis) == 24 && alignof(Geometry2D::OBBCenterXAxis) == alignof(float));
    static_assert(sizeof(Geometry2D::Circle) == 12 && alignof(Geometry2D::Circle) == alignof(float));
    // Polygon 就是一个 std::span，不写死字节数（指针宽度依赖位宽）
    static_assert(sizeof(Geometry2D::Polygon) == sizeof(std::span<const Geometry2D::Position>));
    static_assert(alignof(Geometry2D::Polygon) == alignof(std::span<const Geometry2D::Position>));

    // 3D：位置 12 字节、Vec3 12 字节；Quat 使 OBB 朝向表示的尺寸与对齐到 16
    static_assert(sizeof(Geometry3D::Ray) == 24 && alignof(Geometry3D::Ray) == alignof(float));
    static_assert(sizeof(Geometry3D::Line2P) == 24 && alignof(Geometry3D::Line2P) == alignof(float));
    static_assert(sizeof(Geometry3D::LinePV) == 24 && alignof(Geometry3D::LinePV) == alignof(float));
    static_assert(sizeof(Geometry3D::PlanePN) == 24 && alignof(Geometry3D::PlanePN) == alignof(float));
    static_assert(sizeof(Geometry3D::PlaneNO) == 16 && alignof(Geometry3D::PlaneNO) == alignof(float));
    static_assert(sizeof(Geometry3D::Triangle3P) == 36 && alignof(Geometry3D::Triangle3P) == alignof(float));
    static_assert(sizeof(Geometry3D::TrianglePE) == 36 && alignof(Geometry3D::TrianglePE) == alignof(float));
    static_assert(sizeof(Geometry3D::AABBMinMax) == 24 && alignof(Geometry3D::AABBMinMax) == alignof(float));
    static_assert(sizeof(Geometry3D::AABBCenterHalfExtent) == 24 && alignof(Geometry3D::AABBCenterHalfExtent) == alignof(float));
    static_assert(sizeof(Geometry3D::OBBCenterAxes) == 60 && alignof(Geometry3D::OBBCenterAxes) == alignof(float));
    static_assert(sizeof(Geometry3D::OBBCenterHalfExtentOrientation) == 48 && alignof(Geometry3D::OBBCenterHalfExtentOrientation) == 16);
    static_assert(sizeof(Geometry3D::Sphere) == 16 && alignof(Geometry3D::Sphere) == alignof(float));
    static_assert(sizeof(Geometry3D::Frustum) == 144 && alignof(Geometry3D::Frustum) == alignof(float));

    // ---------------------------------------------------------------- 图元：平凡可拷贝与 standard layout
    static_assert(std::is_trivially_copyable_v<Geometry2D::Ray>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::Line2P>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::LinePV>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::LinePN>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::Triangle3P>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::TrianglePE>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::AABBMinMax>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::AABBCenterHalfExtent>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::OBBCenterAxes>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::OBBCenterXAxis>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::Circle>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::Polygon>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Ray>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Line2P>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::LinePV>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::PlanePN>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::PlaneNO>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Triangle3P>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::TrianglePE>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::AABBMinMax>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::AABBCenterHalfExtent>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::OBBCenterAxes>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::OBBCenterHalfExtentOrientation>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Sphere>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Frustum>);

    static_assert(std::is_standard_layout_v<Geometry2D::Ray>);
    static_assert(std::is_standard_layout_v<Geometry2D::Line2P>);
    static_assert(std::is_standard_layout_v<Geometry2D::LinePV>);
    static_assert(std::is_standard_layout_v<Geometry2D::LinePN>);
    static_assert(std::is_standard_layout_v<Geometry2D::Triangle3P>);
    static_assert(std::is_standard_layout_v<Geometry2D::TrianglePE>);
    static_assert(std::is_standard_layout_v<Geometry2D::AABBMinMax>);
    static_assert(std::is_standard_layout_v<Geometry2D::AABBCenterHalfExtent>);
    static_assert(std::is_standard_layout_v<Geometry2D::OBBCenterAxes>);
    static_assert(std::is_standard_layout_v<Geometry2D::OBBCenterXAxis>);
    static_assert(std::is_standard_layout_v<Geometry2D::Circle>);
    static_assert(std::is_standard_layout_v<Geometry2D::Polygon>);
    static_assert(std::is_standard_layout_v<Geometry3D::Ray>);
    static_assert(std::is_standard_layout_v<Geometry3D::Line2P>);
    static_assert(std::is_standard_layout_v<Geometry3D::LinePV>);
    static_assert(std::is_standard_layout_v<Geometry3D::PlanePN>);
    static_assert(std::is_standard_layout_v<Geometry3D::PlaneNO>);
    static_assert(std::is_standard_layout_v<Geometry3D::Triangle3P>);
    static_assert(std::is_standard_layout_v<Geometry3D::TrianglePE>);
    static_assert(std::is_standard_layout_v<Geometry3D::AABBMinMax>);
    static_assert(std::is_standard_layout_v<Geometry3D::AABBCenterHalfExtent>);
    static_assert(std::is_standard_layout_v<Geometry3D::OBBCenterAxes>);
    static_assert(std::is_standard_layout_v<Geometry3D::OBBCenterHalfExtentOrientation>);
    static_assert(std::is_standard_layout_v<Geometry3D::Sphere>);
    static_assert(std::is_standard_layout_v<Geometry3D::Frustum>);

    // ---------------------------------------------------------------- 图元：常量表达式往返（精确算术输入，逐位比较）
    // 断言用的逐位比较辅助，只在本 TU 使用
    constexpr bool same_bits(const Geometry2D::Position& a, const Geometry2D::Position& b) noexcept
    {
        return a.x() == b.x() && a.y() == b.y();
    }

    constexpr bool same_bits(const Geometry3D::Position& a, const Geometry3D::Position& b) noexcept
    {
        return a.x() == b.x() && a.y() == b.y() && a.z() == b.z();
    }

    constexpr bool same_bits(const Vec2& a, const Vec2& b) noexcept
    {
        return a[0] == b[0] && a[1] == b[1];
    }

    constexpr bool same_bits(const Vec3& a, const Vec3& b) noexcept
    {
        return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
    }

    // Line 2D：TwoPoints ↔ PointAndDirection 往返
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Line2P line{ Geometry2D::Position{ 1.0f, 2.0f }, Geometry2D::Position{ 4.0f, 6.0f } };
        const Geometry2D::LinePV pv = Geometry2D::convert_structure<Geometry2D::LineDataStructure::TwoPoints, Geometry2D::LineDataStructure::PointAndDirection>(line);
        const Geometry2D::Line2P back = Geometry2D::convert_structure<Geometry2D::LineDataStructure::PointAndDirection, Geometry2D::LineDataStructure::TwoPoints>(pv);
        return same_bits(back.first, line.first) && same_bits(back.second, line.second);
    }());

    // Line 2D：PointAndNormal → PointAndDirection → PointAndNormal 往返（法向 (3, 4) 经顺 / 逆时针 90° 精确还原）
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::LinePN line{ Geometry2D::Position{ 1.0f, 2.0f }, Vec2{ 3.0f, 4.0f } };
        const Geometry2D::LinePV pv = Geometry2D::convert_structure<Geometry2D::LineDataStructure::PointAndNormal, Geometry2D::LineDataStructure::PointAndDirection>(line);
        const Geometry2D::LinePN back = Geometry2D::convert_structure<Geometry2D::LineDataStructure::PointAndDirection, Geometry2D::LineDataStructure::PointAndNormal>(pv);
        return same_bits(back.point, line.point) && same_bits(back.normal, line.normal);
    }());

    // Line 3D：TwoPoints ↔ PointAndDirection 往返
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Line2P line{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, Geometry3D::Position{ 4.0f, 8.0f, 15.0f } };
        const Geometry3D::LinePV pv = Geometry3D::convert_structure<Geometry3D::LineDataStructure::TwoPoints, Geometry3D::LineDataStructure::PointAndDirection>(line);
        const Geometry3D::Line2P back = Geometry3D::convert_structure<Geometry3D::LineDataStructure::PointAndDirection, Geometry3D::LineDataStructure::TwoPoints>(pv);
        return same_bits(back.first, line.first) && same_bits(back.second, line.second);
    }());

    // Triangle 2D / 3D：ThreePoints ↔ PointAndEdges 往返
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Triangle3P triangle{ Geometry2D::Position{ 1.0f, 2.0f }, Geometry2D::Position{ 4.0f, 6.0f }, Geometry2D::Position{ 7.0f, 3.0f } };
        const Geometry2D::TrianglePE edges = Geometry2D::convert_structure<Geometry2D::TriangleDataStructure::ThreePoints, Geometry2D::TriangleDataStructure::PointAndEdges>(triangle);
        const Geometry2D::Triangle3P back = Geometry2D::convert_structure<Geometry2D::TriangleDataStructure::PointAndEdges, Geometry2D::TriangleDataStructure::ThreePoints>(edges);
        return same_bits(back.vertex_a, triangle.vertex_a) && same_bits(back.vertex_b, triangle.vertex_b) && same_bits(back.vertex_c, triangle.vertex_c);
    }());

    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Triangle3P triangle{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, Geometry3D::Position{ 4.0f, 6.0f, 9.0f }, Geometry3D::Position{ 7.0f, 3.0f, 5.0f } };
        const Geometry3D::TrianglePE edges = Geometry3D::convert_structure<Geometry3D::TriangleDataStructure::ThreePoints, Geometry3D::TriangleDataStructure::PointAndEdges>(triangle);
        const Geometry3D::Triangle3P back = Geometry3D::convert_structure<Geometry3D::TriangleDataStructure::PointAndEdges, Geometry3D::TriangleDataStructure::ThreePoints>(edges);
        return same_bits(back.vertex_a, triangle.vertex_a) && same_bits(back.vertex_b, triangle.vertex_b) && same_bits(back.vertex_c, triangle.vertex_c);
    }());

    // AABB 2D / 3D：MinMax ↔ CenterAndHalfExtent 往返（差值为偶数，0.5f 乘法精确）
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::AABBMinMax box{ Geometry2D::Position{ 1.0f, 2.0f }, Geometry2D::Position{ 5.0f, 8.0f } };
        const Geometry2D::AABBCenterHalfExtent centered = Geometry2D::convert_structure<Geometry2D::AABBDataStructure::MinMax, Geometry2D::AABBDataStructure::CenterAndHalfExtent>(box);
        const Geometry2D::AABBMinMax back = Geometry2D::convert_structure<Geometry2D::AABBDataStructure::CenterAndHalfExtent, Geometry2D::AABBDataStructure::MinMax>(centered);
        return same_bits(back.min, box.min) && same_bits(back.max, box.max);
    }());

    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::AABBMinMax box{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, Geometry3D::Position{ 5.0f, 8.0f, 11.0f } };
        const Geometry3D::AABBCenterHalfExtent centered = Geometry3D::convert_structure<Geometry3D::AABBDataStructure::MinMax, Geometry3D::AABBDataStructure::CenterAndHalfExtent>(box);
        const Geometry3D::AABBMinMax back = Geometry3D::convert_structure<Geometry3D::AABBDataStructure::CenterAndHalfExtent, Geometry3D::AABBDataStructure::MinMax>(centered);
        return same_bits(back.min, box.min) && same_bits(back.max, box.max);
    }());

    // OBB 2D：CenterAndAxes ↔ CenterAndXAxis 往返（轴用精确基 (1,0) / (0,1)）
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::OBBCenterAxes obb{ Geometry2D::Position{ 4.0f, 5.0f }, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ 2.0f, 3.0f } };
        const Geometry2D::OBBCenterXAxis x_axis = Geometry2D::convert_structure<Geometry2D::OBBDataStructure::CenterAndAxes, Geometry2D::OBBDataStructure::CenterAndXAxis>(obb);
        const Geometry2D::OBBCenterAxes back = Geometry2D::convert_structure<Geometry2D::OBBDataStructure::CenterAndXAxis, Geometry2D::OBBDataStructure::CenterAndAxes>(x_axis);
        return same_bits(back.center, obb.center) && same_bits(back.axis_x, obb.axis_x)
            && same_bits(back.axis_y, obb.axis_y) && same_bits(back.half_extent, obb.half_extent);
    }());

    // OBB 3D：朝向 Quat{ 0, 0, 1, 0 }（绕 Z 180°）往返，四元数分量逐位相等
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::OBBCenterHalfExtentOrientation obb{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, Quat{ 0.0f, 0.0f, 1.0f, 0.0f }, Vec3{ 2.0f, 3.0f, 4.0f } };
        const Geometry3D::OBBCenterAxes axes = Geometry3D::convert_structure<Geometry3D::OBBDataStructure::CenterHalfExtentOrientation, Geometry3D::OBBDataStructure::CenterAndAxes>(obb);
        const Geometry3D::OBBCenterHalfExtentOrientation back = Geometry3D::convert_structure<Geometry3D::OBBDataStructure::CenterAndAxes, Geometry3D::OBBDataStructure::CenterHalfExtentOrientation>(axes);
        return back.orientation.x() == obb.orientation.x() && back.orientation.y() == obb.orientation.y()
            && back.orientation.z() == obb.orientation.z() && back.orientation.w() == obb.orientation.w()
            && same_bits(back.center, obb.center) && same_bits(back.half_extent, obb.half_extent);
    }());

    // Plane：dot(normal, x) + offset == 0；(1,2,3) 与 normal (0,0,1) 得 offset = -3，转回后 z = 3
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::PlanePN plane{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const Geometry3D::PlaneNO normal_offset = Geometry3D::convert_structure<Geometry3D::PlaneDataStructure::PointAndNormal, Geometry3D::PlaneDataStructure::NormalAndOffset>(plane);
        if (normal_offset.offset != -3.0f)
        {
            return false;
        }
        const Geometry3D::PlanePN back = Geometry3D::convert_structure<Geometry3D::PlaneDataStructure::NormalAndOffset, Geometry3D::PlaneDataStructure::PointAndNormal>(normal_offset);
        return back.point.z() == 3.0f && same_bits(back.normal, plane.normal);
    }());

    // ---------------------------------------------------------------- 图元运算：容差口径与常量表达式自检
    // 断言用坐标都是精确可表示的 0 / 1 / 整数与半整数，或有精确二进制结果的除法（1/4、3/8）。
    // 容差常量与 `geometry_tolerance` 的尺度化规则
    static_assert(kGeometryZeroTolerance == 1e-6f && kGeometryZeroToleranceSquared == 1e-12f
                  && kGeometryRelativeEpsilon == 1e-5f);
    static_assert(geometry_tolerance(0.0f) == 1e-5f && geometry_tolerance(0.7f) == 1e-5f && geometry_tolerance(-1.0f) == 1e-5f);
    static_assert(geometry_tolerance(100.0f) == 1e-5f * 100.0f && geometry_tolerance(-100.0f) == 1e-5f * 100.0f);

    // Segment 2D：退化判定正 / 反例、包围盒、最近点（区间内 / 夹到端点）、距离、边界容差、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Segment2P segment{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 4.0f, 0.0f } };
        constexpr Geometry2D::Segment2P degenerate{ Geometry2D::Position{ 1.0f, 1.0f }, Geometry2D::Position{ 1.0f, 1.0f } };
        if (Geometry2D::is_degenerate(segment) || !Geometry2D::is_degenerate(degenerate))
        {
            return false;
        }
        const Geometry2D::AABBMinMax box = Geometry2D::bounds_of(segment);
        if (!same_bits(box.min, Geometry2D::Position{ 0.0f, 0.0f }) || !same_bits(box.max, Geometry2D::Position{ 4.0f, 0.0f }))
        {
            return false;
        }
        if (!same_bits(Geometry2D::closest_point(segment, Geometry2D::Position{ 2.0f, 3.0f }), Geometry2D::Position{ 2.0f, 0.0f })
            || !same_bits(Geometry2D::closest_point(segment, Geometry2D::Position{ 9.0f, 0.0f }), Geometry2D::Position{ 4.0f, 0.0f }))
        {
            return false;
        }
        if (Geometry2D::distance_squared(segment, Geometry2D::Position{ 2.0f, 3.0f }) != 9.0f
            || Geometry2D::distance(segment, Geometry2D::Position{ 2.0f, 3.0f }) != 3.0f)
        {
            return false;
        }
        // 边界容差：scale = 4 → tol = 4e-5；偏移 1e-5 在内、偏移 1e-3 在外
        if (!Geometry2D::contains(segment, Geometry2D::Position{ 2.0f, 1e-5f })
            || Geometry2D::contains(segment, Geometry2D::Position{ 2.0f, 1e-3f }))
        {
            return false;
        }
        const float degenerate_distance = Geometry2D::distance(degenerate, Geometry2D::Position{ 1.0f, 1.0f });
        const Geometry2D::Position degenerate_point = Geometry2D::closest_point(degenerate, Geometry2D::Position{ 1.0f, 1.0f });
        return !Geometry2D::contains(degenerate, Geometry2D::Position{ 1.0f, 1.0f })
            && degenerate_distance != degenerate_distance
            && degenerate_point.x() != degenerate_point.x() && degenerate_point.y() != degenerate_point.y();
    }());

    // Ray 2D：退化判定、最近点（参数不夹到负）、距离、端点外侧、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Ray ray{ Geometry2D::Position{ 0.0f, 0.0f }, Vec2{ 1.0f, 0.0f } };
        constexpr Geometry2D::Ray degenerate{ Geometry2D::Position{ 0.0f, 0.0f }, Vec2{ 0.0f, 0.0f } };
        if (Geometry2D::is_degenerate(ray) || !Geometry2D::is_degenerate(degenerate))
        {
            return false;
        }
        const float degenerate_distance = Geometry2D::distance(degenerate, Geometry2D::Position{ 0.0f, 0.0f });
        return same_bits(Geometry2D::closest_point(ray, Geometry2D::Position{ 3.0f, 2.0f }), Geometry2D::Position{ 3.0f, 0.0f })
            && same_bits(Geometry2D::closest_point(ray, Geometry2D::Position{ -3.0f, 2.0f }), Geometry2D::Position{ 0.0f, 0.0f })
            && Geometry2D::distance_squared(ray, Geometry2D::Position{ 3.0f, 2.0f }) == 4.0f
            && Geometry2D::distance(ray, Geometry2D::Position{ 3.0f, 2.0f }) == 2.0f
            && Geometry2D::contains(ray, Geometry2D::Position{ 5.0f, 0.0f })
            && !Geometry2D::contains(ray, Geometry2D::Position{ -1.0f, 0.0f })
            && !Geometry2D::contains(degenerate, Geometry2D::Position{ 0.0f, 0.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // Line 2D：退化判定、无界投影、距离、包含、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Line2P line{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 0.0f, 2.0f } };
        constexpr Geometry2D::Line2P degenerate{ Geometry2D::Position{ 1.0f, 1.0f }, Geometry2D::Position{ 1.0f, 1.0f } };
        return !Geometry2D::is_degenerate(line) && Geometry2D::is_degenerate(degenerate)
            && same_bits(Geometry2D::closest_point(line, Geometry2D::Position{ 3.0f, 5.0f }), Geometry2D::Position{ 0.0f, 5.0f })
            && Geometry2D::distance_squared(line, Geometry2D::Position{ 3.0f, 5.0f }) == 9.0f
            && Geometry2D::distance(line, Geometry2D::Position{ 3.0f, 5.0f }) == 3.0f
            && Geometry2D::contains(line, Geometry2D::Position{ 0.0f, -100.0f })
            && !Geometry2D::contains(line, Geometry2D::Position{ 1.0f, 0.0f })
            && !Geometry2D::contains(degenerate, Geometry2D::Position{ 1.0f, 1.0f });
    }());

    // Triangle 2D：退化判定、包围盒、面积、重心坐标、内部 / 外部最近点、距离、边界容差、退化 NaN
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Triangle3P triangle{ Geometry2D::Position{ 0.0f, 0.0f },
                                                  Geometry2D::Position{ 4.0f, 0.0f },
                                                  Geometry2D::Position{ 0.0f, 4.0f } };
        constexpr Geometry2D::Triangle3P collinear{ Geometry2D::Position{ 0.0f, 0.0f },
                                                   Geometry2D::Position{ 1.0f, 1.0f },
                                                   Geometry2D::Position{ 2.0f, 2.0f } };
        if (Geometry2D::is_degenerate(triangle) || !Geometry2D::is_degenerate(collinear))
        {
            return false;
        }
        const Geometry2D::AABBMinMax box = Geometry2D::bounds_of(triangle);
        if (!same_bits(box.min, Geometry2D::Position{ 0.0f, 0.0f }) || !same_bits(box.max, Geometry2D::Position{ 4.0f, 4.0f }))
        {
            return false;
        }
        if (Geometry2D::area(triangle) != 8.0f
            || !same_bits(Geometry2D::barycentric(triangle, Geometry2D::Position{ 1.0f, 1.0f }), Vec3{ 0.5f, 0.25f, 0.25f }))
        {
            return false;
        }
        if (!same_bits(Geometry2D::closest_point(triangle, Geometry2D::Position{ 1.0f, 1.0f }), Geometry2D::Position{ 1.0f, 1.0f })
            || !same_bits(Geometry2D::closest_point(triangle, Geometry2D::Position{ 5.0f, 0.0f }), Geometry2D::Position{ 4.0f, 0.0f })
            || Geometry2D::distance_squared(triangle, Geometry2D::Position{ 5.0f, 0.0f }) != 1.0f
            || Geometry2D::distance(triangle, Geometry2D::Position{ 5.0f, 0.0f }) != 1.0f)
        {
            return false;
        }
        // 内部、外部、边界容差内（scale = 4 → tol = 4e-5）
        if (!Geometry2D::contains(triangle, Geometry2D::Position{ 1.0f, 1.0f })
            || Geometry2D::contains(triangle, Geometry2D::Position{ 5.0f, 0.0f })
            || !Geometry2D::contains(triangle, Geometry2D::Position{ 0.0f, -1e-5f })
            || Geometry2D::contains(triangle, Geometry2D::Position{ 0.0f, -1e-3f }))
        {
            return false;
        }
        const float degenerate_area = Geometry2D::area(collinear);
        const Vec3 degenerate_weights = Geometry2D::barycentric(collinear, Geometry2D::Position{ 1.0f, 1.0f });
        return degenerate_area != degenerate_area && degenerate_weights[0] != degenerate_weights[0];
    }());

    // AABB 2D：两种表示的退化判定、`bounds_of` 换算、包含、逐轴夹取最近点、距离、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::AABBMinMax box{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 4.0f, 2.0f } };
        constexpr Geometry2D::AABBMinMax degenerate{ Geometry2D::Position{ 1.0f, 1.0f }, Geometry2D::Position{ 0.0f, 0.0f } };
        constexpr Geometry2D::AABBCenterHalfExtent centered{ Geometry2D::Position{ 2.0f, 1.0f }, Vec2{ 2.0f, 1.0f } };
        if (Geometry2D::is_degenerate(box) || !Geometry2D::is_degenerate(degenerate) || Geometry2D::is_degenerate(centered))
        {
            return false;
        }
        const Geometry2D::AABBMinMax from_centered = Geometry2D::bounds_of(centered);
        if (!same_bits(from_centered.min, box.min) || !same_bits(from_centered.max, box.max))
        {
            return false;
        }
        const float degenerate_distance = Geometry2D::distance(degenerate, Geometry2D::Position{ 1.0f, 1.0f });
        return same_bits(Geometry2D::closest_point(box, Geometry2D::Position{ 5.0f, 1.0f }), Geometry2D::Position{ 4.0f, 1.0f })
            && same_bits(Geometry2D::closest_point(box, Geometry2D::Position{ 1.0f, 1.0f }), Geometry2D::Position{ 1.0f, 1.0f })
            && Geometry2D::distance_squared(box, Geometry2D::Position{ 5.0f, 1.0f }) == 1.0f
            && Geometry2D::distance(box, Geometry2D::Position{ 5.0f, 1.0f }) == 1.0f
            && Geometry2D::contains(box, Geometry2D::Position{ 4.0f, 2.0f })
            && !Geometry2D::contains(box, Geometry2D::Position{ 4.5f, 1.0f })
            && !Geometry2D::contains(degenerate, Geometry2D::Position{ 1.0f, 1.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // OBB 2D：退化判定（负半尺寸）、包围盒扩张、局部坐标夹取最近点、距离、包含
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::OBBCenterAxes obb{ Geometry2D::Position{ 1.0f, 1.0f }, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ 2.0f, 3.0f } };
        constexpr Geometry2D::OBBCenterAxes negative{ Geometry2D::Position{ 0.0f, 0.0f }, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ -1.0f, 1.0f } };
        if (Geometry2D::is_degenerate(obb) || !Geometry2D::is_degenerate(negative))
        {
            return false;
        }
        const Geometry2D::AABBMinMax box = Geometry2D::bounds_of(obb);
        if (!same_bits(box.min, Geometry2D::Position{ -1.0f, -2.0f }) || !same_bits(box.max, Geometry2D::Position{ 3.0f, 4.0f }))
        {
            return false;
        }
        return same_bits(Geometry2D::closest_point(obb, Geometry2D::Position{ 5.0f, 0.0f }), Geometry2D::Position{ 3.0f, 0.0f })
            && Geometry2D::distance_squared(obb, Geometry2D::Position{ 5.0f, 0.0f }) == 4.0f
            && Geometry2D::distance(obb, Geometry2D::Position{ 5.0f, 0.0f }) == 2.0f
            && Geometry2D::contains(obb, Geometry2D::Position{ 3.0f, 4.0f })
            && !Geometry2D::contains(obb, Geometry2D::Position{ 4.0f, 1.0f })
            && !Geometry2D::contains(negative, Geometry2D::Position{ 0.0f, 0.0f });
    }());

    // Circle 2D：退化判定（零半径）、包围盒、内部 / 外部最近点、距离、包含、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Circle circle{ Geometry2D::Position{ 1.0f, 2.0f }, 3.0f };
        constexpr Geometry2D::Circle degenerate{ Geometry2D::Position{ 0.0f, 0.0f }, 0.0f };
        if (Geometry2D::is_degenerate(circle) || !Geometry2D::is_degenerate(degenerate))
        {
            return false;
        }
        const Geometry2D::AABBMinMax box = Geometry2D::bounds_of(circle);
        if (!same_bits(box.min, Geometry2D::Position{ -2.0f, -1.0f }) || !same_bits(box.max, Geometry2D::Position{ 4.0f, 5.0f }))
        {
            return false;
        }
        const float degenerate_distance = Geometry2D::distance(degenerate, Geometry2D::Position{ 0.0f, 0.0f });
        return same_bits(Geometry2D::closest_point(circle, Geometry2D::Position{ 1.0f, 10.0f }), Geometry2D::Position{ 1.0f, 5.0f })
            && same_bits(Geometry2D::closest_point(circle, Geometry2D::Position{ 2.0f, 3.0f }), Geometry2D::Position{ 2.0f, 3.0f })
            && Geometry2D::distance_squared(circle, Geometry2D::Position{ 1.0f, 10.0f }) == 25.0f
            && Geometry2D::distance(circle, Geometry2D::Position{ 1.0f, 10.0f }) == 5.0f
            && Geometry2D::contains(circle, Geometry2D::Position{ 4.0f, 2.0f })
            && !Geometry2D::contains(circle, Geometry2D::Position{ 1.0f, 6.0f })
            && !Geometry2D::contains(degenerate, Geometry2D::Position{ 0.0f, 0.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // Polygon 2D：退化判定、包围盒、面积（鞋带公式）、奇偶规则内部判定、边界最近点、距离、容差、空多边形与退化 NaN
    static_assert([]() constexpr noexcept -> bool {
        constexpr std::array<Geometry2D::Position, 4> vertices{ Geometry2D::Position{ 0.0f, 0.0f },
                                                                Geometry2D::Position{ 4.0f, 0.0f },
                                                                Geometry2D::Position{ 4.0f, 4.0f },
                                                                Geometry2D::Position{ 0.0f, 4.0f } };
        const Geometry2D::Polygon polygon{ vertices };
        constexpr std::array<Geometry2D::Position, 2> two_vertices{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 1.0f, 1.0f } };
        const Geometry2D::Polygon degenerate{ two_vertices };
        if (Geometry2D::is_degenerate(polygon) || !Geometry2D::is_degenerate(degenerate))
        {
            return false;
        }
        const Geometry2D::AABBMinMax box = Geometry2D::bounds_of(polygon);
        if (!same_bits(box.min, Geometry2D::Position{ 0.0f, 0.0f }) || !same_bits(box.max, Geometry2D::Position{ 4.0f, 4.0f }))
        {
            return false;
        }
        if (Geometry2D::area(polygon) != 16.0f
            || !same_bits(Geometry2D::closest_point(polygon, Geometry2D::Position{ 2.0f, 2.0f }), Geometry2D::Position{ 2.0f, 2.0f })
            || !same_bits(Geometry2D::closest_point(polygon, Geometry2D::Position{ 5.0f, 2.0f }), Geometry2D::Position{ 4.0f, 2.0f })
            || Geometry2D::distance_squared(polygon, Geometry2D::Position{ 5.0f, 2.0f }) != 1.0f
            || Geometry2D::distance(polygon, Geometry2D::Position{ 5.0f, 2.0f }) != 1.0f)
        {
            return false;
        }
        if (!Geometry2D::contains(polygon, Geometry2D::Position{ 2.0f, 2.0f })
            || Geometry2D::contains(polygon, Geometry2D::Position{ 5.0f, 2.0f })
            || !Geometry2D::contains(polygon, Geometry2D::Position{ 0.0f, -1e-5f })
            || Geometry2D::contains(polygon, Geometry2D::Position{ 0.0f, -1e-3f }))
        {
            return false;
        }
        const float degenerate_area = Geometry2D::area(degenerate);
        constexpr Geometry2D::Polygon empty_polygon{};
        const Geometry2D::AABBMinMax empty_box = Geometry2D::bounds_of(empty_polygon);
        return degenerate_area != degenerate_area && empty_box.min.x() != empty_box.min.x() && empty_box.max.y() != empty_box.max.y();
    }());

    // Segment 3D：退化判定、包围盒、最近点（夹到端点）、距离、包含、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Segment2P segment{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 0.0f, 0.0f, 4.0f } };
        constexpr Geometry3D::Segment2P degenerate{ Geometry3D::Position{ 1.0f, 1.0f, 1.0f }, Geometry3D::Position{ 1.0f, 1.0f, 1.0f } };
        if (Geometry3D::is_degenerate(segment) || !Geometry3D::is_degenerate(degenerate))
        {
            return false;
        }
        const Geometry3D::AABBMinMax box = Geometry3D::bounds_of(segment);
        if (!same_bits(box.min, Geometry3D::Position{ 0.0f, 0.0f, 0.0f }) || !same_bits(box.max, Geometry3D::Position{ 0.0f, 0.0f, 4.0f }))
        {
            return false;
        }
        const float degenerate_distance = Geometry3D::distance(degenerate, Geometry3D::Position{ 1.0f, 1.0f, 1.0f });
        return same_bits(Geometry3D::closest_point(segment, Geometry3D::Position{ 1.0f, 2.0f, 6.0f }), Geometry3D::Position{ 0.0f, 0.0f, 4.0f })
            && Geometry3D::distance_squared(segment, Geometry3D::Position{ 1.0f, 2.0f, 6.0f }) == 9.0f
            && Geometry3D::distance(segment, Geometry3D::Position{ 1.0f, 2.0f, 6.0f }) == 3.0f
            && Geometry3D::contains(segment, Geometry3D::Position{ 0.0f, 0.0f, 2.0f })
            && !Geometry3D::contains(segment, Geometry3D::Position{ 1.0f, 0.0f, 2.0f })
            && !Geometry3D::contains(degenerate, Geometry3D::Position{ 1.0f, 1.0f, 1.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // Ray 3D：退化判定、最近点、距离、包含、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Ray ray{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Ray degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } };
        if (Geometry3D::is_degenerate(ray) || !Geometry3D::is_degenerate(degenerate))
        {
            return false;
        }
        const float degenerate_distance = Geometry3D::distance(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f });
        return same_bits(Geometry3D::closest_point(ray, Geometry3D::Position{ 3.0f, 4.0f, 0.0f }), Geometry3D::Position{ 3.0f, 0.0f, 0.0f })
            && Geometry3D::distance_squared(ray, Geometry3D::Position{ 3.0f, 4.0f, 0.0f }) == 16.0f
            && Geometry3D::distance(ray, Geometry3D::Position{ 3.0f, 4.0f, 0.0f }) == 4.0f
            && Geometry3D::contains(ray, Geometry3D::Position{ 7.0f, 0.0f, 0.0f })
            && !Geometry3D::contains(ray, Geometry3D::Position{ -1.0f, 0.0f, 0.0f })
            && !Geometry3D::contains(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // Line 3D：退化判定、无界投影、距离、包含、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Line2P line{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::Line2P degenerate{ Geometry3D::Position{ 1.0f, 1.0f, 1.0f }, Geometry3D::Position{ 1.0f, 1.0f, 1.0f } };
        return !Geometry3D::is_degenerate(line) && Geometry3D::is_degenerate(degenerate)
            && same_bits(Geometry3D::closest_point(line, Geometry3D::Position{ 2.0f, 3.0f, 7.0f }), Geometry3D::Position{ 0.0f, 0.0f, 7.0f })
            && Geometry3D::distance_squared(line, Geometry3D::Position{ 2.0f, 0.0f, 7.0f }) == 4.0f
            && Geometry3D::distance(line, Geometry3D::Position{ 2.0f, 0.0f, 7.0f }) == 2.0f
            && Geometry3D::contains(line, Geometry3D::Position{ 0.0f, 0.0f, -99.0f })
            && !Geometry3D::contains(line, Geometry3D::Position{ 1.0f, 0.0f, 0.0f })
            && !Geometry3D::contains(degenerate, Geometry3D::Position{ 1.0f, 1.0f, 1.0f });
    }());

    // Plane 3D：两种表示的退化判定、正交投影、距离平方（含非单位法向）、包含、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::PlanePN plane{ Geometry3D::Position{ 0.0f, 0.0f, 2.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::PlaneNO offset_plane{ Vec3{ 0.0f, 0.0f, 2.0f }, -4.0f };
        constexpr Geometry3D::PlanePN degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } };
        if (Geometry3D::is_degenerate(plane) || Geometry3D::is_degenerate(offset_plane) || !Geometry3D::is_degenerate(degenerate))
        {
            return false;
        }
        const float degenerate_distance = Geometry3D::distance(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f });
        return same_bits(Geometry3D::closest_point(plane, Geometry3D::Position{ 1.0f, 2.0f, 5.0f }), Geometry3D::Position{ 1.0f, 2.0f, 2.0f })
            && same_bits(Geometry3D::closest_point(offset_plane, Geometry3D::Position{ 1.0f, 2.0f, 5.0f }), Geometry3D::Position{ 1.0f, 2.0f, 2.0f })
            && Geometry3D::distance_squared(plane, Geometry3D::Position{ 1.0f, 2.0f, 5.0f }) == 9.0f
            && Geometry3D::distance(plane, Geometry3D::Position{ 1.0f, 2.0f, 5.0f }) == 3.0f
            && Geometry3D::distance_squared(offset_plane, Geometry3D::Position{ 1.0f, 2.0f, 5.0f }) == 9.0f
            && Geometry3D::contains(plane, Geometry3D::Position{ 7.0f, 8.0f, 2.0f })
            && !Geometry3D::contains(plane, Geometry3D::Position{ 0.0f, 0.0f, 3.0f })
            && !Geometry3D::contains(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // Triangle 3D：退化判定、包围盒、面积、3D 重心坐标、平面投影最近点、距离、边界容差、退化 NaN
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Triangle3P triangle{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                  Geometry3D::Position{ 4.0f, 0.0f, 0.0f },
                                                  Geometry3D::Position{ 0.0f, 0.0f, 4.0f } };
        constexpr Geometry3D::Triangle3P collinear{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                   Geometry3D::Position{ 1.0f, 0.0f, 1.0f },
                                                   Geometry3D::Position{ 2.0f, 0.0f, 2.0f } };
        if (Geometry3D::is_degenerate(triangle) || !Geometry3D::is_degenerate(collinear))
        {
            return false;
        }
        const Geometry3D::AABBMinMax box = Geometry3D::bounds_of(triangle);
        if (!same_bits(box.min, Geometry3D::Position{ 0.0f, 0.0f, 0.0f }) || !same_bits(box.max, Geometry3D::Position{ 4.0f, 0.0f, 4.0f }))
        {
            return false;
        }
        if (Geometry3D::area(triangle) != 8.0f
            || !same_bits(Geometry3D::barycentric(triangle, Geometry3D::Position{ 1.0f, 0.0f, 1.0f }), Vec3{ 0.5f, 0.25f, 0.25f }))
        {
            return false;
        }
        if (!same_bits(Geometry3D::closest_point(triangle, Geometry3D::Position{ 1.0f, 0.0f, 1.0f }), Geometry3D::Position{ 1.0f, 0.0f, 1.0f })
            || !same_bits(Geometry3D::closest_point(triangle, Geometry3D::Position{ 1.0f, 3.0f, 1.0f }), Geometry3D::Position{ 1.0f, 0.0f, 1.0f })
            || !same_bits(Geometry3D::closest_point(triangle, Geometry3D::Position{ 5.0f, 0.0f, 0.0f }), Geometry3D::Position{ 4.0f, 0.0f, 0.0f })
            || Geometry3D::distance_squared(triangle, Geometry3D::Position{ 1.0f, 3.0f, 1.0f }) != 9.0f
            || Geometry3D::distance(triangle, Geometry3D::Position{ 1.0f, 3.0f, 1.0f }) != 3.0f
            || Geometry3D::distance_squared(triangle, Geometry3D::Position{ 5.0f, 0.0f, 0.0f }) != 1.0f)
        {
            return false;
        }
        // 内部、外部、边界容差内（scale = 4 → tol = 4e-5）
        if (!Geometry3D::contains(triangle, Geometry3D::Position{ 1.0f, 0.0f, 1.0f })
            || Geometry3D::contains(triangle, Geometry3D::Position{ 1.0f, 1.0f, 1.0f })
            || !Geometry3D::contains(triangle, Geometry3D::Position{ 1.0f, -1e-5f, 1.0f })
            || Geometry3D::contains(triangle, Geometry3D::Position{ 1.0f, -1e-3f, 1.0f }))
        {
            return false;
        }
        const float degenerate_area = Geometry3D::area(collinear);
        const Vec3 degenerate_weights = Geometry3D::barycentric(collinear, Geometry3D::Position{ 1.0f, 0.0f, 1.0f });
        return degenerate_area != degenerate_area && degenerate_weights[2] != degenerate_weights[2];
    }());

    // Triangle 3D 法向：单位化 + 右手定则；退化三角形返回 NaN
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Triangle3P triangle{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                  Geometry3D::Position{ 4.0f, 0.0f, 0.0f },
                                                  Geometry3D::Position{ 0.0f, 0.0f, 4.0f } };
        constexpr Geometry3D::TrianglePE edges{ Geometry3D::Position{ 0.0f, 1.0f, 0.0f }, Vec3{ 4.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 4.0f } };
        constexpr Geometry3D::Triangle3P collinear{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                   Geometry3D::Position{ 1.0f, 0.0f, 1.0f },
                                                   Geometry3D::Position{ 2.0f, 0.0f, 2.0f } };
        const Vec3 degenerate_normal = Geometry3D::triangle_normal(collinear);
        return same_bits(Geometry3D::triangle_normal(triangle), Vec3{ 0.0f, -1.0f, 0.0f })
            && same_bits(Geometry3D::triangle_normal(edges), Vec3{ 0.0f, -1.0f, 0.0f })
            && degenerate_normal[0] != degenerate_normal[0] && degenerate_normal[2] != degenerate_normal[2];
    }());

    // AABB 3D：退化判定（负尺寸）、包含、最近点、距离、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::AABBMinMax box{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 4.0f, 2.0f, 6.0f } };
        constexpr Geometry3D::AABBMinMax degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 2.0f }, Geometry3D::Position{ 1.0f, 1.0f, 1.0f } };
        if (Geometry3D::is_degenerate(box) || !Geometry3D::is_degenerate(degenerate))
        {
            return false;
        }
        const float degenerate_distance = Geometry3D::distance(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f });
        return same_bits(Geometry3D::closest_point(box, Geometry3D::Position{ 5.0f, 1.0f, 2.0f }), Geometry3D::Position{ 4.0f, 1.0f, 2.0f })
            && Geometry3D::distance_squared(box, Geometry3D::Position{ 5.0f, 1.0f, 2.0f }) == 1.0f
            && Geometry3D::distance(box, Geometry3D::Position{ 5.0f, 1.0f, 2.0f }) == 1.0f
            && Geometry3D::contains(box, Geometry3D::Position{ 4.0f, 2.0f, 6.0f })
            && !Geometry3D::contains(box, Geometry3D::Position{ 5.0f, 1.0f, 2.0f })
            && !Geometry3D::contains(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // OBB 3D：两种表示的退化判定、包围盒扩张、最近点、距离、包含（含绕 Z 180° 的朝向表示）
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::OBBCenterAxes obb{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                 Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                 Vec3{ 2.0f, 3.0f, 4.0f } };
        constexpr Geometry3D::OBBCenterHalfExtentOrientation oriented{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Quat{ 0.0f, 0.0f, 1.0f, 0.0f }, Vec3{ 2.0f, 3.0f, 4.0f } };
        constexpr Geometry3D::OBBCenterHalfExtentOrientation degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Quat{ 0.0f, 0.0f, 0.0f, 0.0f }, Vec3{ 2.0f, 3.0f, 4.0f } };
        if (Geometry3D::is_degenerate(obb) || Geometry3D::is_degenerate(oriented) || !Geometry3D::is_degenerate(degenerate))
        {
            return false;
        }
        const Geometry3D::AABBMinMax axes_box = Geometry3D::bounds_of(obb);
        const Geometry3D::AABBMinMax oriented_box = Geometry3D::bounds_of(oriented);
        if (!same_bits(axes_box.min, Geometry3D::Position{ -2.0f, -3.0f, -4.0f }) || !same_bits(axes_box.max, Geometry3D::Position{ 2.0f, 3.0f, 4.0f })
            || !same_bits(oriented_box.min, axes_box.min) || !same_bits(oriented_box.max, axes_box.max))
        {
            return false;
        }
        return same_bits(Geometry3D::closest_point(obb, Geometry3D::Position{ 5.0f, 0.0f, 0.0f }), Geometry3D::Position{ 2.0f, 0.0f, 0.0f })
            && Geometry3D::distance_squared(obb, Geometry3D::Position{ 5.0f, 0.0f, 0.0f }) == 9.0f
            && Geometry3D::distance(obb, Geometry3D::Position{ 5.0f, 0.0f, 0.0f }) == 3.0f
            && same_bits(Geometry3D::closest_point(oriented, Geometry3D::Position{ 5.0f, 0.0f, 0.0f }), Geometry3D::Position{ 2.0f, 0.0f, 0.0f })
            && Geometry3D::distance(oriented, Geometry3D::Position{ 5.0f, 0.0f, 0.0f }) == 3.0f
            && Geometry3D::contains(obb, Geometry3D::Position{ 2.0f, 3.0f, 4.0f })
            && !Geometry3D::contains(obb, Geometry3D::Position{ 3.0f, 0.0f, 0.0f })
            && !Geometry3D::contains(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f });
    }());

    // Sphere 3D：退化判定（零半径）、包围盒、内部 / 外部最近点、距离、包含、退化失败通道
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Sphere sphere{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, 3.0f };
        constexpr Geometry3D::Sphere degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 0.0f };
        if (Geometry3D::is_degenerate(sphere) || !Geometry3D::is_degenerate(degenerate))
        {
            return false;
        }
        const Geometry3D::AABBMinMax box = Geometry3D::bounds_of(sphere);
        if (!same_bits(box.min, Geometry3D::Position{ -2.0f, -1.0f, 0.0f }) || !same_bits(box.max, Geometry3D::Position{ 4.0f, 5.0f, 6.0f }))
        {
            return false;
        }
        const float degenerate_distance = Geometry3D::distance(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f });
        return same_bits(Geometry3D::closest_point(sphere, Geometry3D::Position{ 1.0f, 2.0f, 11.0f }), Geometry3D::Position{ 1.0f, 2.0f, 6.0f })
            && same_bits(Geometry3D::closest_point(sphere, Geometry3D::Position{ 2.0f, 2.0f, 3.0f }), Geometry3D::Position{ 2.0f, 2.0f, 3.0f })
            && Geometry3D::distance_squared(sphere, Geometry3D::Position{ 1.0f, 2.0f, 11.0f }) == 25.0f
            && Geometry3D::distance(sphere, Geometry3D::Position{ 1.0f, 2.0f, 11.0f }) == 5.0f
            && Geometry3D::contains(sphere, Geometry3D::Position{ 4.0f, 2.0f, 3.0f })
            && !Geometry3D::contains(sphere, Geometry3D::Position{ 1.0f, 2.0f, 7.0f })
            && !Geometry3D::contains(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f })
            && degenerate_distance != degenerate_distance;
    }());

    // Frustum 3D：仅退化判定——六个平面全部有效为非退化，任一平面法向为零即退化
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::PlanePN face{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::Frustum frustum{ face, face, face, face, face, face };
        constexpr Geometry3D::PlanePN degenerate_face{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Frustum degenerate_frustum{ face, face, face, face, degenerate_face, face };
        return !Geometry3D::is_degenerate(frustum) && Geometry3D::is_degenerate(degenerate_frustum);
    }());

    // ---------------------------------------------------------------- 图元相交：结果类型布局与常量表达式自检
    static_assert(sizeof(Geometry2D::LinearIntersection) == 16 && alignof(Geometry2D::LinearIntersection) == alignof(float));
    static_assert(sizeof(Geometry2D::LinearInterval) == 8 && alignof(Geometry2D::LinearInterval) == alignof(float));
    static_assert(sizeof(Geometry2D::CircleIntersection) == 16 && alignof(Geometry2D::CircleIntersection) == alignof(float));
    static_assert(sizeof(Geometry3D::LinearIntersection) == 16 && alignof(Geometry3D::LinearIntersection) == alignof(float));
    static_assert(sizeof(Geometry3D::LinearInterval) == 8 && alignof(Geometry3D::LinearInterval) == alignof(float));
    static_assert(sizeof(Geometry3D::LinearTriangleIntersection) == 24 && alignof(Geometry3D::LinearTriangleIntersection) == alignof(float));

    static_assert(std::is_trivially_copyable_v<Geometry2D::LinearIntersection>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::LinearInterval>);
    static_assert(std::is_trivially_copyable_v<Geometry2D::CircleIntersection>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::LinearIntersection>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::LinearInterval>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::LinearTriangleIntersection>);

    static_assert(std::is_standard_layout_v<Geometry2D::LinearIntersection>);
    static_assert(std::is_standard_layout_v<Geometry2D::LinearInterval>);
    static_assert(std::is_standard_layout_v<Geometry2D::CircleIntersection>);
    static_assert(std::is_standard_layout_v<Geometry3D::LinearIntersection>);
    static_assert(std::is_standard_layout_v<Geometry3D::LinearInterval>);
    static_assert(std::is_standard_layout_v<Geometry3D::LinearTriangleIntersection>);

    // 2D 线性 × 线性：交叉命中与平行失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Line2P line_x{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 4.0f, 0.0f } };
        constexpr Geometry2D::Line2P line_y{ Geometry2D::Position{ 2.0f, -2.0f }, Geometry2D::Position{ 2.0f, 2.0f } };
        constexpr Geometry2D::Line2P parallel{ Geometry2D::Position{ 0.0f, 1.0f }, Geometry2D::Position{ 4.0f, 1.0f } };
        Geometry2D::LinearIntersection hit{};
        if (!Geometry2D::intersect(line_x, line_y, hit))
        {
            return false;
        }
        if (!is_close(hit.t, 0.5f, 1e-5f) || !is_close(hit.s, 0.5f, 1e-5f)
            || !same_bits(hit.point, Geometry2D::Position{ 2.0f, 0.0f }))
        {
            return false;
        }
        return Geometry2D::intersects(line_x, line_y) && !Geometry2D::intersects(line_x, parallel)
            && !Geometry2D::intersect(line_x, parallel, hit);
    }());

    // 2D 线性 × 圆：直线 / 线段区间、相离与射线反向失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Line2P line{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 1.0f, 0.0f } };
        constexpr Geometry2D::Line2P miss_line{ Geometry2D::Position{ 0.0f, 2.0f }, Geometry2D::Position{ 1.0f, 2.0f } };
        constexpr Geometry2D::Circle circle{ Geometry2D::Position{ 0.0f, 0.0f }, 1.0f };
        constexpr Geometry2D::Segment2P segment{ Geometry2D::Position{ -2.0f, 0.0f }, Geometry2D::Position{ 2.0f, 0.0f } };
        constexpr Geometry2D::Ray ray{ Geometry2D::Position{ 2.0f, 0.0f }, Vec2{ 1.0f, 0.0f } };
        Geometry2D::LinearInterval interval{};
        if (!Geometry2D::intersect(line, circle, interval)
            || !is_close(interval.t_near, -1.0f, 1e-5f) || !is_close(interval.t_far, 1.0f, 1e-5f))
        {
            return false;
        }
        if (!Geometry2D::intersect(segment, circle, interval)
            || !is_close(interval.t_near, 0.25f, 1e-5f) || !is_close(interval.t_far, 0.75f, 1e-5f))
        {
            return false;
        }
        return Geometry2D::intersects(line, circle) && Geometry2D::intersects(segment, circle)
            && !Geometry2D::intersects(miss_line, circle) && !Geometry2D::intersects(ray, circle);
    }());

    // 2D 圆 × 圆：一般相交、相切、内含与同心失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Circle circle_a{ Geometry2D::Position{ 0.0f, 0.0f }, 5.0f };
        constexpr Geometry2D::Circle circle_b{ Geometry2D::Position{ 8.0f, 0.0f }, 5.0f };
        constexpr Geometry2D::Circle unit{ Geometry2D::Position{ 0.0f, 0.0f }, 1.0f };
        constexpr Geometry2D::Circle tangent{ Geometry2D::Position{ 2.0f, 0.0f }, 1.0f };
        constexpr Geometry2D::Circle inside{ Geometry2D::Position{ 1.0f, 0.0f }, 1.0f };
        constexpr Geometry2D::Circle concentric{ Geometry2D::Position{ 0.0f, 0.0f }, 2.0f };
        Geometry2D::CircleIntersection hit{};
        if (!Geometry2D::intersect(circle_a, circle_b, hit)
            || !same_bits(hit.point0, Geometry2D::Position{ 4.0f, 3.0f })
            || !same_bits(hit.point1, Geometry2D::Position{ 4.0f, -3.0f }))
        {
            return false;
        }
        if (!Geometry2D::intersect(unit, tangent, hit)
            || !same_bits(hit.point0, Geometry2D::Position{ 1.0f, 0.0f })
            || !same_bits(hit.point1, Geometry2D::Position{ 1.0f, 0.0f }))
        {
            return false;
        }
        return Geometry2D::intersects(circle_a, circle_b) && Geometry2D::intersects(unit, tangent)
            && !Geometry2D::intersects(circle_a, inside) && !Geometry2D::intersects(unit, concentric);
    }());

    // 2D AABB × AABB：重叠、贴边相切、分开与退化失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::AABBMinMax box_a{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 2.0f, 2.0f } };
        constexpr Geometry2D::AABBMinMax box_b{ Geometry2D::Position{ 1.0f, 1.0f }, Geometry2D::Position{ 3.0f, 3.0f } };
        constexpr Geometry2D::AABBMinMax touching{ Geometry2D::Position{ 2.0f, 1.0f }, Geometry2D::Position{ 3.0f, 2.0f } };
        constexpr Geometry2D::AABBMinMax apart{ Geometry2D::Position{ 3.0f, 1.0f }, Geometry2D::Position{ 4.0f, 2.0f } };
        constexpr Geometry2D::AABBMinMax degenerate{ Geometry2D::Position{ 1.0f, 1.0f }, Geometry2D::Position{ 0.0f, 0.0f } };
        return Geometry2D::intersects(box_a, box_b) && Geometry2D::intersects(box_a, touching)
            && !Geometry2D::intersects(box_a, apart) && !Geometry2D::intersects(box_a, degenerate);
    }());

    // 2D OBB × OBB：重叠、贴边相切与分开
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::OBBCenterAxes obb_a{ Geometry2D::Position{ 0.0f, 0.0f }, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ 1.0f, 1.0f } };
        constexpr Geometry2D::OBBCenterAxes obb_b{ Geometry2D::Position{ 1.0f, 0.0f }, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ 1.0f, 1.0f } };
        constexpr Geometry2D::OBBCenterAxes touching{ Geometry2D::Position{ 0.0f, 2.0f }, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ 1.0f, 1.0f } };
        constexpr Geometry2D::OBBCenterAxes apart{ Geometry2D::Position{ 3.0f, 0.0f }, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ 1.0f, 1.0f } };
        return Geometry2D::intersects(obb_a, obb_b) && Geometry2D::intersects(obb_a, touching)
            && !Geometry2D::intersects(obb_a, apart);
    }());

    // 2D Triangle × Triangle：重叠、分开与共线退化失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Triangle3P triangle_a{ Geometry2D::Position{ 0.0f, 0.0f },
                                                   Geometry2D::Position{ 2.0f, 0.0f },
                                                   Geometry2D::Position{ 0.0f, 2.0f } };
        constexpr Geometry2D::TrianglePE triangle_b{ Geometry2D::Position{ 1.0f, 0.0f }, Vec2{ 2.0f, 0.0f }, Vec2{ 0.0f, 2.0f } };
        constexpr Geometry2D::Triangle3P apart{ Geometry2D::Position{ 3.0f, 2.0f },
                                              Geometry2D::Position{ 4.0f, 2.0f },
                                              Geometry2D::Position{ 3.0f, 3.0f } };
        constexpr Geometry2D::Triangle3P collinear{ Geometry2D::Position{ 0.0f, 0.0f },
                                                  Geometry2D::Position{ 1.0f, 0.0f },
                                                  Geometry2D::Position{ 2.0f, 0.0f } };
        return Geometry2D::intersects(triangle_a, triangle_b) && !Geometry2D::intersects(triangle_a, apart)
            && !Geometry2D::intersects(triangle_a, collinear);
    }());

    // 3D 线性 × 平面：直线 / 线段命中、射线反向、平行与线在平面内失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Line2P line{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f }, Geometry3D::Position{ 0.0f, 0.0f, 3.0f } };
        constexpr Geometry3D::Segment2P segment{ Geometry3D::Position{ 0.0f, 0.0f, -1.0f }, Geometry3D::Position{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::Ray ray{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::Ray parallel_ray{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::PlanePN plane{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::PlaneNO offset_plane{ Vec3{ 0.0f, 0.0f, 2.0f }, -4.0f };
        Geometry3D::LinearIntersection hit{};
        if (!Geometry3D::intersect(line, plane, hit) || !is_close(hit.t, -0.5f, 1e-5f)
            || !same_bits(hit.point, Geometry3D::Position{ 0.0f, 0.0f, 0.0f }))
        {
            return false;
        }
        if (!Geometry3D::intersect(segment, plane, hit) || !is_close(hit.t, 0.5f, 1e-5f)
            || !same_bits(hit.point, Geometry3D::Position{ 0.0f, 0.0f, 0.0f }))
        {
            return false;
        }
        if (!Geometry3D::intersect(line, offset_plane, hit) || !is_close(hit.t, 0.5f, 1e-5f)
            || !same_bits(hit.point, Geometry3D::Position{ 0.0f, 0.0f, 2.0f }))
        {
            return false;
        }
        return Geometry3D::intersects(line, plane) && Geometry3D::intersects(line, offset_plane)
            && !Geometry3D::intersects(ray, plane) && !Geometry3D::intersects(parallel_ray, plane);
    }());

    // 3D 线性 × 三角形：射线命中、偏离、平行与退化三角形失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Triangle3P triangle{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                  Geometry3D::Position{ 2.0f, 0.0f, 0.0f },
                                                  Geometry3D::Position{ 0.0f, 2.0f, 0.0f } };
        constexpr Geometry3D::Ray ray{ Geometry3D::Position{ 0.5f, 0.5f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
        constexpr Geometry3D::Ray miss{ Geometry3D::Position{ 3.0f, 3.0f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
        constexpr Geometry3D::Ray parallel{ Geometry3D::Position{ 0.5f, 0.5f, 1.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Triangle3P collinear{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                   Geometry3D::Position{ 1.0f, 0.0f, 0.0f },
                                                   Geometry3D::Position{ 2.0f, 0.0f, 0.0f } };
        Geometry3D::LinearTriangleIntersection hit{};
        if (!Geometry3D::intersect(ray, triangle, hit))
        {
            return false;
        }
        if (!is_close(hit.t, 1.0f, 1e-5f) || !is_close(hit.u, 0.25f, 1e-5f) || !is_close(hit.v, 0.25f, 1e-5f)
            || !same_bits(hit.point, Geometry3D::Position{ 0.5f, 0.5f, 0.0f }))
        {
            return false;
        }
        return Geometry3D::intersects(ray, triangle) && !Geometry3D::intersects(miss, triangle)
            && !Geometry3D::intersects(parallel, triangle) && !Geometry3D::intersects(ray, collinear);
    }());

    // 3D 线性 × AABB：射线 / 线段 slab 区间与平行轴分离失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::AABBMinMax box{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 2.0f, 2.0f, 2.0f } };
        constexpr Geometry3D::Ray ray{ Geometry3D::Position{ -1.0f, 1.0f, 1.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Ray miss{ Geometry3D::Position{ -1.0f, 3.0f, 1.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Segment2P segment{ Geometry3D::Position{ -1.0f, 1.0f, 1.0f }, Geometry3D::Position{ 3.0f, 1.0f, 1.0f } };
        Geometry3D::LinearInterval interval{};
        if (!Geometry3D::intersect(ray, box, interval))
        {
            return false;
        }
        if (!(interval.t_near > 0.999f && interval.t_near < 1.001f)
            || !(interval.t_far > 2.999f && interval.t_far < 3.001f))
        {
            return false;
        }
        if (!Geometry3D::intersect(segment, box, interval))
        {
            return false;
        }
        if (!(interval.t_near > 0.249f && interval.t_near < 0.251f)
            || !(interval.t_far > 0.749f && interval.t_far < 0.751f))
        {
            return false;
        }
        return Geometry3D::intersects(ray, box) && Geometry3D::intersects(segment, box)
            && !Geometry3D::intersects(miss, box);
    }());

    // 3D 线性 × OBB：轴表示 / 朝向表示结果一致，以及偏离失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::OBBCenterAxes obb_a{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                   Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                   Vec3{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::OBBCenterHalfExtentOrientation obb_b{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Quat{ 0.0f, 0.0f, 1.0f, 0.0f }, Vec3{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::Ray ray{ Geometry3D::Position{ -2.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Ray miss{ Geometry3D::Position{ -2.0f, 2.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        Geometry3D::LinearInterval interval_a{};
        Geometry3D::LinearInterval interval_b{};
        if (!Geometry3D::intersect(ray, obb_a, interval_a) || !Geometry3D::intersect(ray, obb_b, interval_b))
        {
            return false;
        }
        if (!(interval_a.t_near > 0.999f && interval_a.t_near < 1.001f)
            || !(interval_a.t_far > 2.999f && interval_a.t_far < 3.001f))
        {
            return false;
        }
        return is_close(interval_a.t_near, interval_b.t_near, 1e-5f)
            && is_close(interval_a.t_far, interval_b.t_far, 1e-5f)
            && Geometry3D::intersects(ray, obb_a) && Geometry3D::intersects(ray, obb_b)
            && !Geometry3D::intersects(miss, obb_a);
    }());

    // 3D 线性 × 球：穿过、相切与相离失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Sphere sphere{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::Line2P line{ Geometry3D::Position{ -2.0f, 0.0f, 0.0f }, Geometry3D::Position{ -1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Line2P tangent{ Geometry3D::Position{ 0.0f, 1.0f, 0.0f }, Geometry3D::Position{ 1.0f, 1.0f, 0.0f } };
        constexpr Geometry3D::Line2P miss{ Geometry3D::Position{ 0.0f, 2.0f, 0.0f }, Geometry3D::Position{ 1.0f, 2.0f, 0.0f } };
        Geometry3D::LinearInterval interval{};
        if (!Geometry3D::intersect(line, sphere, interval))
        {
            return false;
        }
        if (!is_close(interval.t_near, 1.0f, 1e-5f) || !is_close(interval.t_far, 3.0f, 1e-5f))
        {
            return false;
        }
        if (!Geometry3D::intersect(tangent, sphere, interval)
            || !is_close(interval.t_near, interval.t_far, 1e-5f))
        {
            return false;
        }
        return Geometry3D::intersects(line, sphere) && Geometry3D::intersects(tangent, sphere)
            && !Geometry3D::intersects(miss, sphere);
    }());

    // 3D AABB × AABB：重叠、贴边相切、分开与退化失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::AABBMinMax box_a{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 2.0f, 2.0f, 2.0f } };
        constexpr Geometry3D::AABBMinMax box_b{ Geometry3D::Position{ 1.0f, 1.0f, 1.0f }, Geometry3D::Position{ 3.0f, 3.0f, 3.0f } };
        constexpr Geometry3D::AABBMinMax touching{ Geometry3D::Position{ 2.0f, 0.0f, 0.0f }, Geometry3D::Position{ 3.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::AABBMinMax apart{ Geometry3D::Position{ 3.0f, 1.0f, 1.0f }, Geometry3D::Position{ 4.0f, 2.0f, 2.0f } };
        constexpr Geometry3D::AABBMinMax degenerate{ Geometry3D::Position{ 1.0f, 1.0f, 1.0f }, Geometry3D::Position{ 0.0f, 0.0f, 0.0f } };
        return Geometry3D::intersects(box_a, box_b) && Geometry3D::intersects(box_a, touching)
            && !Geometry3D::intersects(box_a, apart) && !Geometry3D::intersects(box_a, degenerate);
    }());

    // 3D OBB × OBB：重叠、贴边相切、分开与退化失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::OBBCenterAxes obb_a{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                   Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                   Vec3{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::OBBCenterAxes obb_b{ Geometry3D::Position{ 1.0f, 0.0f, 0.0f },
                                                   Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                   Vec3{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::OBBCenterAxes touching{ Geometry3D::Position{ 0.0f, 0.0f, 2.0f },
                                                      Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                      Vec3{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::OBBCenterAxes apart{ Geometry3D::Position{ 3.0f, 0.0f, 0.0f },
                                                   Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                   Vec3{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::OBBCenterHalfExtentOrientation degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Quat{ 0.0f, 0.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 1.0f, 1.0f } };
        return Geometry3D::intersects(obb_a, obb_b) && Geometry3D::intersects(obb_a, touching)
            && !Geometry3D::intersects(obb_a, apart) && !Geometry3D::intersects(obb_a, degenerate);
    }());

    // 3D Sphere × Sphere：外切、分开与退化失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Sphere sphere_a{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::Sphere touching{ Geometry3D::Position{ 2.0f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::Sphere apart{ Geometry3D::Position{ 2.5f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::Sphere degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 0.0f };
        return Geometry3D::intersects(sphere_a, touching) && !Geometry3D::intersects(sphere_a, apart)
            && !Geometry3D::intersects(sphere_a, degenerate);
    }());

    // 3D Sphere × AABB：贴面相交与分开
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Sphere sphere{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::AABBMinMax touching{ Geometry3D::Position{ 1.0f, 0.0f, 0.0f }, Geometry3D::Position{ 2.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::AABBMinMax apart{ Geometry3D::Position{ 1.5f, 0.0f, 0.0f }, Geometry3D::Position{ 2.0f, 1.0f, 1.0f } };
        return Geometry3D::intersects(sphere, touching) && !Geometry3D::intersects(sphere, apart);
    }());

    // 3D Sphere × OBB：贴面相交与分开
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Sphere sphere{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::OBBCenterAxes touching{ Geometry3D::Position{ 1.0f, 0.0f, 0.0f },
                                                      Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                      Vec3{ 0.5f, 0.5f, 0.5f } };
        constexpr Geometry3D::OBBCenterAxes apart{ Geometry3D::Position{ 2.0f, 0.0f, 0.0f },
                                                   Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                                                   Vec3{ 0.5f, 0.5f, 0.5f } };
        return Geometry3D::intersects(sphere, touching) && !Geometry3D::intersects(sphere, apart);
    }());

    // 3D Sphere × Plane：相切、分开与 NormalAndOffset 表示
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Sphere sphere{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::PlanePN tangent{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::PlanePN apart{ Geometry3D::Position{ 0.0f, 0.0f, 1.5f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::PlaneNO offset_tangent{ Vec3{ 0.0f, 0.0f, 1.0f }, -1.0f };
        return Geometry3D::intersects(sphere, tangent) && Geometry3D::intersects(sphere, offset_tangent)
            && !Geometry3D::intersects(sphere, apart);
    }());

    // 3D Plane × Triangle：全侧分开、跨过平面与同侧退化
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::PlanePN plane{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::Triangle3P above{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f },
                                               Geometry3D::Position{ 1.0f, 0.0f, 1.0f },
                                               Geometry3D::Position{ 0.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::Triangle3P crossing{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f },
                                                  Geometry3D::Position{ 1.0f, 0.0f, -1.0f },
                                                  Geometry3D::Position{ 0.0f, 1.0f, 0.0f } };
        return Geometry3D::intersects(plane, crossing) && !Geometry3D::intersects(plane, above);
    }());

    // 3D Plane × AABB：跨过、相切与分开
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::PlanePN plane{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::AABBMinMax crossing{ Geometry3D::Position{ 0.0f, 0.0f, -1.0f }, Geometry3D::Position{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::AABBMinMax touching{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 1.0f, 1.0f, 1.0f } };
        constexpr Geometry3D::AABBMinMax apart{ Geometry3D::Position{ 0.0f, 0.0f, 0.5f }, Geometry3D::Position{ 1.0f, 1.0f, 1.5f } };
        return Geometry3D::intersects(plane, crossing) && Geometry3D::intersects(plane, touching)
            && !Geometry3D::intersects(plane, apart);
    }());

    // 退化输入返回 false 且不修改 out：2D 退化线段 × 线段
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Segment2P degenerate{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 0.0f, 0.0f } };
        constexpr Geometry2D::Segment2P segment{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 1.0f, 0.0f } };
        Geometry2D::LinearIntersection out{ 7.0f, 8.0f, Geometry2D::Position{ 9.0f, 9.0f } };
        const bool result = Geometry2D::intersect(degenerate, segment, out);
        return !result && out.t == 7.0f && out.s == 8.0f
            && same_bits(out.point, Geometry2D::Position{ 9.0f, 9.0f })
            && !Geometry2D::intersects(degenerate, segment);
    }());

    // 退化输入返回 false 且不修改 out：3D 退化三角形 × 射线
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Triangle3P collinear{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                   Geometry3D::Position{ 1.0f, 0.0f, 0.0f },
                                                   Geometry3D::Position{ 2.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Ray ray{ Geometry3D::Position{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f } };
        Geometry3D::LinearTriangleIntersection out{ 3.0f, 4.0f, 5.0f, Geometry3D::Position{ 6.0f, 7.0f, 8.0f } };
        const bool result = Geometry3D::intersect(ray, collinear, out);
        return !result && out.t == 3.0f && out.u == 4.0f && out.v == 5.0f
            && same_bits(out.point, Geometry3D::Position{ 6.0f, 7.0f, 8.0f })
            && !Geometry3D::intersects(ray, collinear);
    }());

    // 退化输入返回 false 且不修改 out：零半径球 × 射线
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Sphere degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 0.0f };
        constexpr Geometry3D::Ray ray{ Geometry3D::Position{ -1.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        Geometry3D::LinearInterval out{ 7.0f, 8.0f };
        const bool result = Geometry3D::intersect(ray, degenerate, out);
        return !result && out.t_near == 7.0f && out.t_far == 8.0f
            && !Geometry3D::intersects(ray, degenerate);
    }());

    // 参数夹取：线段端点在容差内越过平面时夹到定义域边界并视为命中，超出容差失败
    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::PlanePN plane{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::Segment2P near_start{ Geometry3D::Position{ 0.0f, 0.0f, 1.0000005f },
                                                   Geometry3D::Position{ 0.0f, 0.0f, 2.0f } };
        constexpr Geometry3D::Segment2P near_end{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                 Geometry3D::Position{ 0.0f, 0.0f, 0.9999995f } };
        constexpr Geometry3D::Segment2P outside{ Geometry3D::Position{ 0.0f, 0.0f, 1.000002f },
                                                 Geometry3D::Position{ 0.0f, 0.0f, 2.0f } };
        Geometry3D::LinearIntersection hit{};
        if (!Geometry3D::intersect(near_start, plane, hit))
        {
            return false;
        }
        if (hit.t != 0.0f || !same_bits(hit.point, Geometry3D::Position{ 0.0f, 0.0f, 1.0000005f }))
        {
            return false;
        }
        if (!Geometry3D::intersect(near_end, plane, hit))
        {
            return false;
        }
        if (hit.t != 1.0f || !same_bits(hit.point, Geometry3D::Position{ 0.0f, 0.0f, 0.9999995f }))
        {
            return false;
        }
        return !Geometry3D::intersect(outside, plane, hit);
    }());

    // ---------------------------------------------------------------- 接口版本 8：标量 / 向量 / 四元数
    static_assert(sizeof(PlaneSide) == sizeof(std::uint8_t));
    static_assert(sizeof(AxisAngle<float>) == 16 && alignof(AxisAngle<float>) == alignof(float));
    static_assert(sizeof(AxisAngle<double>) == 32 && alignof(AxisAngle<double>) == alignof(double));
    static_assert(sizeof(EulerAngles<float>) == 12 && alignof(EulerAngles<float>) == alignof(float));
    static_assert(sizeof(EulerAngles<double>) == 24 && alignof(EulerAngles<double>) == alignof(double));
    static_assert(sizeof(TwistSwing<float>) == 32 && alignof(TwistSwing<float>) == 16);
    static_assert(sizeof(TwistSwing<double>) == 64 && alignof(TwistSwing<double>) == 16);
    static_assert(sizeof(OrthonormalBasis<float>) == 24 && alignof(OrthonormalBasis<float>) == alignof(float));
    static_assert(sizeof(OrthonormalBasis<double>) == 48 && alignof(OrthonormalBasis<double>) == alignof(double));

    static_assert(std::is_trivially_copyable_v<AxisAngle<float>> && std::is_standard_layout_v<AxisAngle<float>>);
    static_assert(std::is_trivially_copyable_v<AxisAngle<double>> && std::is_standard_layout_v<AxisAngle<double>>);
    static_assert(std::is_trivially_copyable_v<EulerAngles<float>> && std::is_standard_layout_v<EulerAngles<float>>);
    static_assert(std::is_trivially_copyable_v<EulerAngles<double>> && std::is_standard_layout_v<EulerAngles<double>>);
    static_assert(std::is_trivially_copyable_v<TwistSwing<float>> && std::is_standard_layout_v<TwistSwing<float>>);
    static_assert(std::is_trivially_copyable_v<TwistSwing<double>> && std::is_standard_layout_v<TwistSwing<double>>);
    static_assert(std::is_trivially_copyable_v<OrthonormalBasis<float>> && std::is_standard_layout_v<OrthonormalBasis<float>>);
    static_assert(std::is_trivially_copyable_v<OrthonormalBasis<double>> && std::is_standard_layout_v<OrthonormalBasis<double>>);

    // 标量：角度换算 / 折回值域与 NaN / 非有限向量返回 NaN / 单位化溢出失败且不写 out / twist_swing
    static_assert([]() constexpr noexcept -> bool {
        constexpr float nan_value = std::numeric_limits<float>::quiet_NaN();
        const float wrapped_nan = wrap_angle(nan_value);
        if (!(wrapped_nan != wrapped_nan))
        {
            return false;
        }
        const float wrapped_pi = wrap_angle(kPi<float>);
        if (!Detail::less(wrapped_pi, kPi<float>) || Detail::less(wrapped_pi, -kPi<float>))
        {
            return false;
        }
        const float wrapped_three = wrap_angle(3.5f);
        if (!Detail::less(wrapped_three, kPi<float>) || Detail::less(wrapped_three, -kPi<float>))
        {
            return false;
        }
        if (!is_close(degrees_to_radians(180.0f), kPi<float>, 1e-6f))
        {
            return false;
        }

        const Vec2 perp = perpendicular_2d(Vec2{ nan_value, 0.0f });
        if (!(perp[0] != perp[0]) || !(perp[1] != perp[1]))
        {
            return false;
        }
        const Vec2 projected = project_onto(Vec2{ nan_value, 1.0f }, Vec2{ 1.0f, 0.0f });
        if (!(projected[0] != projected[0]) || !(projected[1] != projected[1]))
        {
            return false;
        }
        const Vec2 rejected = reject_from(Vec2{ 1.0f, nan_value }, Vec2{ 1.0f, 0.0f });
        if (!(rejected[0] != rejected[0]) || !(rejected[1] != rejected[1]))
        {
            return false;
        }
        const OrthonormalBasis<float> empty_basis = orthonormal_basis(Vec3{ nan_value, 0.0f, 0.0f });
        if (!(empty_basis.tangent[0] != empty_basis.tangent[0]) || !(empty_basis.bitangent[2] != empty_basis.bitangent[2]))
        {
            return false;
        }

        // NaN 输入走失败通道且不修改 out
        Vec2 unchanged_vector{ 7.0f, 8.0f };
        if (Vec2{ nan_value, 1.0f }.try_normalized(unchanged_vector))
        {
            return false;
        }
        if (unchanged_vector[0] != 7.0f || unchanged_vector[1] != 8.0f)
        {
            return false;
        }

        // twist_swing：奇异点（w == 0 且投影退化）回退 identity / q；w != 0 落容差带返回 NaN
        constexpr Quat half_turn_x{ 0.0f, 1.0f, 0.0f, 0.0f };
        const TwistSwing<float> singular = half_turn_x.twist_swing(Vec3{ 1.0f, 0.0f, 0.0f });
        if (!(singular.twist == Quat::identity()) || !(singular.swing == half_turn_x))
        {
            return false;
        }
        const Quat narrow_band{ 0.0f, 1.0f, 0.0f, 1.0e-7f };
        const TwistSwing<float> band = narrow_band.twist_swing(Vec3{ 1.0f, 0.0f, 0.0f });
        return (band.twist.x() != band.twist.x()) && (band.swing.w() != band.swing.w());
    }());

    // ---------------------------------------------------------------- 接口版本 8：点 / 标架 / TRS / 矩阵计算
    static_assert(sizeof(Geometry2D::Position) == 8 && alignof(Geometry2D::Position) == alignof(float));
    static_assert(sizeof(Geometry2D::Positiond) == 16 && alignof(Geometry2D::Positiond) == alignof(double));
    static_assert(sizeof(Geometry3D::Position) == 12 && alignof(Geometry3D::Position) == alignof(float));
    static_assert(sizeof(Geometry3D::Positiond) == 24 && alignof(Geometry3D::Positiond) == alignof(double));
    static_assert(sizeof(Geometry3D::Coordinate) == 32 && alignof(Geometry3D::Coordinate) == 16);
    static_assert(sizeof(Geometry3D::Coordinated) == 64 && alignof(Geometry3D::Coordinated) == 16);
    static_assert(sizeof(Trs<float>) == 48 && alignof(Trs<float>) == 16);
    static_assert(sizeof(Trs<double>) == 96 && alignof(Trs<double>) == 16);

    static_assert(std::is_trivially_copyable_v<Geometry2D::Positiond> && std::is_standard_layout_v<Geometry2D::Positiond>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Positiond> && std::is_standard_layout_v<Geometry3D::Positiond>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::Coordinated> && std::is_standard_layout_v<Geometry3D::Coordinated>);
    static_assert(std::is_trivially_copyable_v<Trs<float>> && std::is_standard_layout_v<Trs<float>>);
    static_assert(std::is_trivially_copyable_v<Trs<double>> && std::is_standard_layout_v<Trs<double>>);

    static_assert(kHomogeneousWTolerance == homogeneous_w_tolerance<float>());
    static_assert((Geometry3D::Position{ 1.0f, 2.0f, 3.0f } * 2).y() == 4.0f);
    static_assert(lerp(Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 2.0f, 2.0f }, 0.5f).x() == 1.0f);

    static_assert([]() constexpr noexcept -> bool {
        // try_from_axes：右手基成功、左手基失败且不修改 out
        Geometry3D::Coordinate frame{};
        if (!Geometry3D::Coordinate::try_from_axes(Geometry3D::Position{ 1.0f, 2.0f, 3.0f },
                                                   Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f }, frame))
        {
            return false;
        }
        if (frame.origin().x() != 1.0f || frame.orientation().w() != 1.0f)
        {
            return false;
        }
        Geometry3D::Coordinate sentinel{ Geometry3D::Position{ 9.0f, 9.0f, 9.0f }, Quat{ 0.0f, 0.0f, 1.0f, 0.0f } };
        if (Geometry3D::Coordinate::try_from_axes(Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                                  Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, -1.0f }, sentinel))
        {
            return false;
        }
        if (sentinel.origin().x() != 9.0f || sentinel.orientation().z() != 1.0f)
        {
            return false;
        }

        // mirrored：位置 z 取反、朝向虚部 x / y 取反
        const Geometry3D::Coordinate source{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, Quat{ 0.0f, 0.0f, 1.0f, 0.0f } };
        const Geometry3D::Coordinate mirrored = source.mirrored();
        if (mirrored.origin().x() != 1.0f || mirrored.origin().y() != 2.0f || mirrored.origin().z() != -3.0f)
        {
            return false;
        }
        if (!(mirrored.orientation() == source.orientation()))
        {
            return false;
        }

        // TRS 复合 / 分解往返与失败通道
        const Trs<float> trs{ Vec3{ 1.0f, 2.0f, 3.0f }, Quat{ 0.0f, 0.0f, 1.0f, 0.0f }, Vec3{ 2.0f, 3.0f, 4.0f } };
        const Mat4 trs_matrix = compose_trs(trs);
        Trs<float> decomposed{};
        if (!try_decompose_trs(trs_matrix, decomposed))
        {
            return false;
        }
        const Mat4 rebuilt = compose_trs(decomposed);
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t col = 0; col < 4; ++col)
            {
                if (!is_close(rebuilt(row, col), trs_matrix(row, col), 1e-5f))
                {
                    return false;
                }
            }
        }
        Trs<float> sentinel_trs{ Vec3{ 5.0f, 5.0f, 5.0f }, Quat::identity(), Vec3{ 6.0f, 6.0f, 6.0f } };
        if (try_decompose_trs(scaling(Vec3{ 0.0f, 1.0f, 1.0f }), sentinel_trs))
        {
            return false;
        }
        if (sentinel_trs.translation[0] != 5.0f || sentinel_trs.scale[0] != 6.0f)
        {
            return false;
        }
        Mat4 non_affine = translation(Vec3{ 0.0f, 0.0f, 0.0f });
        non_affine(3, 0) = 1.0f;
        if (try_decompose_trs(non_affine, sentinel_trs))
        {
            return false;
        }

        // 2D / 3D 齐次变换、方向、齐次向量与法线矩阵
        Geometry3D::Position point_out{};
        if (!transform_point(translation(Vec3{ 0.0f, 0.0f, 5.0f }), Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, point_out))
        {
            return false;
        }
        if (point_out.x() != 1.0f || point_out.y() != 2.0f || point_out.z() != 8.0f)
        {
            return false;
        }
        Geometry3D::Position unchanged_point{ 4.0f, 5.0f, 6.0f };
        if (transform_point(Mat4{}, Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, unchanged_point))
        {
            return false;
        }
        if (unchanged_point.x() != 4.0f || unchanged_point.z() != 6.0f)
        {
            return false;
        }
        Geometry2D::Position point2_out{};
        if (!transform_point(translation_2d(Vec2{ 2.0f, 3.0f }), Geometry2D::Position{ 1.0f, 1.0f }, point2_out))
        {
            return false;
        }
        if (point2_out.x() != 3.0f || point2_out.y() != 4.0f)
        {
            return false;
        }
        const Vec3 direction = transform_direction(scaling(Vec3{ 2.0f, 3.0f, 4.0f }), Vec3{ 1.0f, 1.0f, 1.0f });
        if (direction[0] != 2.0f || direction[1] != 3.0f || direction[2] != 4.0f)
        {
            return false;
        }
        const Vec2 direction2 = transform_direction(scaling_2d(Vec2{ 2.0f, 4.0f }), Vec2{ 1.0f, 1.0f });
        if (direction2[0] != 2.0f || direction2[1] != 4.0f)
        {
            return false;
        }
        const Vector<float, 4> homogeneous = transform_homogeneous(translation(Vec3{ 1.0f, 2.0f, 3.0f }),
                                                                   Vector<float, 4>{ 0.0f, 0.0f, 0.0f, 1.0f });
        if (homogeneous[0] != 1.0f || homogeneous[1] != 2.0f || homogeneous[2] != 3.0f || homogeneous[3] != 1.0f)
        {
            return false;
        }
        Mat3 normal_matrix{};
        if (!try_normal_matrix(scaling(Vec3{ 2.0f, 1.0f, 1.0f }), normal_matrix))
        {
            return false;
        }
        const Vec3 transformed_normal = transform_normal(normal_matrix, Vec3{ 1.0f, 0.0f, 0.0f });
        if (transformed_normal[0] != 0.5f || transformed_normal[1] != 0.0f || transformed_normal[2] != 0.0f)
        {
            return false;
        }
        Mat3 normal_sentinel = Mat3::identity() * 3.0f;
        if (try_normal_matrix(scaling(Vec3{ 0.0f, 1.0f, 1.0f }), normal_sentinel))
        {
            return false;
        }
        return normal_sentinel(0, 0) == 3.0f;
    }());

    // ---------------------------------------------------------------- 接口版本 8：图元对最近点 / 距离
    static_assert(sizeof(Geometry2D::ProximityResult) == 28 && alignof(Geometry2D::ProximityResult) == alignof(float));
    static_assert(sizeof(Geometry3D::ProximityResult) == 36 && alignof(Geometry3D::ProximityResult) == alignof(float));
    static_assert(std::is_trivially_copyable_v<Geometry2D::ProximityResult>
                  && std::is_standard_layout_v<Geometry2D::ProximityResult>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::ProximityResult>
                  && std::is_standard_layout_v<Geometry3D::ProximityResult>);

    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Segment2P segment_a{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 1.0f, 0.0f } };
        constexpr Geometry2D::Segment2P segment_b{ Geometry2D::Position{ 0.0f, 2.0f }, Geometry2D::Position{ 1.0f, 2.0f } };
        const Geometry2D::ProximityResult apart = Geometry2D::closest_points(segment_a, segment_b);
        if (apart.distance_squared != 4.0f)
        {
            return false;
        }
        if (apart.parameter_a < 0.0f || apart.parameter_a > 1.0f
            || apart.parameter_b < 0.0f || apart.parameter_b > 1.0f)
        {
            return false;
        }
        // 参数由见证点重算，point_at(parameter) 与见证只在 1 ulp 量级一致
        const Geometry2D::Position rebuilt_a = Geometry2D::point_at(segment_a, apart.parameter_a);
        const Geometry2D::Position rebuilt_b = Geometry2D::point_at(segment_b, apart.parameter_b);
        if (!is_close(rebuilt_a.x(), apart.point_a.x(), 1e-5f) || !is_close(rebuilt_a.y(), apart.point_a.y(), 1e-5f)
            || !is_close(rebuilt_b.x(), apart.point_b.x(), 1e-5f) || !is_close(rebuilt_b.y(), apart.point_b.y(), 1e-5f))
        {
            return false;
        }

        // 相交：距离平方为 0、射线参数 >= 0、两侧见证为同一公共点
        constexpr Geometry2D::Ray ray{ Geometry2D::Position{ 0.0f, 0.0f }, Vec2{ 1.0f, 0.0f } };
        constexpr Geometry2D::Segment2P vertical{ Geometry2D::Position{ 2.0f, -1.0f }, Geometry2D::Position{ 2.0f, 1.0f } };
        const Geometry2D::ProximityResult hit = Geometry2D::closest_points(ray, vertical);
        if (hit.distance_squared != 0.0f)
        {
            return false;
        }
        if (!is_close(hit.parameter_a, 2.0f, 1e-5f) || !same_bits(hit.point_a, hit.point_b))
        {
            return false;
        }

        // 无参数图元侧参数为 NaN
        constexpr Geometry2D::Circle circle_a{ Geometry2D::Position{ 0.0f, 0.0f }, 1.0f };
        constexpr Geometry2D::Circle circle_b{ Geometry2D::Position{ 3.0f, 0.0f }, 1.0f };
        const Geometry2D::ProximityResult circles = Geometry2D::closest_points(circle_a, circle_b);
        if (circles.distance_squared != 1.0f)
        {
            return false;
        }
        if (!(circles.parameter_a != circles.parameter_a) || !(circles.parameter_b != circles.parameter_b))
        {
            return false;
        }
        if (!is_close(circles.point_a.x(), 1.0f, 1e-5f) || !is_close(circles.point_b.x(), 2.0f, 1e-5f))
        {
            return false;
        }

        // 重叠归 0 且见证为同一公共点
        constexpr Geometry2D::AABBMinMax box_a{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 2.0f, 2.0f } };
        constexpr Geometry2D::AABBMinMax box_b{ Geometry2D::Position{ 1.0f, 1.0f }, Geometry2D::Position{ 3.0f, 3.0f } };
        const Geometry2D::ProximityResult overlap = Geometry2D::closest_points(box_a, box_b);
        if (overlap.distance_squared != 0.0f || !same_bits(overlap.point_a, overlap.point_b))
        {
            return false;
        }

        // 退化输入五字段全 NaN
        constexpr Geometry2D::Segment2P degenerate{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 0.0f, 0.0f } };
        const Geometry2D::ProximityResult failed = Geometry2D::closest_points(degenerate, segment_a);
        if (!(failed.distance_squared != failed.distance_squared))
        {
            return false;
        }
        if (!(failed.parameter_a != failed.parameter_a) || !(failed.parameter_b != failed.parameter_b))
        {
            return false;
        }
        return (failed.point_a.x() != failed.point_a.x()) && (failed.point_b.y() != failed.point_b.y());
    }());

    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry3D::Line2P line_a{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Line2P line_b{ Geometry3D::Position{ 0.0f, 1.0f, 2.0f }, Geometry3D::Position{ 1.0f, 1.0f, 2.0f } };
        const Geometry3D::ProximityResult parallel = Geometry3D::closest_points(line_a, line_b);
        if (parallel.distance_squared != 5.0f)
        {
            return false;
        }
        const Geometry3D::Position rebuilt_a = Geometry3D::point_at(line_a, parallel.parameter_a);
        const Geometry3D::Position rebuilt_b = Geometry3D::point_at(line_b, parallel.parameter_b);
        if (!is_close(rebuilt_a.x(), parallel.point_a.x(), 1e-5f) || !is_close(rebuilt_a.y(), parallel.point_a.y(), 1e-5f)
            || !is_close(rebuilt_a.z(), parallel.point_a.z(), 1e-5f)
            || !is_close(rebuilt_b.x(), parallel.point_b.x(), 1e-5f) || !is_close(rebuilt_b.y(), parallel.point_b.y(), 1e-5f)
            || !is_close(rebuilt_b.z(), parallel.point_b.z(), 1e-5f))
        {
            return false;
        }

        // 球 × 球内含：重叠归 0、两侧见证为同一公共点、参数 NaN
        constexpr Geometry3D::Sphere sphere_a{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f };
        constexpr Geometry3D::Sphere sphere_b{ Geometry3D::Position{ 0.5f, 0.0f, 0.0f }, 1.0f };
        const Geometry3D::ProximityResult overlap = Geometry3D::closest_points(sphere_a, sphere_b);
        if (overlap.distance_squared != 0.0f || !same_bits(overlap.point_a, overlap.point_b))
        {
            return false;
        }
        if (!(overlap.parameter_a != overlap.parameter_a) || !(overlap.parameter_b != overlap.parameter_b))
        {
            return false;
        }

        // 退化输入五字段全 NaN
        constexpr Geometry3D::Sphere degenerate{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 0.0f };
        const Geometry3D::ProximityResult failed = Geometry3D::closest_points(degenerate, sphere_a);
        if (!(failed.distance_squared != failed.distance_squared) || !(failed.point_a.x() != failed.point_a.x()))
        {
            return false;
        }
        return (failed.parameter_a != failed.parameter_a) && (failed.parameter_b != failed.parameter_b);
    }());

    // ---------------------------------------------------------------- 接口版本 8：相交层三态富结果与结果布局
    static_assert(sizeof(IntersectionState) == sizeof(std::uint8_t));
    static_assert(sizeof(Geometry2D::LinearPairIntersection) == 40
                  && alignof(Geometry2D::LinearPairIntersection) == alignof(float));
    static_assert(sizeof(Geometry3D::LinearPairIntersection) == 48
                  && alignof(Geometry3D::LinearPairIntersection) == alignof(float));
    static_assert(sizeof(Geometry3D::PlanePairIntersection) == 28
                  && alignof(Geometry3D::PlanePairIntersection) == alignof(float));
    static_assert(std::is_trivially_copyable_v<Geometry2D::LinearPairIntersection>
                  && std::is_standard_layout_v<Geometry2D::LinearPairIntersection>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::LinearPairIntersection>
                  && std::is_standard_layout_v<Geometry3D::LinearPairIntersection>);
    static_assert(std::is_trivially_copyable_v<Geometry3D::PlanePairIntersection>
                  && std::is_standard_layout_v<Geometry3D::PlanePairIntersection>);

    static_assert([]() constexpr noexcept -> bool {
        constexpr Geometry2D::Line2P line_x{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 4.0f, 0.0f } };
        constexpr Geometry2D::Line2P line_y{ Geometry2D::Position{ 2.0f, -2.0f }, Geometry2D::Position{ 2.0f, 2.0f } };
        const Geometry2D::LinearPairIntersection point_result = Geometry2D::intersect_pair(line_x, line_y);
        if (point_result.state != IntersectionState::Point || point_result.distance_squared != 0.0f)
        {
            return false;
        }
        if (point_result.t_near != point_result.t_far || point_result.s_near != point_result.s_far)
        {
            return false;
        }
        if (!same_bits(point_result.point_a, Geometry2D::Position{ 2.0f, 0.0f }))
        {
            return false;
        }

        constexpr Geometry2D::Segment2P segment_a{ Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 2.0f, 0.0f } };
        constexpr Geometry2D::Segment2P segment_b{ Geometry2D::Position{ 1.0f, 0.0f }, Geometry2D::Position{ 3.0f, 0.0f } };
        const Geometry2D::LinearPairIntersection overlap_result = Geometry2D::intersect_pair(segment_a, segment_b);
        if (overlap_result.state != IntersectionState::Overlap)
        {
            return false;
        }
        if (overlap_result.t_near != 0.5f || overlap_result.t_far != 1.0f
            || overlap_result.s_near != 0.0f || overlap_result.s_far != 0.5f)
        {
            return false;
        }
        const Geometry2D::LinearPairIntersection coincident_result = Geometry2D::intersect_pair(segment_a, segment_a);
        if (coincident_result.state != IntersectionState::Coincident)
        {
            return false;
        }

        constexpr Geometry2D::Segment2P far_segment{ Geometry2D::Position{ 0.0f, 2.0f }, Geometry2D::Position{ 2.0f, 2.0f } };
        const Geometry2D::LinearPairIntersection none_result = Geometry2D::intersect_pair(segment_a, far_segment);
        if (none_result.state != IntersectionState::None || none_result.distance_squared != 4.0f)
        {
            return false;
        }

        // 3D 线性两两：唯一交点富结果
        constexpr Geometry3D::Line2P x_axis{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Geometry3D::Position{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::Line2P y_axis{ Geometry3D::Position{ 0.0f, -1.0f, 0.0f }, Geometry3D::Position{ 0.0f, 1.0f, 0.0f } };
        const Geometry3D::LinearPairIntersection crossing = Geometry3D::intersect_pair(x_axis, y_axis);
        if (crossing.state != IntersectionState::Point || crossing.distance_squared != 0.0f)
        {
            return false;
        }
        if (!same_bits(crossing.point_a, Geometry3D::Position{ 0.0f, 0.0f, 0.0f })
            || !is_close(crossing.s_near, 0.5f, 1e-5f))
        {
            return false;
        }

        // Plane × Plane：交线 / 平行 / 重合
        constexpr Geometry3D::PlanePN plane_xy{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::PlanePN plane_xz{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
        const Geometry3D::PlanePairIntersection plane_line = Geometry3D::intersect_pair(plane_xy, plane_xz);
        if (plane_line.state != IntersectionState::Line)
        {
            return false;
        }
        if (!same_bits(plane_line.point, Geometry3D::Position{ 0.0f, 0.0f, 0.0f })
            || !same_bits(plane_line.direction, Vec3{ -1.0f, 0.0f, 0.0f }))
        {
            return false;
        }
        constexpr Geometry3D::PlanePN plane_z_two{ Geometry3D::Position{ 0.0f, 0.0f, 2.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const Geometry3D::PlanePairIntersection parallel_planes = Geometry3D::intersect_pair(plane_xy, plane_z_two);
        if (parallel_planes.state != IntersectionState::None)
        {
            return false;
        }
        if (!(parallel_planes.point.x() != parallel_planes.point.x())
            || !(parallel_planes.direction[0] != parallel_planes.direction[0]))
        {
            return false;
        }
        if (Geometry3D::intersect_pair(plane_xy, plane_xy).state != IntersectionState::Coincident)
        {
            return false;
        }

        // 非有限输入：state == None 且数值与见证字段全部 NaN
        constexpr float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Geometry3D::PlanePN bad_plane{ Geometry3D::Position{ nan_value, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const Geometry3D::PlanePairIntersection bad_result = Geometry3D::intersect_pair(plane_xy, bad_plane);
        if (bad_result.state != IntersectionState::None)
        {
            return false;
        }
        return (bad_result.point.x() != bad_result.point.x())
            && (bad_result.direction[2] != bad_result.direction[2]);
    }());

    // ---------------------------------------------------------------- 接口版本 8：Frustum 查询 / 相交 / 距离
    static_assert([]() constexpr noexcept -> bool {
        // 手工构造向内法向的立方体视锥 [-1, 1]^3
        constexpr Geometry3D::PlanePN face_x_neg{ Geometry3D::Position{ -1.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::PlanePN face_x_pos{ Geometry3D::Position{ 1.0f, 0.0f, 0.0f }, Vec3{ -1.0f, 0.0f, 0.0f } };
        constexpr Geometry3D::PlanePN face_y_neg{ Geometry3D::Position{ 0.0f, -1.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
        constexpr Geometry3D::PlanePN face_y_pos{ Geometry3D::Position{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f } };
        constexpr Geometry3D::PlanePN face_z_neg{ Geometry3D::Position{ 0.0f, 0.0f, -1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::PlanePN face_z_pos{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
        constexpr Geometry3D::Frustum cube{ face_x_neg, face_x_pos, face_y_neg, face_y_pos, face_z_neg, face_z_pos };
        if (Geometry3D::is_degenerate(cube))
        {
            return false;
        }
        if (!Geometry3D::contains(cube, Geometry3D::Position{ 0.0f, 0.0f, 0.0f })
            || !Geometry3D::contains(cube, Geometry3D::Position{ 1.0f, 1.0f, 1.0f })
            || Geometry3D::contains(cube, Geometry3D::Position{ 2.0f, 0.0f, 0.0f }))
        {
            return false;
        }
        // contains 为真时 closest_point 返回 point 本身（逐位相等）；外部点投影到最近面
        const Geometry3D::Position inside_point = Geometry3D::closest_point(cube, Geometry3D::Position{ 0.25f, 0.5f, 0.75f });
        if (!same_bits(inside_point, Geometry3D::Position{ 0.25f, 0.5f, 0.75f }))
        {
            return false;
        }
        const Geometry3D::Position nearest = Geometry3D::closest_point(cube, Geometry3D::Position{ 2.0f, 0.0f, 0.0f });
        if (!same_bits(nearest, Geometry3D::Position{ 1.0f, 0.0f, 0.0f })
            || Geometry3D::distance(cube, Geometry3D::Position{ 2.0f, 0.0f, 0.0f }) != 1.0f)
        {
            return false;
        }
        const Geometry3D::AABBMinMax bounds = Geometry3D::bounds_of(cube);
        if (!same_bits(bounds.min, Geometry3D::Position{ -1.0f, -1.0f, -1.0f })
            || !same_bits(bounds.max, Geometry3D::Position{ 1.0f, 1.0f, 1.0f }))
        {
            return false;
        }

        // 线段 × 视锥裁剪：t_near / t_far 在 0.25 / 0.75 容差邻域内
        constexpr Geometry3D::Segment2P through{ Geometry3D::Position{ -2.0f, 0.0f, 0.0f },
                                                 Geometry3D::Position{ 2.0f, 0.0f, 0.0f } };
        Geometry3D::LinearInterval clip{};
        if (!Geometry3D::intersect(cube, through, clip))
        {
            return false;
        }
        if (!is_close(clip.t_near, 0.25f, 1e-4f) || !is_close(clip.t_far, 0.75f, 1e-4f))
        {
            return false;
        }

        // 视锥 × 球相交与视锥 × 线段的最近点 / 距离（视锥侧参数恒为 NaN）
        if (!Geometry3D::intersects(cube, Geometry3D::Sphere{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 0.5f })
            || Geometry3D::intersects(cube, Geometry3D::Sphere{ Geometry3D::Position{ 2.0f, 0.0f, 0.0f }, 0.5f }))
        {
            return false;
        }
        constexpr Geometry3D::Segment2P outside_segment{ Geometry3D::Position{ 2.0f, 0.0f, 0.0f },
                                                         Geometry3D::Position{ 2.0f, 0.0f, 1.0f } };
        const Geometry3D::ProximityResult proximity = Geometry3D::closest_points(cube, outside_segment);
        if (!(proximity.parameter_a != proximity.parameter_a))
        {
            return false;
        }
        if (!is_close(proximity.parameter_b, 0.0f, 1e-5f) || !is_close(proximity.distance_squared, 1.0f, 1e-4f))
        {
            return false;
        }

        // 退化（NaN 法向）：contains false，数值查询 NaN，相交 false
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Geometry3D::PlanePN bad_face{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ nan_value, 0.0f, 0.0f } };
        const Geometry3D::Frustum degenerate{ bad_face, face_x_pos, face_y_neg, face_y_pos, face_z_neg, face_z_pos };
        if (!Geometry3D::is_degenerate(degenerate)
            || Geometry3D::contains(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f }))
        {
            return false;
        }
        const Geometry3D::Position nan_point = Geometry3D::closest_point(degenerate, Geometry3D::Position{ 0.0f, 0.0f, 0.0f });
        if (!(nan_point.x() != nan_point.x()))
        {
            return false;
        }
        if (Geometry3D::intersects(degenerate, Geometry3D::Sphere{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f }))
        {
            return false;
        }

        // 无界视锥（z 方向无上界）：contains 为真的点仍返回自身，外部点与距离 / bounds_of 走失败通道；
        // 无界时区域相交与 9 对距离一律返回失败
        constexpr Geometry3D::PlanePN slab_z{ Geometry3D::Position{ 0.0f, 0.0f, -1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        constexpr Geometry3D::Frustum unbounded{ face_x_neg, face_x_pos, face_y_neg, face_y_pos, slab_z, slab_z };
        if (Geometry3D::is_degenerate(unbounded) || !Geometry3D::contains(unbounded, Geometry3D::Position{ 0.0f, 0.0f, 0.0f }))
        {
            return false;
        }
        const Geometry3D::Position unbounded_point = Geometry3D::closest_point(unbounded, Geometry3D::Position{ 2.0f, 0.0f, 0.0f });
        const Geometry3D::AABBMinMax unbounded_bounds = Geometry3D::bounds_of(unbounded);
        if (!(unbounded_point.z() != unbounded_point.z()) || !(unbounded_bounds.min.x() != unbounded_bounds.min.x()))
        {
            return false;
        }
        const float unbounded_distance = Geometry3D::distance(unbounded, Geometry3D::Position{ 2.0f, 0.0f, 0.0f });
        if (!(unbounded_distance != unbounded_distance))
        {
            return false;
        }
        constexpr Geometry3D::Sphere unit_sphere{ Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, 1.0f };
        // 区域相交的判据是 `distance_squared(frustum, shape) <= tol²`；无界时距离平方为 NaN，
        // 这里只断言 NaN 来源（MSVC 常量求值器对 NaN 的 `<=` 有已知缺陷，不以布尔入口作常量断言）
        const float unbounded_sphere_distance = Geometry3D::distance_squared(unbounded, unit_sphere);
        if (!(unbounded_sphere_distance != unbounded_sphere_distance))
        {
            return false;
        }
        const Geometry3D::ProximityResult unbounded_proximity = Geometry3D::closest_points(unbounded, unit_sphere);
        return unbounded_proximity.distance_squared != unbounded_proximity.distance_squared;
    }());
} // namespace ID::Math::Detail
