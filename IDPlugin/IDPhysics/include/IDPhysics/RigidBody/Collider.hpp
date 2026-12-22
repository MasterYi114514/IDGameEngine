#pragma once

#include <memory>
#include <type_traits>

#include "CollisionShape.hpp"

namespace ID::Physics::RigidBody
{
    /**
     *  单个碰撞体，始终持有一种形状。几何参数由调用方保证合法。
     *  复制碰撞体只复制载荷；凸包、网格和高度场的底层数据仍由调用方持有。
     */
    class Collider
    {
    public:
        // 默认形状为局部原点处的单位球。
        constexpr Collider() noexcept : Collider{ SpherePayload{ { {}, 1.0f } } } { }

        template <CollisionShape Shape>
        explicit constexpr Collider(const CollisionShapePayload<Shape>& payload) noexcept
        {
            set_shape(payload);
        }

        [[nodiscard]] constexpr CollisionShape shape() const noexcept
        {
            return m_collisionShape;
        }

        template <CollisionShape Shape>
        [[nodiscard]] constexpr bool is() const noexcept
        {
            static_assert(Shape < CollisionShape::Count);
            return m_collisionShape == Shape;
        }

        // 按值接收，允许传入当前活动成员。所有载荷均可平凡析构，直接在原存储上构造新成员。
        template <CollisionShape Shape>
        constexpr void set_shape(CollisionShapePayload<Shape> payload) noexcept
        {
            std::construct_at(storage<Shape>(*this), payload);
            m_collisionShape = Shape;
        }

        // 类型不匹配时返回 nullptr；切换形状或重新赋值后须重新获取指针。
        template <CollisionShape Shape>
        [[nodiscard]] constexpr CollisionShapePayload<Shape>* get_if() & noexcept
        {
            return is<Shape>() ? storage<Shape>(*this) : nullptr;
        }

        template <CollisionShape Shape>
        [[nodiscard]] constexpr const CollisionShapePayload<Shape>* get_if() const & noexcept
        {
            return is<Shape>() ? storage<Shape>(*this) : nullptr;
        }

        template <CollisionShape Shape>
        const CollisionShapePayload<Shape>* get_if() const && = delete;

    private:
        CollisionShape m_collisionShape;

        union
        {
            SpherePayload           m_sphere;
            BoxPayload              m_box;
            CapsulePayload          m_capsule;
            ConvexHullPayload       m_convexHull;
            TriangleMeshPayload     m_triangleMesh;
            HeightfieldPayload      m_heightfield;
        };

        // 仅取得存储地址；构造前不能读取非活动成员。
        template <CollisionShape Shape, typename Self>
        static constexpr auto* storage(Self& self) noexcept
        {
            if constexpr (Shape == CollisionShape::Sphere)            return &self.m_sphere;
            else if constexpr (Shape == CollisionShape::Box)          return &self.m_box;
            else if constexpr (Shape == CollisionShape::Capsule)      return &self.m_capsule;
            else if constexpr (Shape == CollisionShape::ConvexHull)   return &self.m_convexHull;
            else if constexpr (Shape == CollisionShape::TriangleMesh) return &self.m_triangleMesh;
            else if constexpr (Shape == CollisionShape::Heightfield)  return &self.m_heightfield;
        }
    };

    static_assert(std::is_trivially_copyable_v<Collider>);
} // namespace ID::Physics::RigidBody