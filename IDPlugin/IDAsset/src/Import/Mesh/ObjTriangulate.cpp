#include "Import/Mesh/ObjTriangulate.hpp"

#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"

/**
 *  IDAsset 内部：OBJ 多边形面三角化实现。
 *
 *  判定与算法：
 *  1. 以 `p0` 为基点的三角形扇形叉积和求面法向（方向跟随输入绕序）；法向为零即零面积面；
 *  2. 逐角 `cross(cur - prev, next - cur) · N >= 0` 全部成立才判定为凸面，否则为凹面；
 *     “凸面扇形” 只走这一条已验证分支；
 *  3. 合并共线/重复角点（`cross == 0` 且不折返）；折返角点（反向共线）拒绝；
 *  4. 凹面要求平面（相对容差 `1e-5 × 包围直径`）、无自交/重合边，投影到 2D 后耳切；
 *     任何一步失败都显式返回错误，不产生部分三角化结果。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        struct Vec2
        {
            double x = 0.0;
            double y = 0.0;
        };

        struct Vec3
        {
            double x = 0.0;
            double y = 0.0;
            double z = 0.0;
        };

        Vec3 subtract(const Vec3& lhs, const Vec3& rhs) noexcept
        {
            return Vec3{ lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z };
        }

        Vec2 subtract(const Vec2& lhs, const Vec2& rhs) noexcept
        {
            return Vec2{ lhs.x - rhs.x, lhs.y - rhs.y };
        }

        Vec3 cross(const Vec3& lhs, const Vec3& rhs) noexcept
        {
            return Vec3{
                lhs.y * rhs.z - lhs.z * rhs.y,
                lhs.z * rhs.x - lhs.x * rhs.z,
                lhs.x * rhs.y - lhs.y * rhs.x,
            };
        }

        double cross2(const Vec2& lhs, const Vec2& rhs) noexcept
        {
            return lhs.x * rhs.y - lhs.y * rhs.x;
        }

        double dot(const Vec3& lhs, const Vec3& rhs) noexcept
        {
            return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z;
        }

        double length(const Vec3& value) noexcept
        {
            return std::sqrt(dot(value, value));
        }

        bool is_zero(const Vec3& value) noexcept
        {
            return value.x == 0.0 && value.y == 0.0 && value.z == 0.0;
        }

        struct CollinearDropResult
        {
            bool            is_folded   = false;
            std::uint32_t   dropped     = 0;
        };

        CollinearDropResult drop_collinear_3d(const std::vector<Vec3>& points, std::vector<std::uint32_t>& ring) noexcept
        {
            CollinearDropResult result{};
            bool changed = true;
            while (changed && ring.size() >= 3)
            {
                changed = false;
                const std::size_t count = ring.size();
                for (std::size_t i = 0; i < count; ++i)
                {
                    const Vec3& prev = points[ring[(i + count - 1) % count]];
                    const Vec3& cur = points[ring[i]];
                    const Vec3& next = points[ring[(i + 1) % count]];
                    const Vec3 a = subtract(cur, prev);
                    const Vec3 b = subtract(next, cur);
                    if (!is_zero(cross(a, b)))
                    {
                        continue;
                    }
                    if (dot(a, b) < 0.0)
                    {
                        result.is_folded = true;
                        return result;
                    }
                    ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                    ++result.dropped;
                    changed = true;
                    break;
                }
            }
            return result;
        }

        CollinearDropResult drop_collinear_2d(const std::vector<Vec2>& points, std::vector<std::uint32_t>& ring) noexcept
        {
            CollinearDropResult result{};
            bool changed = true;
            while (changed && ring.size() >= 3)
            {
                changed = false;
                const std::size_t count = ring.size();
                for (std::size_t i = 0; i < count; ++i)
                {
                    const Vec2& prev = points[ring[(i + count - 1) % count]];
                    const Vec2& cur = points[ring[i]];
                    const Vec2& next = points[ring[(i + 1) % count]];
                    const Vec2 a = subtract(cur, prev);
                    const Vec2 b = subtract(next, cur);
                    if (cross2(a, b) != 0.0)
                    {
                        continue;
                    }
                    if (a.x * b.x + a.y * b.y < 0.0)
                    {
                        result.is_folded = true;
                        return result;
                    }
                    ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                    ++result.dropped;
                    changed = true;
                    break;
                }
            }
            return result;
        }

        bool is_on_segment(const Vec2& a, const Vec2& b, const Vec2& p) noexcept
        {
            const double min_x = (a.x < b.x) ? a.x : b.x;
            const double max_x = (a.x < b.x) ? b.x : a.x;
            const double min_y = (a.y < b.y) ? a.y : b.y;
            const double max_y = (a.y < b.y) ? b.y : a.y;
            return p.x >= min_x && p.x <= max_x && p.y >= min_y && p.y <= max_y;
        }

        bool segments_intersect(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) noexcept
        {
            const double abc = cross2(subtract(b, a), subtract(c, a));
            const double abd = cross2(subtract(b, a), subtract(d, a));
            const double cda = cross2(subtract(d, c), subtract(a, c));
            const double cdb = cross2(subtract(d, c), subtract(b, c));

            if (((abc > 0.0 && abd < 0.0) || (abc < 0.0 && abd > 0.0))
                && ((cda > 0.0 && cdb < 0.0) || (cda < 0.0 && cdb > 0.0)))
            {
                return true;
            }
            if (abc == 0.0 && is_on_segment(a, b, c))
            {
                return true;
            }
            if (abd == 0.0 && is_on_segment(a, b, d))
            {
                return true;
            }
            if (cda == 0.0 && is_on_segment(c, d, a))
            {
                return true;
            }
            if (cdb == 0.0 && is_on_segment(c, d, b))
            {
                return true;
            }
            return false;
        }
    } // namespace

    Result<PolygonTriangulation> triangulate_polygon(std::span<const float> corners_xyz, std::uint32_t corner_count)
    {
        if (corner_count < 3 || corners_xyz.size() != static_cast<std::size_t>(corner_count) * 3)
        {
            set_error_text("三角化：面角点数必须 >= 3 且位置流长度为 角点数 × 3");
            return AssetError::InvalidData;
        }

        std::vector<Vec3> points(corner_count);
        for (std::uint32_t i = 0; i < corner_count; ++i)
        {
            const std::size_t base = static_cast<std::size_t>(i) * 3;
            points[i] = Vec3{
                static_cast<double>(corners_xyz[base + 0]),
                static_cast<double>(corners_xyz[base + 1]),
                static_cast<double>(corners_xyz[base + 2]),
            };
        }

        // 以 p0 为基点的扇形叉积和即多边形面积向量，方向跟随输入绕序
        Vec3 normal{ 0.0, 0.0, 0.0 };
        for (std::uint32_t i = 1; i + 1 < corner_count; ++i)
        {
            const Vec3 edge0 = subtract(points[i], points[0]);
            const Vec3 edge1 = subtract(points[i + 1], points[0]);
            const Vec3 part = cross(edge0, edge1);
            normal.x += part.x;
            normal.y += part.y;
            normal.z += part.z;
        }

        PolygonTriangulation result{};
        if (is_zero(normal))
        {
            result.is_degenerate = true;
            return result;
        }

        bool is_all_convex = true;
        for (std::uint32_t i = 0; i < corner_count; ++i)
        {
            const Vec3& prev = points[(i + corner_count - 1) % corner_count];
            const Vec3& cur = points[i];
            const Vec3& next = points[(i + 1) % corner_count];
            const Vec3 corner_cross = cross(subtract(cur, prev), subtract(next, cur));
            if (dot(corner_cross, normal) < 0.0)
            {
                is_all_convex = false;
                break;
            }
        }

        if (is_all_convex)
        {
            std::vector<std::uint32_t> ring(corner_count);
            for (std::uint32_t i = 0; i < corner_count; ++i)
            {
                ring[i] = i;
            }
            const CollinearDropResult dropped = drop_collinear_3d(points, ring);
            if (dropped.is_folded)
            {
                set_error_text("三角化：多边形含折返角点（反向共线）");
                return AssetError::InvalidData;
            }
            result.collinear_dropped = dropped.dropped;
            if (ring.size() < 3)
            {
                result.is_degenerate = true;
                return result;
            }
            result.is_concave = false;
            result.corner_indices.reserve((ring.size() - 2) * 3);
            for (std::size_t i = 1; i + 1 < ring.size(); ++i)
            {
                result.corner_indices.push_back(ring[0]);
                result.corner_indices.push_back(ring[i]);
                result.corner_indices.push_back(ring[i + 1]);
            }
            return result;
        }

        // 凹面：先检查平面度，再投影做耳切
        const double normal_length = length(normal);
        const Vec3 unit_normal{ normal.x / normal_length, normal.y / normal_length, normal.z / normal_length };
        double extent = 0.0;
        for (std::uint32_t i = 1; i < corner_count; ++i)
        {
            const double distance = length(subtract(points[i], points[0]));
            if (distance > extent)
            {
                extent = distance;
            }
        }
        const double tolerance = 1e-5 * extent;
        for (std::uint32_t i = 1; i < corner_count; ++i)
        {
            const double deviation = std::abs(dot(subtract(points[i], points[0]), unit_normal));
            if (deviation > tolerance)
            {
                set_error_text("三角化：凹多边形非平面，无法可靠三角化");
                return AssetError::UnsupportedOperation;
            }
        }

        const double abs_x = std::abs(normal.x);
        const double abs_y = std::abs(normal.y);
        const double abs_z = std::abs(normal.z);
        std::uint32_t drop_axis = 0;
        if (abs_y >= abs_x && abs_y >= abs_z)
        {
            drop_axis = 1;
        }
        else if (abs_z >= abs_x && abs_z >= abs_y)
        {
            drop_axis = 2;
        }
        const std::uint32_t first_axis = (drop_axis == 0) ? 1 : 0;
        const std::uint32_t second_axis = (drop_axis == 2) ? 1 : 2;

        std::vector<Vec2> projected(corner_count);
        for (std::uint32_t i = 0; i < corner_count; ++i)
        {
            const double coordinate[3] = { points[i].x, points[i].y, points[i].z };
            projected[i] = Vec2{ coordinate[first_axis], coordinate[second_axis] };
        }

        double signed_area = 0.0;
        for (std::uint32_t i = 0; i < corner_count; ++i)
        {
            const Vec2& current = projected[i];
            const Vec2& next = projected[(i + 1) % corner_count];
            signed_area += current.x * next.y - next.x * current.y;
        }
        if (signed_area == 0.0)
        {
            result.is_degenerate = true;
            return result;
        }
        if (signed_area < 0.0)
        {
            for (Vec2& point : projected)
            {
                point.y = -point.y;
            }
        }

        std::vector<std::uint32_t> ring(corner_count);
        for (std::uint32_t i = 0; i < corner_count; ++i)
        {
            ring[i] = i;
        }
        const CollinearDropResult dropped = drop_collinear_2d(projected, ring);
        if (dropped.is_folded)
        {
            set_error_text("三角化：多边形含折返角点（反向共线）");
            return AssetError::InvalidData;
        }
        result.collinear_dropped = dropped.dropped;
        if (ring.size() < 3)
        {
            result.is_degenerate = true;
            return result;
        }

        const std::size_t ring_count = ring.size();
        for (std::size_t i = 0; i < ring_count; ++i)
        {
            const Vec2& a = projected[ring[i]];
            const Vec2& b = projected[ring[(i + 1) % ring_count]];
            for (std::size_t j = i + 1; j < ring_count; ++j)
            {
                if (j == i + 1 || (j + 1) % ring_count == i)
                {
                    continue;       // 相邻边共享端点
                }
                const Vec2& c = projected[ring[j]];
                const Vec2& d = projected[ring[(j + 1) % ring_count]];
                if (segments_intersect(a, b, c, d))
                {
                    set_error_text("三角化：多边形自交或存在重合边");
                    return AssetError::InvalidData;
                }
            }
        }

        result.is_concave = true;
        result.corner_indices.reserve((ring.size() - 2) * 3);
        while (ring.size() > 3)
        {
            bool found = false;
            const std::size_t count = ring.size();
            for (std::size_t i = 0; i < count; ++i)
            {
                const std::uint32_t prev_index = ring[(i + count - 1) % count];
                const std::uint32_t cur_index = ring[i];
                const std::uint32_t next_index = ring[(i + 1) % count];
                const Vec2& a = projected[prev_index];
                const Vec2& b = projected[cur_index];
                const Vec2& c = projected[next_index];
                if (cross2(subtract(b, a), subtract(c, a)) <= 0.0)
                {
                    continue;
                }

                bool blocked = false;
                for (std::size_t j = 0; j < count; ++j)
                {
                    const std::uint32_t other_index = ring[j];
                    if (other_index == prev_index || other_index == cur_index || other_index == next_index)
                    {
                        continue;
                    }
                    const Vec2& p = projected[other_index];
                    const double c1 = cross2(subtract(b, a), subtract(p, a));
                    const double c2 = cross2(subtract(c, b), subtract(p, b));
                    const double c3 = cross2(subtract(a, c), subtract(p, c));
                    if (c1 >= 0.0 && c2 >= 0.0 && c3 >= 0.0)
                    {
                        blocked = true;
                        break;
                    }
                }
                if (blocked)
                {
                    continue;
                }

                result.corner_indices.push_back(prev_index);
                result.corner_indices.push_back(cur_index);
                result.corner_indices.push_back(next_index);
                ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                found = true;
                break;
            }
            if (!found)
            {
                set_error_text("三角化：凹多边形无法耳切（可能自交或退化）");
                return AssetError::InvalidData;
            }
        }

        const Vec2& last_a = projected[ring[0]];
        const Vec2& last_b = projected[ring[1]];
        const Vec2& last_c = projected[ring[2]];
        if (cross2(subtract(last_b, last_a), subtract(last_c, last_a)) <= 0.0)
        {
            set_error_text("三角化：剩余三角形退化，无法完成凹多边形耳切");
            return AssetError::InvalidData;
        }
        result.corner_indices.push_back(ring[0]);
        result.corner_indices.push_back(ring[1]);
        result.corner_indices.push_back(ring[2]);
        return result;
    }
} // namespace ID::Asset::Detail
