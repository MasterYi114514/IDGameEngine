#pragma once

#include <cstdint>
#include <span>

#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Sphere.hpp"

namespace ID::Physics::RigidBody
{
    /**
     *  @brief 碰撞箱类型枚举
     *  @note  每当在 CollisionShape 中添加新的枚举值时，都需要做：
     *          1. 在 CollisionShapePayload 中添加新的特化
     *          2. 在 CollisionShapePayload 下方添加新的别名设置
     *          3. 在 Collider 中添加 union 成员和对应的 storage 分支
     *          4. 补充刚体创建时的形状参数校验
    */
    enum class CollisionShape : std::uint8_t
    {
        Sphere = 0,     // 球形
        Box,            // 有向长方体
        Capsule,        // 胶囊体
        ConvexHull,     // 凸包
        TriangleMesh,   // 三角网格
        Heightfield,    // 高度场

        Count,          // 枚举值数量
    };

    // 几何数据使用刚体局部坐标，不做合法性校验。Count 仅用于计数，不提供特化。
    // span 不持有数据；调用方须保证底层存储在所有引用它的载荷使用期间有效。
    template <CollisionShape Shape>
    struct CollisionShapePayload;

    template <>
    struct CollisionShapePayload<CollisionShape::Sphere> : public Math::Geometry3D::Sphere
    {
        static constexpr CollisionShape kCollisionShapeType = CollisionShape::Sphere;
    };

    template <>
    struct CollisionShapePayload<CollisionShape::Box>
        : public Math::Geometry3D::OBB<Math::Geometry3D::OBBDataStructure::CenterHalfExtentOrientation>
    {
        static constexpr CollisionShape kCollisionShapeType = CollisionShape::Box;
    };

    template <>
    struct CollisionShapePayload<CollisionShape::Capsule>
    {
        static constexpr CollisionShape kCollisionShapeType = CollisionShape::Capsule;

        // 线段两端为半球球心；两端重合时按球体处理。
        Math::Geometry3D::Segment<Math::Geometry3D::SegmentDataStructure::TwoPoints> axis;
        float radius;   // 有限且严格为正
    };

    template <>
    struct CollisionShapePayload<CollisionShape::ConvexHull>
    {
        static constexpr CollisionShape kCollisionShapeType = CollisionShape::ConvexHull;

        // 凸包顶点，无需排序；实体凸包至少包含四个不共面的点。
        std::span<const Math::Geometry3D::Position> vertices;
    };

    template <>
    struct CollisionShapePayload<CollisionShape::TriangleMesh>
    {
        static constexpr CollisionShape kCollisionShapeType = CollisionShape::TriangleMesh;

        std::span<const Math::Geometry3D::Position> vertices;
        // 每三个索引按绕序组成一个三角形，索引均小于 vertices.size()。
        std::span<const std::uint32_t> indices;
    };

    template <>
    struct CollisionShapePayload<CollisionShape::Heightfield>
    {
        static constexpr CollisionShape kCollisionShapeType = CollisionShape::Heightfield;

        // XZ 平面上的规则网格，行沿 +Z、列沿 +X；行列数均为采样点数，至少为 2。
        Math::Geometry3D::Position origin;  // 第 0 行第 0 列的零高度位置
        std::uint32_t rows;
        std::uint32_t columns;
        float spacing_x;   // 相邻列间距，有限且严格为正
        float spacing_z;   // 相邻行间距，有限且严格为正

        // 共 rows * columns 个采样值，heights[row * columns + column] 为相对 origin 的 Y 偏移。
        std::span<const float> heights;
    };

    static_assert(sizeof(CollisionShapePayload<CollisionShape::Sphere>) == sizeof(Math::Geometry3D::Sphere));
    static_assert(sizeof(CollisionShapePayload<CollisionShape::Box>) ==
                  sizeof(Math::Geometry3D::OBB<Math::Geometry3D::OBBDataStructure::CenterHalfExtentOrientation>));

    // 别名设置
    using SpherePayload = CollisionShapePayload<CollisionShape::Sphere>;
    using BoxPayload = CollisionShapePayload<CollisionShape::Box>;
    using CapsulePayload = CollisionShapePayload<CollisionShape::Capsule>;
    using ConvexHullPayload = CollisionShapePayload<CollisionShape::ConvexHull>;
    using TriangleMeshPayload = CollisionShapePayload<CollisionShape::TriangleMesh>;
    using HeightfieldPayload = CollisionShapePayload<CollisionShape::Heightfield>;

} // namespace ID::Physics::RigidBody