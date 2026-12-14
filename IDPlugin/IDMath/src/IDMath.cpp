/**
 *  IDMath 的契约自检翻译单元。
 *
 *  本插件是“模板与 constexpr 留在头里、少量运行期实现放在 src”的混合形态，本 TU 只做两件事：
 *  1. 作为库目标的锚点翻译单元（插件构建要求每个目标至少有一个源文件）；
 *  2. 把 README 里承诺过的公开契约变成 `static_assert`：布局（`sizeof` / `alignof`）、
 *     平凡可拷贝、standard layout，以及“标量实现可在常量表达式里求值”（含标架往返
 *     与仿射求逆）；图元的数据表示同样按这三类断言固定，并额外断言
 *     `convert_structure` 的常量表达式往返。这些承诺一旦被后来的改动破坏，在构建库的时候就会先失败，
 *     而不是等到消费者在别的配置下踩坑。
 *
 *  真正的运行期实现只有 `src/Container/Quaternion.cpp`：`from_axis_angle` /
 *  `from_euler_xyz` / `slerp`（依赖 sin/cos/acos），文件末尾为 `float` / `double`
 *  显式实例化。
 */

#include "IDMath.hpp"

#include <cstddef>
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
} // namespace ID::Math::Detail
