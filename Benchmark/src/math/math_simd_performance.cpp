// `math.simd` 域性能基线（只在未定义 ID_MATH_NO_SIMD 的默认构建里产生实现）
#if !defined(ID_MATH_NO_SIMD)

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "IDMath.hpp"
#include "benchmark_support.hpp"
#include "math_domain.hpp"
#include "math_performance_common.hpp"

/**
 *  `math.simd` 域性能基线。
 *
 *  被测对象：默认 Release 构建（`ID_MATH_NO_SIMD` 未定义）下 `IDMath` 的编译期 SIMD 路径。
 *  覆盖 `docs/idmath-gap-and-performance-report.md` 第 5 节的热点：4x4 / 4x4d 矩阵乘与求逆、
 *  3x3 乘、Vec4 / Vec3 点积 / 叉积 / 单位化、四元数乘 / 旋转 / slerp、标架 to_parent / to_local、
 *  点与法线变换（含预计算法线矩阵的批量用法）、AABB / OBB 查询链、Polygon 查询、Triangle 最近点、
 *  相交 SAT 与 slab、Proximity 代表对、Frustum 查询。
 *
 *  同轮对照（`basis = os-baseline`）是本域文件内的朴素对照实现（与被测操作同精度模式，独立函数，不调用 IDMath
 *  的对应入口，也不与 `math.scalar` 域共享）；没有同轮对照的操作 `basis` 留空 → `ungraded`。
 *  不宣称 SIMD 一定更快：结论只看本报告的实测比值。
 *
 *  防优化：每项操作从固定大小的输入数组按 `index & 31` 轮换取输入（32 份固定参数构造的变体），
 *  并累加进 per-metric checksum，循环外经 `KeepAlive` 写跨 TU sink —— 输入随迭代变化，
 *  循环不变量提升无法把单次计算提到循环外（只做不变输入时多任务读数会退化为 0 ns）。
 */

namespace
{
    using namespace ID::Math;
    using namespace ID::Bench;
    namespace G2 = ID::Math::Geometry2D;
    namespace G3 = ID::Math::Geometry3D;
    using Pos2 = G2::Position;
    using Pos3 = G3::Position;
    using Seg3 = G3::Segment<G3::SegmentDataStructure::TwoPoints>;
    using Obb3Axes = G3::OBB<G3::OBBDataStructure::CenterAndAxes>;
    using Tri3 = G3::Triangle<G3::TriangleDataStructure::ThreePoints>;
    using Ray3 = G3::Ray;
    using Coordinate = G3::Coordinate;
    using MathPerf::Measurement;
    using MathPerf::MeasurePerOp;
    using MathPerf::RecordWithBaseline;

    constexpr std::size_t  kVariantCount = 32;
    constexpr std::uint32_t kVariantMask = kVariantCount - 1;

    // 不稳定侧说明：把超 20% 噪声带的是哪一侧（被测 / 同轮朴素对照）与具体百分比显式写进 note
    std::string UnstableSideNote(const Measurement& measurement, const Measurement& baseline) noexcept
    {
        std::string text;
        if (measurement.is_unstable)
        {
            text += "；不稳定侧=被测（5 轮极差 " + FormatDouble(measurement.spread * 100.0, 1) + "%）";
        }
        if (baseline.is_unstable)
        {
            text += "；不稳定侧=同轮朴素对照（5 轮极差 " + FormatDouble(baseline.spread * 100.0, 1) + "%）";
        }
        return text;
    }


    // ==================== 同轮对照：朴素对照实现（float 指标用 float、double 指标用 double；不调用 IDMath 的对应入口） ====================
    float base_dot3(const float* a, const float* b) noexcept
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    void base_cross3(const float* a, const float* b, float* out) noexcept
    {
        out[0] = a[1] * b[2] - a[2] * b[1];
        out[1] = a[2] * b[0] - a[0] * b[2];
        out[2] = a[0] * b[1] - a[1] * b[0];
    }

    float base_dot4(const float* a, const float* b) noexcept
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    }

    void base_normalize3(const float* in, float* out) noexcept
    {
        const float length = std::sqrt(in[0] * in[0] + in[1] * in[1] + in[2] * in[2]);
        out[0] = in[0] / length;
        out[1] = in[1] / length;
        out[2] = in[2] / length;
    }

    void base_mat4_mul(const float* a, const float* b, float* out) noexcept
    {
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t col = 0; col < 4; ++col)
            {
                float sum = 0.0f;
                for (std::size_t k = 0; k < 4; ++k)
                {
                    sum += a[row * 4 + k] * b[k * 4 + col];
                }
                out[row * 4 + col] = sum;
            }
        }
    }

    void base_mat4d_mul(const double* a, const double* b, double* out) noexcept
    {
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t col = 0; col < 4; ++col)
            {
                double sum = 0.0;
                for (std::size_t k = 0; k < 4; ++k)
                {
                    sum += a[row * 4 + k] * b[k * 4 + col];
                }
                out[row * 4 + col] = sum;
            }
        }
    }

    void base_mat3_mul(const float* a, const float* b, float* out) noexcept
    {
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                float sum = 0.0f;
                for (std::size_t k = 0; k < 3; ++k)
                {
                    sum += a[row * 3 + k] * b[k * 3 + col];
                }
                out[row * 3 + col] = sum;
            }
        }
    }

    // 仿射 4x4 求逆的朴素实现：左上 3x3 用列叉积求逆，平移列换成 −A⁻¹·t
    void base_mat4_invert_affine(const float* m, float* out) noexcept
    {
        const float c0[3] = { m[0], m[4], m[8] };
        const float c1[3] = { m[1], m[5], m[9] };
        const float c2[3] = { m[2], m[6], m[10] };
        const float c1xc2[3] = { c1[1] * c2[2] - c1[2] * c2[1], c1[2] * c2[0] - c1[0] * c2[2],
                                 c1[0] * c2[1] - c1[1] * c2[0] };
        const float c2xc0[3] = { c2[1] * c0[2] - c2[2] * c0[1], c2[2] * c0[0] - c2[0] * c0[2],
                                 c2[0] * c0[1] - c2[1] * c0[0] };
        const float c0xc1[3] = { c0[1] * c1[2] - c0[2] * c1[1], c0[2] * c1[0] - c0[0] * c1[2],
                                 c0[0] * c1[1] - c0[1] * c1[0] };
        const float determinant = c0[0] * c1xc2[0] + c0[1] * c1xc2[1] + c0[2] * c1xc2[2];
        const float inverse = 1.0f / determinant;
        out[0] = c1xc2[0] * inverse; out[1] = c1xc2[1] * inverse; out[2] = c1xc2[2] * inverse;
        out[4] = c2xc0[0] * inverse; out[5] = c2xc0[1] * inverse; out[6] = c2xc0[2] * inverse;
        out[8] = c0xc1[0] * inverse; out[9] = c0xc1[1] * inverse; out[10] = c0xc1[2] * inverse;
        const float tx = m[3], ty = m[7], tz = m[11];
        out[3] = -(out[0] * tx + out[1] * ty + out[2] * tz);
        out[7] = -(out[4] * tx + out[5] * ty + out[6] * tz);
        out[11] = -(out[8] * tx + out[9] * ty + out[10] * tz);
        out[12] = 0.0f; out[13] = 0.0f; out[14] = 0.0f; out[15] = 1.0f;
    }

    void base_quat_mul(const float* a, const float* b, float* out) noexcept
    {
        const float ax = a[0], ay = a[1], az = a[2], aw = a[3];
        const float bx = b[0], by = b[1], bz = b[2], bw = b[3];
        out[0] = aw * bx + ax * bw + ay * bz - az * by;
        out[1] = aw * by - ax * bz + ay * bw + az * bx;
        out[2] = aw * bz + ax * by - ay * bx + az * bw;
        out[3] = aw * bw - ax * bx - ay * by - az * bz;
    }

    void base_quat_rotate(const float* q, const float* v, float* out) noexcept
    {
        const float u[3] = { q[0], q[1], q[2] };
        const float w = q[3];
        const float t[3] = { 2.0f * (u[1] * v[2] - u[2] * v[1]), 2.0f * (u[2] * v[0] - u[0] * v[2]),
                             2.0f * (u[0] * v[1] - u[1] * v[0]) };
        out[0] = v[0] + w * t[0] + (u[1] * t[2] - u[2] * t[1]);
        out[1] = v[1] + w * t[1] + (u[2] * t[0] - u[0] * t[2]);
        out[2] = v[2] + w * t[2] + (u[0] * t[1] - u[1] * t[0]);
    }

    void base_slerp(const float* a, const float* b, float t, float* out) noexcept
    {
        float bx = b[0], by = b[1], bz = b[2], bw = b[3];
        float cosine = a[0] * bx + a[1] * by + a[2] * bz + a[3] * bw;
        if (cosine < 0.0f)
        {
            cosine = -cosine;
            bx = -bx; by = -by; bz = -bz; bw = -bw;
        }
        if (cosine > 0.9999f)
        {
            float rx = a[0] + (bx - a[0]) * t, ry = a[1] + (by - a[1]) * t;
            float rz = a[2] + (bz - a[2]) * t, rw = a[3] + (bw - a[3]) * t;
            const float length = std::sqrt(rx * rx + ry * ry + rz * rz + rw * rw);
            out[0] = rx / length; out[1] = ry / length; out[2] = rz / length; out[3] = rw / length;
            return;
        }
        const float angle = std::acos(cosine);
        const float sine = std::sin(angle);
        const float wa = std::sin((1.0f - t) * angle) / sine;
        const float wb = std::sin(t * angle) / sine;
        out[0] = wa * a[0] + wb * bx;
        out[1] = wa * a[1] + wb * by;
        out[2] = wa * a[2] + wb * bz;
        out[3] = wa * a[3] + wb * bw;
    }

    void base_transform_point(const float* m, const float* p, float* out) noexcept
    {
        const float w = m[12] * p[0] + m[13] * p[1] + m[14] * p[2] + m[15];
        out[0] = (m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3]) / w;
        out[1] = (m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7]) / w;
        out[2] = (m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]) / w;
    }

    bool base_aabb_contains(const float* box_min, const float* box_max, const float* p, float tolerance) noexcept
    {
        float distance_squared = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
        {
            float gap = 0.0f;
            if (p[axis] < box_min[axis])
            {
                gap = box_min[axis] - p[axis];
            }
            else if (p[axis] > box_max[axis])
            {
                gap = p[axis] - box_max[axis];
            }
            distance_squared += gap * gap;
        }
        return distance_squared <= tolerance * tolerance;
    }

    bool base_obb_contains(const Obb3Axes& obb, const Pos3& point, float tolerance) noexcept
    {
        const float delta[3] = { point.x() - obb.center.x(), point.y() - obb.center.y(), point.z() - obb.center.z() };
        const float axes[3][3] = { { obb.axis_x.x(), obb.axis_x.y(), obb.axis_x.z() },
                                   { obb.axis_y.x(), obb.axis_y.y(), obb.axis_y.z() },
                                   { obb.axis_z.x(), obb.axis_z.y(), obb.axis_z.z() } };
        const float extent[3] = { obb.half_extent.x(), obb.half_extent.y(), obb.half_extent.z() };
        float       distance_squared = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
        {
            const float local = base_dot3(axes[axis], delta);
            float       gap = std::fabs(local) - extent[axis];
            gap = gap > 0.0f ? gap : 0.0f;
            distance_squared += gap * gap;
        }
        return distance_squared <= tolerance * tolerance;
    }

    bool base_polygon_contains(const Pos2* vertices, std::size_t count, const Pos2& point) noexcept
    {
        bool inside = false;
        for (std::size_t index = 0; index < count; ++index)
        {
            const Pos2& a = vertices[index];
            const Pos2& b = vertices[(index + 1) % count];
            if ((a.y() > point.y()) != (b.y() > point.y()))
            {
                const float crossing_x = a.x() + (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y());
                if (point.x() < crossing_x)
                {
                    inside = !inside;
                }
            }
        }
        return inside;
    }

    bool base_ray_aabb_slab(const Ray3& ray, const float* box_min, const float* box_max, float& t_near, float& t_far) noexcept
    {
        float near_t = 0.0f;
        float far_t = 1.0e30f;
        const float origin[3] = { ray.origin.x(), ray.origin.y(), ray.origin.z() };
        const float direction[3] = { ray.direction.x(), ray.direction.y(), ray.direction.z() };
        for (int axis = 0; axis < 3; ++axis)
        {
            if (direction[axis] == 0.0f)
            {
                if (origin[axis] < box_min[axis] || origin[axis] > box_max[axis])
                {
                    return false;
                }
                continue;
            }
            const float inverse = 1.0f / direction[axis];
            float       t0 = (box_min[axis] - origin[axis]) * inverse;
            float       t1 = (box_max[axis] - origin[axis]) * inverse;
            if (t0 > t1)
            {
                const float swap = t0;
                t0 = t1;
                t1 = swap;
            }
            near_t = t0 > near_t ? t0 : near_t;
            far_t = t1 < far_t ? t1 : far_t;
        }
        if (near_t > far_t)
        {
            return false;
        }
        t_near = near_t;
        t_far = far_t;
        return true;
    }

    // ---- 同轮朴素对照：9 项操作按接口语义写出的直接参考实现（只做标量算术，不调用 IDMath 入口） ----

    float base_dot2(const float* a, const float* b) noexcept
    {
        return a[0] * b[0] + a[1] * b[1];
    }

    float base_distance_sq2(const float* a, const float* b) noexcept
    {
        const float dx = a[0] - b[0];
        const float dy = a[1] - b[1];
        return dx * dx + dy * dy;
    }

    float base_distance_sq3(const float* a, const float* b) noexcept
    {
        const float dx = a[0] - b[0];
        const float dy = a[1] - b[1];
        const float dz = a[2] - b[2];
        return dx * dx + dy * dy + dz * dz;
    }

    // 3x3 线性部分余子式求逆后转置（法线矩阵）；奇异阈值按行列式与行尺度乘积的相对比较
    bool base_normal_matrix_build(const float* matrix, float* out) noexcept
    {
        const float a00 = matrix[0], a01 = matrix[1], a02 = matrix[2];
        const float a10 = matrix[4], a11 = matrix[5], a12 = matrix[6];
        const float a20 = matrix[8], a21 = matrix[9], a22 = matrix[10];
        const float c00 = a11 * a22 - a12 * a21;
        const float c01 = a12 * a20 - a10 * a22;
        const float c02 = a10 * a21 - a11 * a20;
        const float c10 = a02 * a21 - a01 * a22;
        const float c11 = a00 * a22 - a02 * a20;
        const float c12 = a01 * a20 - a00 * a21;
        const float c20 = a01 * a12 - a02 * a11;
        const float c21 = a02 * a10 - a00 * a12;
        const float c22 = a00 * a11 - a01 * a10;
        const float determinant = a00 * c00 + a01 * c01 + a02 * c02;
        const float scale = std::fmax(std::fmax(std::fabs(a00), std::fabs(a01)), std::fabs(a02))
                          * std::fmax(std::fmax(std::fabs(a10), std::fabs(a11)), std::fabs(a12))
                          * std::fmax(std::fmax(std::fabs(a20), std::fabs(a21)), std::fabs(a22));
        if (!(std::fabs(determinant) > 1.0e-5f * scale))
        {
            return false;
        }
        const float inverse = 1.0f / determinant;
        out[0] = c00 * inverse;
        out[1] = c01 * inverse;
        out[2] = c02 * inverse;
        out[3] = c10 * inverse;
        out[4] = c11 * inverse;
        out[5] = c12 * inverse;
        out[6] = c20 * inverse;
        out[7] = c21 * inverse;
        out[8] = c22 * inverse;
        return true;
    }

    void base_transform_normal3(const float* normal_matrix, const float* normal, float* out) noexcept
    {
        for (std::size_t row = 0; row < 3; ++row)
        {
            out[row] = normal_matrix[row * 3 + 0] * normal[0]
                     + normal_matrix[row * 3 + 1] * normal[1]
                     + normal_matrix[row * 3 + 2] * normal[2];
        }
    }

    void base_closest_point_segment3(const float* start, const float* end, const float* point, float* out) noexcept
    {
        const float direction[3] = { end[0] - start[0], end[1] - start[1], end[2] - start[2] };
        const float length_sq = base_dot3(direction, direction);
        float       parameter = 0.0f;
        if (length_sq > 0.0f)
        {
            const float to_point[3] = { point[0] - start[0], point[1] - start[1], point[2] - start[2] };
            parameter = base_dot3(to_point, direction) / length_sq;
            if (parameter < 0.0f)
            {
                parameter = 0.0f;
            }
            if (parameter > 1.0f)
            {
                parameter = 1.0f;
            }
        }
        out[0] = start[0] + direction[0] * parameter;
        out[1] = start[1] + direction[1] * parameter;
        out[2] = start[2] + direction[2] * parameter;
    }

    // 三角形最近点：先投影到三角形平面并判重心坐标；投影不在三角形内时枚举三个顶点与三条边上的最近点
    void base_triangle_closest_point(const float* a, const float* b, const float* c, const float* point, float* out) noexcept
    {
        const float edge_ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float edge_ac[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        float       normal[3] = {};
        base_cross3(edge_ab, edge_ac, normal);
        const float normal_sq = base_dot3(normal, normal);
        if (!(normal_sq > 0.0f))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            out[0] = nan_value;
            out[1] = nan_value;
            out[2] = nan_value;
            return;
        }
        const float a_to_point[3] = { point[0] - a[0], point[1] - a[1], point[2] - a[2] };
        const float height = base_dot3(normal, a_to_point) / normal_sq;
        const float foot[3] = { point[0] - normal[0] * height, point[1] - normal[1] * height,
                                point[2] - normal[2] * height };

        const float a_to_foot[3] = { foot[0] - a[0], foot[1] - a[1], foot[2] - a[2] };
        const float dot00 = base_dot3(edge_ab, edge_ab);
        const float dot01 = base_dot3(edge_ab, edge_ac);
        const float dot02 = base_dot3(edge_ab, a_to_foot);
        const float dot11 = base_dot3(edge_ac, edge_ac);
        const float dot12 = base_dot3(edge_ac, a_to_foot);
        const float denominator = dot00 * dot11 - dot01 * dot01;
        if (denominator != 0.0f)
        {
            const float inverse = 1.0f / denominator;
            const float u = (dot11 * dot02 - dot01 * dot12) * inverse;
            const float v = (dot00 * dot12 - dot01 * dot02) * inverse;
            if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f)
            {
                out[0] = foot[0];
                out[1] = foot[1];
                out[2] = foot[2];
                return;
            }
        }

        const float* const vertices[3] = { a, b, c };
        float best[3] = { a[0], a[1], a[2] };
        float best_sq = base_distance_sq3(best, point);
        float candidate[3] = {};
        for (std::size_t index = 0; index < 3; ++index)
        {
            const float* const vertex = vertices[index];
            const float vertex_sq = base_distance_sq3(vertex, point);
            if (vertex_sq < best_sq)
            {
                best_sq = vertex_sq;
                best[0] = vertex[0];
                best[1] = vertex[1];
                best[2] = vertex[2];
            }
            base_closest_point_segment3(vertex, vertices[(index + 1) % 3], point, candidate);
            const float edge_sq = base_distance_sq3(candidate, point);
            if (edge_sq < best_sq)
            {
                best_sq = edge_sq;
                best[0] = candidate[0];
                best[1] = candidate[1];
                best[2] = candidate[2];
            }
        }
        out[0] = best[0];
        out[1] = best[1];
        out[2] = best[2];
    }

    // OBB × OBB 15 轴 SAT：显式构造 6 根面轴与 9 根叉积轴，投影到归一化轴后按间隔判定
    bool base_obb_sat(const Obb3Axes& obb_a, const Obb3Axes& obb_b) noexcept
    {
        const float axes_a[3][3] = { { obb_a.axis_x.x(), obb_a.axis_x.y(), obb_a.axis_x.z() },
                                     { obb_a.axis_y.x(), obb_a.axis_y.y(), obb_a.axis_y.z() },
                                     { obb_a.axis_z.x(), obb_a.axis_z.y(), obb_a.axis_z.z() } };
        const float axes_b[3][3] = { { obb_b.axis_x.x(), obb_b.axis_x.y(), obb_b.axis_x.z() },
                                     { obb_b.axis_y.x(), obb_b.axis_y.y(), obb_b.axis_y.z() },
                                     { obb_b.axis_z.x(), obb_b.axis_z.y(), obb_b.axis_z.z() } };
        const float extent_a[3] = { obb_a.half_extent.x(), obb_a.half_extent.y(), obb_a.half_extent.z() };
        const float extent_b[3] = { obb_b.half_extent.x(), obb_b.half_extent.y(), obb_b.half_extent.z() };
        const float offset[3] = { obb_b.center.x() - obb_a.center.x(), obb_b.center.y() - obb_a.center.y(),
                                  obb_b.center.z() - obb_a.center.z() };

        float scale = 1.0f;
        for (std::size_t index = 0; index < 3; ++index)
        {
            scale = std::fmax(scale, std::fabs(axes_a[index][0]));
            scale = std::fmax(scale, std::fabs(axes_a[index][1]));
            scale = std::fmax(scale, std::fabs(axes_a[index][2]));
            scale = std::fmax(scale, std::fabs(axes_b[index][0]));
            scale = std::fmax(scale, std::fabs(axes_b[index][1]));
            scale = std::fmax(scale, std::fabs(axes_b[index][2]));
            scale = std::fmax(scale, std::fabs(extent_a[index]));
            scale = std::fmax(scale, std::fabs(extent_b[index]));
            scale = std::fmax(scale, std::fabs(offset[index]));
        }
        scale = std::fmax(scale, std::fabs(obb_a.center.x()));
        scale = std::fmax(scale, std::fabs(obb_a.center.y()));
        scale = std::fmax(scale, std::fabs(obb_a.center.z()));
        scale = std::fmax(scale, std::fabs(obb_b.center.x()));
        scale = std::fmax(scale, std::fabs(obb_b.center.y()));
        scale = std::fmax(scale, std::fabs(obb_b.center.z()));
        const float tolerance = 1.0e-5f * scale;

        float      axes[15][3] = {};
        std::size_t axis_count = 0;
        for (std::size_t index = 0; index < 3; ++index)
        {
            axes[axis_count][0] = axes_a[index][0];
            axes[axis_count][1] = axes_a[index][1];
            axes[axis_count][2] = axes_a[index][2];
            ++axis_count;
        }
        for (std::size_t index = 0; index < 3; ++index)
        {
            axes[axis_count][0] = axes_b[index][0];
            axes[axis_count][1] = axes_b[index][1];
            axes[axis_count][2] = axes_b[index][2];
            ++axis_count;
        }
        for (std::size_t index_a = 0; index_a < 3; ++index_a)
        {
            for (std::size_t index_b = 0; index_b < 3; ++index_b)
            {
                base_cross3(axes_a[index_a], axes_b[index_b], axes[axis_count]);
                ++axis_count;
            }
        }
        for (std::size_t index = 0; index < axis_count; ++index)
        {
            const float length_sq = base_dot3(axes[index], axes[index]);
            if (!(length_sq > 1.0e-12f))
            {
                continue;
            }
            const float length = std::sqrt(length_sq);
            const float unit[3] = { axes[index][0] / length, axes[index][1] / length, axes[index][2] / length };
            const float center_gap = std::fabs(base_dot3(unit, offset));
            float       radius_a = 0.0f;
            float       radius_b = 0.0f;
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                radius_a += std::fabs(base_dot3(unit, axes_a[axis])) * extent_a[axis];
                radius_b += std::fabs(base_dot3(unit, axes_b[axis])) * extent_b[axis];
            }
            if (center_gap > radius_a + radius_b + tolerance)
            {
                return false;
            }
        }
        return true;
    }

    // 线段 × 三角形：平面穿越求参数 t（夹到 [0, 1]），再按重心坐标判交点是否落在三角形内
    bool base_segment_triangle_intersect(const float* start, const float* end,
                                         const float* a, const float* b, const float* c) noexcept
    {
        const float direction[3] = { end[0] - start[0], end[1] - start[1], end[2] - start[2] };
        const float edge_ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float edge_ac[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        float       normal[3] = {};
        base_cross3(edge_ab, edge_ac, normal);
        const float normal_length_sq = base_dot3(normal, normal);
        const float direction_length_sq = base_dot3(direction, direction);
        if (!(normal_length_sq > 1.0e-12f) || !(direction_length_sq > 1.0e-12f))
        {
            return false;
        }
        const float denominator = base_dot3(normal, direction);
        const float parallel_limit = 1.0e-5f * std::sqrt(normal_length_sq) * std::sqrt(direction_length_sq);
        if (!(std::fabs(denominator) > parallel_limit))
        {
            return false;
        }
        const float a_to_start[3] = { a[0] - start[0], a[1] - start[1], a[2] - start[2] };
        float       parameter = base_dot3(normal, a_to_start) / denominator;
        if (parameter < -1.0e-6f || parameter > 1.0f + 1.0e-6f)
        {
            return false;
        }
        if (parameter < 0.0f)
        {
            parameter = 0.0f;
        }
        if (parameter > 1.0f)
        {
            parameter = 1.0f;
        }
        const float hit[3] = { start[0] + direction[0] * parameter, start[1] + direction[1] * parameter,
                               start[2] + direction[2] * parameter };
        const float rel[3] = { hit[0] - a[0], hit[1] - a[1], hit[2] - a[2] };
        const float dot00 = base_dot3(edge_ab, edge_ab);
        const float dot01 = base_dot3(edge_ab, edge_ac);
        const float dot02 = base_dot3(edge_ab, rel);
        const float dot11 = base_dot3(edge_ac, edge_ac);
        const float dot12 = base_dot3(edge_ac, rel);
        const float gram = dot00 * dot11 - dot01 * dot01;
        if (!(gram > 0.0f))
        {
            return false;
        }
        const float inverse = 1.0f / gram;
        const float u = (dot11 * dot02 - dot01 * dot12) * inverse;
        const float v = (dot00 * dot12 - dot01 * dot02) * inverse;
        return u >= -1.0e-6f && v >= -1.0e-6f && u + v <= 1.0f + 2.0e-6f;
    }

    struct BaseClosestResult
    {
        float distance_squared = 0.0f;
        float parameter_a      = 0.0f;
    };

    // 线段 × 线段（3D）最近点：闭式夹取解（denom 退化时退到端点投影）
    BaseClosestResult base_segment_segment_closest3(const float* start_a, const float* end_a,
                                                    const float* start_b, const float* end_b) noexcept
    {
        const float d1[3] = { end_a[0] - start_a[0], end_a[1] - start_a[1], end_a[2] - start_a[2] };
        const float d2[3] = { end_b[0] - start_b[0], end_b[1] - start_b[1], end_b[2] - start_b[2] };
        const float r[3] = { start_a[0] - start_b[0], start_a[1] - start_b[1], start_a[2] - start_b[2] };
        const float a = base_dot3(d1, d1);
        const float e = base_dot3(d2, d2);
        const float f = base_dot3(d2, r);
        float       s = 0.0f;
        float       t = 0.0f;
        if (!(a > 1.0e-12f) && !(e > 1.0e-12f))
        {
            s = 0.0f;
            t = 0.0f;
        }
        else if (!(a > 1.0e-12f))
        {
            s = 0.0f;
            t = f / e;
            if (t < 0.0f)
            {
                t = 0.0f;
            }
            if (t > 1.0f)
            {
                t = 1.0f;
            }
        }
        else
        {
            const float c = base_dot3(d1, r);
            if (!(e > 1.0e-12f))
            {
                t = 0.0f;
                s = -c / a;
                if (s < 0.0f)
                {
                    s = 0.0f;
                }
                if (s > 1.0f)
                {
                    s = 1.0f;
                }
            }
            else
            {
                const float b = base_dot3(d1, d2);
                const float denominator = a * e - b * b;
                s = 0.0f;
                if (denominator != 0.0f)
                {
                    s = (b * f - c * e) / denominator;
                    if (s < 0.0f)
                    {
                        s = 0.0f;
                    }
                    if (s > 1.0f)
                    {
                        s = 1.0f;
                    }
                }
                t = (b * s + f) / e;
                if (t < 0.0f)
                {
                    t = 0.0f;
                    s = -c / a;
                    if (s < 0.0f)
                    {
                        s = 0.0f;
                    }
                    if (s > 1.0f)
                    {
                        s = 1.0f;
                    }
                }
                else if (t > 1.0f)
                {
                    t = 1.0f;
                    s = (b - c) / a;
                    if (s < 0.0f)
                    {
                        s = 0.0f;
                    }
                    if (s > 1.0f)
                    {
                        s = 1.0f;
                    }
                }
            }
        }
        const float point_a[3] = { start_a[0] + d1[0] * s, start_a[1] + d1[1] * s, start_a[2] + d1[2] * s };
        const float point_b[3] = { start_b[0] + d2[0] * t, start_b[1] + d2[1] * t, start_b[2] + d2[2] * t };
        BaseClosestResult result{};
        result.distance_squared = base_distance_sq3(point_a, point_b);
        result.parameter_a = s;
        return result;
    }

    // 线段 × 线段（2D）最近点：同一闭式夹取解
    BaseClosestResult base_segment_segment_closest2(const float* start_a, const float* end_a,
                                                    const float* start_b, const float* end_b) noexcept
    {
        const float d1[2] = { end_a[0] - start_a[0], end_a[1] - start_a[1] };
        const float d2[2] = { end_b[0] - start_b[0], end_b[1] - start_b[1] };
        const float r[2] = { start_a[0] - start_b[0], start_a[1] - start_b[1] };
        const float a = base_dot2(d1, d1);
        const float e = base_dot2(d2, d2);
        const float f = base_dot2(d2, r);
        float       s = 0.0f;
        float       t = 0.0f;
        if (!(a > 1.0e-12f) && !(e > 1.0e-12f))
        {
            s = 0.0f;
            t = 0.0f;
        }
        else if (!(a > 1.0e-12f))
        {
            s = 0.0f;
            t = f / e;
            if (t < 0.0f)
            {
                t = 0.0f;
            }
            if (t > 1.0f)
            {
                t = 1.0f;
            }
        }
        else
        {
            const float c = base_dot2(d1, r);
            if (!(e > 1.0e-12f))
            {
                t = 0.0f;
                s = -c / a;
                if (s < 0.0f)
                {
                    s = 0.0f;
                }
                if (s > 1.0f)
                {
                    s = 1.0f;
                }
            }
            else
            {
                const float b = base_dot2(d1, d2);
                const float denominator = a * e - b * b;
                s = 0.0f;
                if (denominator != 0.0f)
                {
                    s = (b * f - c * e) / denominator;
                    if (s < 0.0f)
                    {
                        s = 0.0f;
                    }
                    if (s > 1.0f)
                    {
                        s = 1.0f;
                    }
                }
                t = (b * s + f) / e;
                if (t < 0.0f)
                {
                    t = 0.0f;
                    s = -c / a;
                    if (s < 0.0f)
                    {
                        s = 0.0f;
                    }
                    if (s > 1.0f)
                    {
                        s = 1.0f;
                    }
                }
                else if (t > 1.0f)
                {
                    t = 1.0f;
                    s = (b - c) / a;
                    if (s < 0.0f)
                    {
                        s = 0.0f;
                    }
                    if (s > 1.0f)
                    {
                        s = 1.0f;
                    }
                }
            }
        }
        const float point_a[2] = { start_a[0] + d1[0] * s, start_a[1] + d1[1] * s };
        const float point_b[2] = { start_b[0] + d2[0] * t, start_b[1] + d2[1] * t };
        BaseClosestResult result{};
        result.distance_squared = base_distance_sq2(point_a, point_b);
        result.parameter_a = s;
        return result;
    }

    // 线段 × AABB（3D）最近点：起点在盒内直接返回；否则枚举 12 条棱与线段的最近点对取最小者
    BaseClosestResult base_segment_aabb_closest(const float* start, const float* end,
                                                const float* box_min, const float* box_max) noexcept
    {
        const bool start_inside = start[0] >= box_min[0] && start[0] <= box_max[0]
                               && start[1] >= box_min[1] && start[1] <= box_max[1]
                               && start[2] >= box_min[2] && start[2] <= box_max[2];
        if (start_inside)
        {
            return BaseClosestResult{ 0.0f, 0.0f };
        }
        float corners[8][3] = {};
        for (std::size_t mask = 0; mask < 8; ++mask)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                corners[mask][axis] = (mask & (std::size_t(1) << axis)) != 0 ? box_max[axis] : box_min[axis];
            }
        }
        BaseClosestResult best{};
        best.distance_squared = std::numeric_limits<float>::infinity();
        for (std::size_t mask = 0; mask < 8; ++mask)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                if ((mask & (std::size_t(1) << axis)) != 0)
                {
                    continue;
                }
                const std::size_t other = mask | (std::size_t(1) << axis);
                const BaseClosestResult candidate =
                    base_segment_segment_closest3(start, end, corners[mask], corners[other]);
                if (candidate.distance_squared < best.distance_squared)
                {
                    best = candidate;
                }
            }
        }
        return best;
    }

    constexpr std::size_t kBaseFrustumPlaneCount = 6;

    void base_frustum_extract(const G3::Frustum& frustum, float* normals, float* points) noexcept
    {
        const G3::Plane<G3::PlaneDataStructure::PointAndNormal>* const planes[kBaseFrustumPlaneCount] = {
            &frustum.left, &frustum.right, &frustum.bottom, &frustum.top, &frustum.near_plane, &frustum.far_plane
        };
        for (std::size_t index = 0; index < kBaseFrustumPlaneCount; ++index)
        {
            normals[index * 3 + 0] = planes[index]->normal.x();
            normals[index * 3 + 1] = planes[index]->normal.y();
            normals[index * 3 + 2] = planes[index]->normal.z();
            points[index * 3 + 0] = planes[index]->point.x();
            points[index * 3 + 1] = planes[index]->point.y();
            points[index * 3 + 2] = planes[index]->point.z();
        }
    }

    // 六平面提取 + 有限性/尺度容差/法向长度/平面常数；退化或非有限返回 false
    bool base_frustum_setup(const G3::Frustum& frustum, const float* point, float* normals, float* points,
                            float* lengths, float* plane_constants, float& tolerance) noexcept
    {
        base_frustum_extract(frustum, normals, points);
        float scale = 1.0f;
        for (std::size_t index = 0; index < kBaseFrustumPlaneCount; ++index)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const float normal = normals[index * 3 + axis];
                const float origin = points[index * 3 + axis];
                const float value = point[axis];
                if (!std::isfinite(normal) || !std::isfinite(origin) || !std::isfinite(value))
                {
                    return false;
                }
                scale = std::fmax(scale, std::fabs(normal));
                scale = std::fmax(scale, std::fabs(origin));
                scale = std::fmax(scale, std::fabs(value));
            }
        }
        tolerance = 1.0e-5f * scale;
        for (std::size_t index = 0; index < kBaseFrustumPlaneCount; ++index)
        {
            const float* const normal = normals + index * 3;
            const float* const origin = points + index * 3;
            lengths[index] = std::sqrt(base_dot3(normal, normal));
            if (!(lengths[index] > 1.0e-6f))
            {
                return false;
            }
            plane_constants[index] = base_dot3(normal, origin);
        }
        return true;
    }

    bool base_frustum_point_feasible(const float* normals, const float* lengths, const float* plane_constants,
                                     const float* point, float tolerance) noexcept
    {
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2]))
        {
            return false;
        }
        for (std::size_t index = 0; index < kBaseFrustumPlaneCount; ++index)
        {
            if (!(base_dot3(normals + index * 3, point) >= plane_constants[index] - tolerance * lengths[index]))
            {
                return false;
            }
        }
        return true;
    }

    // 视锥区域是否有界：法向张成三维且反向锥只有零向量（逐对法向叉积方向检验是否满足全部半空间）
    bool base_frustum_is_bounded(const float* normals, const float* lengths, float tolerance) noexcept
    {
        bool has_independent_pair = false;
        for (std::size_t i = 0; i < kBaseFrustumPlaneCount; ++i)
        {
            for (std::size_t j = i + 1; j < kBaseFrustumPlaneCount; ++j)
            {
                float cross[3] = {};
                base_cross3(normals + i * 3, normals + j * 3, cross);
                const float cross_sq = base_dot3(cross, cross);
                const float pair_scale = lengths[i] * lengths[i] * lengths[j] * lengths[j];
                if (!(cross_sq > 1.0e-12f * pair_scale))
                {
                    continue;
                }
                has_independent_pair = true;
                const float cross_length = std::sqrt(cross_sq);
                for (int sign = -1; sign <= 1; sign += 2)
                {
                    const float direction[3] = { cross[0] * static_cast<float>(sign), cross[1] * static_cast<float>(sign),
                                                 cross[2] * static_cast<float>(sign) };
                    bool is_recession_direction = true;
                    for (std::size_t k = 0; k < kBaseFrustumPlaneCount; ++k)
                    {
                        if (base_dot3(normals + k * 3, direction) < -tolerance * lengths[k] * cross_length)
                        {
                            is_recession_direction = false;
                            break;
                        }
                    }
                    if (is_recession_direction)
                    {
                        return false;
                    }
                }
            }
        }
        return has_independent_pair;
    }

    bool base_frustum_contains(const G3::Frustum& frustum, const Pos3& point) noexcept
    {
        const float p[3] = { point.x(), point.y(), point.z() };
        float normals[kBaseFrustumPlaneCount * 3] = {};
        float points[kBaseFrustumPlaneCount * 3] = {};
        float lengths[kBaseFrustumPlaneCount] = {};
        float plane_constants[kBaseFrustumPlaneCount] = {};
        float tolerance = 0.0f;
        if (!base_frustum_setup(frustum, p, normals, points, lengths, plane_constants, tolerance))
        {
            return false;
        }
        // 逐平面按归一化有符号距离判定（signed_distance >= -tolerance，六个面全部满足）
        for (std::size_t index = 0; index < kBaseFrustumPlaneCount; ++index)
        {
            const float* const origin = points + index * 3;
            const float to_point[3] = { p[0] - origin[0], p[1] - origin[1], p[2] - origin[2] };
            const float signed_distance = base_dot3(normals + index * 3, to_point) / lengths[index];
            if (!(signed_distance >= -tolerance))
            {
                return false;
            }
        }
        return true;
    }

    // 视锥点到区域距离：有界检查先于包含判定；候选为六个面的正交投影、15 条交线裁剪区间最近点与 20 个三平面顶点
    float base_frustum_distance(const G3::Frustum& frustum, const Pos3& point) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const float p[3] = { point.x(), point.y(), point.z() };
        float normals[kBaseFrustumPlaneCount * 3] = {};
        float points[kBaseFrustumPlaneCount * 3] = {};
        float lengths[kBaseFrustumPlaneCount] = {};
        float plane_constants[kBaseFrustumPlaneCount] = {};
        float tolerance = 0.0f;
        if (!base_frustum_setup(frustum, p, normals, points, lengths, plane_constants, tolerance))
        {
            return nan_value;
        }
        if (!base_frustum_is_bounded(normals, lengths, tolerance))
        {
            return nan_value;
        }
        if (base_frustum_point_feasible(normals, lengths, plane_constants, p, tolerance))
        {
            return 0.0f;
        }

        float best_sq = std::numeric_limits<float>::infinity();
        const auto offer = [&best_sq, p](const float* candidate) noexcept
        {
            const float sq = base_distance_sq3(candidate, p);
            if (sq < best_sq)
            {
                best_sq = sq;
            }
        };

        for (std::size_t index = 0; index < kBaseFrustumPlaneCount; ++index)
        {
            const float* const normal = normals + index * 3;
            const float* const origin = points + index * 3;
            const float to_point[3] = { p[0] - origin[0], p[1] - origin[1], p[2] - origin[2] };
            const float height = base_dot3(normal, to_point) / (lengths[index] * lengths[index]);
            const float foot[3] = { p[0] - normal[0] * height, p[1] - normal[1] * height, p[2] - normal[2] * height };
            if (base_frustum_point_feasible(normals, lengths, plane_constants, foot, tolerance))
            {
                offer(foot);
            }
        }

        const float infinity = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < kBaseFrustumPlaneCount; ++i)
        {
            for (std::size_t j = i + 1; j < kBaseFrustumPlaneCount; ++j)
            {
                const float* const normal_i = normals + i * 3;
                const float* const normal_j = normals + j * 3;
                float direction[3] = {};
                base_cross3(normal_i, normal_j, direction);
                const float direction_sq = base_dot3(direction, direction);
                if (!(direction_sq > 0.0f))
                {
                    continue;
                }
                float normal_j_cross_direction[3] = {};
                float direction_cross_normal_i[3] = {};
                base_cross3(normal_j, direction, normal_j_cross_direction);
                base_cross3(direction, normal_i, direction_cross_normal_i);
                const float origin[3] = {
                    (plane_constants[i] * normal_j_cross_direction[0] + plane_constants[j] * direction_cross_normal_i[0]) / direction_sq,
                    (plane_constants[i] * normal_j_cross_direction[1] + plane_constants[j] * direction_cross_normal_i[1]) / direction_sq,
                    (plane_constants[i] * normal_j_cross_direction[2] + plane_constants[j] * direction_cross_normal_i[2]) / direction_sq
                };
                float t_min = -infinity;
                float t_max = infinity;
                bool  feasible = true;
                for (std::size_t k = 0; k < kBaseFrustumPlaneCount; ++k)
                {
                    const float* const normal_k = normals + k * 3;
                    const float slope = base_dot3(normal_k, direction);
                    const float offset = plane_constants[k] - tolerance * lengths[k] - base_dot3(normal_k, origin);
                    if (slope > 1.0e-12f)
                    {
                        const float bound = offset / slope;
                        if (bound > t_min)
                        {
                            t_min = bound;
                        }
                    }
                    else if (slope < -1.0e-12f)
                    {
                        const float bound = offset / slope;
                        if (bound < t_max)
                        {
                            t_max = bound;
                        }
                    }
                    else if (offset > 0.0f)
                    {
                        feasible = false;
                        break;
                    }
                }
                if (!feasible || t_min > t_max)
                {
                    continue;
                }
                const float to_point[3] = { p[0] - origin[0], p[1] - origin[1], p[2] - origin[2] };
                float parameter = base_dot3(to_point, direction) / direction_sq;
                if (parameter < t_min)
                {
                    parameter = t_min;
                }
                if (parameter > t_max)
                {
                    parameter = t_max;
                }
                const float candidate[3] = { origin[0] + direction[0] * parameter, origin[1] + direction[1] * parameter,
                                             origin[2] + direction[2] * parameter };
                if (base_frustum_point_feasible(normals, lengths, plane_constants, candidate, tolerance))
                {
                    offer(candidate);
                }
            }
        }

        for (std::size_t i = 0; i < kBaseFrustumPlaneCount; ++i)
        {
            for (std::size_t j = i + 1; j < kBaseFrustumPlaneCount; ++j)
            {
                for (std::size_t k = j + 1; k < kBaseFrustumPlaneCount; ++k)
                {
                    const float* const normal_i = normals + i * 3;
                    const float* const normal_j = normals + j * 3;
                    const float* const normal_k = normals + k * 3;
                    float normal_j_cross_normal_k[3] = {};
                    float normal_k_cross_normal_i[3] = {};
                    float normal_i_cross_normal_j[3] = {};
                    base_cross3(normal_j, normal_k, normal_j_cross_normal_k);
                    base_cross3(normal_k, normal_i, normal_k_cross_normal_i);
                    base_cross3(normal_i, normal_j, normal_i_cross_normal_j);
                    const float determinant = base_dot3(normal_i, normal_j_cross_normal_k);
                    if (!(std::fabs(determinant) > 1.0e-12f))
                    {
                        continue;
                    }
                    const float candidate[3] = {
                        (plane_constants[i] * normal_j_cross_normal_k[0] + plane_constants[j] * normal_k_cross_normal_i[0]
                         + plane_constants[k] * normal_i_cross_normal_j[0]) / determinant,
                        (plane_constants[i] * normal_j_cross_normal_k[1] + plane_constants[j] * normal_k_cross_normal_i[1]
                         + plane_constants[k] * normal_i_cross_normal_j[1]) / determinant,
                        (plane_constants[i] * normal_j_cross_normal_k[2] + plane_constants[j] * normal_k_cross_normal_i[2]
                         + plane_constants[k] * normal_i_cross_normal_j[2]) / determinant
                    };
                    if (base_frustum_point_feasible(normals, lengths, plane_constants, candidate, tolerance))
                    {
                        offer(candidate);
                    }
                }
            }
        }

        if (!(best_sq < infinity))
        {
            return nan_value;
        }
        return std::sqrt(best_sq);
    }

    // ==================== 固定输入（32 份参数化变体，供轮换取用） ====================
    struct Fixtures
    {
        Mat4       matrix_a[kVariantCount] = {};
        Mat4       matrix_b{};
        Mat4d      matrix_da[kVariantCount] = {};
        Mat4d      matrix_db{};
        Mat3       matrix3_a[kVariantCount] = {};
        Mat3       matrix3_b{};
        Vec4       vec4_a[kVariantCount] = {};
        Vec4       vec4_b{};
        Vec3       vec3_a[kVariantCount] = {};
        Vec3       vec3_b{};
        Quat       quat_a[kVariantCount] = {};
        Quat       quat_b{};
        Coordinate frame{};
        Pos3       point[kVariantCount] = {};
        Pos3       probe[kVariantCount] = {};
        Pos3       point_b{ 1.25f, -0.5f, 2.0f };
        G3::AABB<G3::AABBDataStructure::MinMax> box{ Pos3{ -1.0f, -1.0f, -1.0f }, Pos3{ 1.0f, 1.0f, 1.0f } };
        Obb3Axes   obb{};
        Pos3       obb_probe[kVariantCount] = {};
        Tri3       triangle{ Pos3{ 0.0f, 0.0f, 0.0f }, Pos3{ 2.0f, 0.0f, 0.0f }, Pos3{ 0.0f, 2.0f, 0.0f } };
        Ray3       ray[kVariantCount] = {};
        G3::Frustum frustum{};
        std::vector<Pos2> polygon_vertices;
        Pos2       probe2[kVariantCount] = {};
        Seg3       segment_variant[kVariantCount] = {};
        G3::AABB<G3::AABBDataStructure::MinMax> proximity_box{ Pos3{ -1.0f, -1.0f, -1.0f }, Pos3{ 1.0f, 1.0f, 1.0f } };
        Obb3Axes   obb_variant[kVariantCount] = {};
        Seg3       segment_crossing_variant[kVariantCount] = {};
        G2::Segment<G2::SegmentDataStructure::TwoPoints> segment2_a_variant[kVariantCount] = {};
        G2::Segment<G2::SegmentDataStructure::TwoPoints> segment2_b_variant[kVariantCount] = {};

        Fixtures()
        {
            for (std::size_t index = 0; index < kVariantCount; ++index)
            {
                const float phase = static_cast<float>(index) * 0.045f;
                const Quat  rotation_a = Quat::from_axis_angle(Vec3{ 0.3f, -0.8f, 0.5f }, 0.4f + phase);
                const Quat  rotation_b = Quat::from_axis_angle(Vec3{ -0.5f, 0.4f, 0.7f }, -0.3f - phase * 0.5f);
                quat_a[index] = rotation_a;
                if (index == 0)
                {
                    quat_b = rotation_b;
                }
                matrix_a[index] = translation(Vec3{ 1.5f + phase, -2.5f, 0.75f })
                                  * (rotation_quaternion(rotation_a) * scaling(Vec3{ 2.0f, 3.0f, 4.0f }));
                matrix3_a[index] = Mat3{ 2.0f + phase, 0.5f, -1.0f, 1.0f, 3.0f, 0.25f + phase, -0.5f, 2.0f, 4.0f };
                vec4_a[index] = Vec4{ 0.5f + phase, -1.25f, 2.0f, 0.75f - phase };
                vec3_a[index] = Vec3{ 0.3f + phase, -0.8f, 0.5f };
                point[index] = Pos3{ 1.25f + phase, -0.5f, 2.0f };
                probe[index] = Pos3{ 3.0f + phase, -2.0f, 1.5f };
                obb_probe[index] = Pos3{ phase * 0.25f, 0.3f, 0.2f };
                ray[index] = Ray3{ Pos3{ -3.0f + phase * 0.1f, 0.15f, 0.15f }, Vec3{ 1.0f, 0.0f, 0.0f } };
                probe2[index] = Pos2{ 0.75f * std::cos(phase), 0.75f * std::sin(phase) };

                // SAT / 线段×三角形 / Proximity 代表对的 32 份输入变体（同 index & 31 轮换口径）
                const Mat3 obb_variant_rotation = rotation_a.to_matrix3();
                obb_variant[index] = Obb3Axes{ Pos3{ phase * 0.05f, -phase * 0.02f, 0.0f },
                                               Vec3{ obb_variant_rotation(0, 0), obb_variant_rotation(1, 0),
                                                     obb_variant_rotation(2, 0) },
                                               Vec3{ obb_variant_rotation(0, 1), obb_variant_rotation(1, 1),
                                                     obb_variant_rotation(2, 1) },
                                               Vec3{ obb_variant_rotation(0, 2), obb_variant_rotation(1, 2),
                                                     obb_variant_rotation(2, 2) },
                                               Vec3{ 1.0f + phase * 0.05f, 2.0f, 0.5f } };
                const float crossing_offset = 0.2f + phase * 0.05f;
                segment_crossing_variant[index] = Seg3{ Pos3{ crossing_offset, crossing_offset, -1.0f - phase * 0.1f },
                                                        Pos3{ crossing_offset, crossing_offset, 1.0f + phase * 0.1f } };
                segment_variant[index] = Seg3{ Pos3{ -3.0f, phase * 0.1f, 0.0f },
                                               Pos3{ 3.0f, 4.0f - phase * 0.1f, phase * 0.05f } };
                segment2_a_variant[index] = G2::Segment<G2::SegmentDataStructure::TwoPoints>{ Pos2{ 0.0f, phase * 0.05f },
                                                                                            Pos2{ 4.0f, phase * 0.05f } };
                segment2_b_variant[index] = G2::Segment<G2::SegmentDataStructure::TwoPoints>{ Pos2{ 0.0f, 3.0f - phase * 0.05f },
                                                                                            Pos2{ 4.0f, 3.0f - phase * 0.05f } };
            }
            matrix_b = translation(Vec3{ -0.5f, 1.25f, 2.0f })
                       * (rotation_quaternion(Quat::from_axis_angle(Vec3{ 1.0f, 0.2f, -0.3f }, 0.6f))
                          * scaling(Vec3{ 1.5f, 0.5f, 2.5f }));
            matrix_db = Mat4d{ 2.0, 1.0, 0.0, -1.0, 0.0, 3.0, 0.5, 2.0, -2.0, 0.5, 4.0, 1.0, 1.0, 0.0, 0.0, 1.0 };
            for (std::size_t index = 0; index < kVariantCount; ++index)
            {
                const double phase = static_cast<double>(index) * 0.03;
                matrix_da[index] = Mat4d{ 1.5 + phase, -2.0, 0.25, 3.0, 0.5, 4.0, -1.0 + phase, 2.0,
                                          2.0, 0.0, 1.0, -0.5, 0.0, 0.0, 0.0, 1.0 };
            }
            matrix3_b = Mat3{ 1.0f, -0.5f, 2.0f, 0.75f, 2.0f, 0.5f, -1.0f, 1.5f, 3.0f };
            vec4_b = Vec4{ -0.25f, 1.5f, 0.5f, -2.0f };
            vec3_b = Vec3{ -0.6f, 0.2f, 0.9f };
            frame = Coordinate{ Pos3{ 2.0f, -1.0f, 0.5f }, Quat::from_axis_angle(Vec3{ 1.0f, 0.5f, -0.5f }, 0.9f) };

            const Mat3 obb_rotation = quat_a[0].to_matrix3();
            obb.center = Pos3{ 0.0f, 0.0f, 0.0f };
            obb.axis_x = Vec3{ obb_rotation(0, 0), obb_rotation(1, 0), obb_rotation(2, 0) };
            obb.axis_y = Vec3{ obb_rotation(0, 1), obb_rotation(1, 1), obb_rotation(2, 1) };
            obb.axis_z = Vec3{ obb_rotation(0, 2), obb_rotation(1, 2), obb_rotation(2, 2) };
            obb.half_extent = Vec3{ 1.0f, 2.0f, 0.5f };

            const G3::Plane<G3::PlaneDataStructure::PointAndNormal> left{ Pos3{ -1.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
            const G3::Plane<G3::PlaneDataStructure::PointAndNormal> right{ Pos3{ 1.0f, 0.0f, 0.0f }, Vec3{ -1.0f, 0.0f, 0.0f } };
            const G3::Plane<G3::PlaneDataStructure::PointAndNormal> bottom{ Pos3{ 0.0f, -1.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
            const G3::Plane<G3::PlaneDataStructure::PointAndNormal> top{ Pos3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f } };
            const G3::Plane<G3::PlaneDataStructure::PointAndNormal> near_plane{ Pos3{ 0.0f, 0.0f, -1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
            const G3::Plane<G3::PlaneDataStructure::PointAndNormal> far_plane{ Pos3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
            frustum = G3::Frustum{ left, right, bottom, top, near_plane, far_plane };

            // 32 顶点多边形（凹形星形轮廓，固定参数，无随机）
            constexpr std::size_t kVertexCount = 32;
            polygon_vertices.reserve(kVertexCount);
            for (std::size_t index = 0; index < kVertexCount; ++index)
            {
                const float angle = static_cast<float>(index) * (2.0f * 3.14159265358979f / static_cast<float>(kVertexCount));
                const float radius = (index % 2 == 0) ? 4.0f : 2.0f;
                polygon_vertices.push_back(Pos2{ radius * std::cos(angle), radius * std::sin(angle) });
            }
        }
    };
} // namespace

namespace ID::Bench
{
    void MathPerformanceTest() noexcept
    {
        const Fixtures   fixtures;
        const std::string prefix = BENCHMARK_MATH_CASE_PREFIX;
        auto name = [&prefix](std::string_view suffix) { return prefix + std::string(suffix); };
        const float box_min[3] = { fixtures.box.min.x(), fixtures.box.min.y(), fixtures.box.min.z() };
        const float box_max[3] = { fixtures.box.max.x(), fixtures.box.max.y(), fixtures.box.max.z() };

        // ---- 1. 矩阵乘（float / double）与 3x3 乘
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Mat4 product = fixtures.matrix_a[index & kVariantMask] * fixtures.matrix_b;
                ++index;
                checksum += static_cast<std::uint64_t>(product(0, 0) + product(1, 1) + product(2, 2) + product(3, 3));
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         buffer[16] = {};
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index, &buffer]() {
                base_mat4_mul(fixtures.matrix_a[baseline_index & kVariantMask].data(), fixtures.matrix_b.data(), buffer);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(buffer[0] + buffer[5] + buffer[10] + buffer[15]);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("matrix.mat4_mul"), measurement, baseline, "Mat4 × Mat4（仿射矩阵，结果对角和累加防优化）");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Mat4d product = fixtures.matrix_da[index & kVariantMask] * fixtures.matrix_db;
                ++index;
                checksum += static_cast<std::uint64_t>(product(0, 0) + product(1, 1) + product(2, 2) + product(3, 3));
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            double        buffer[16] = {};
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index, &buffer]() {
                base_mat4d_mul(fixtures.matrix_da[baseline_index & kVariantMask].data(), fixtures.matrix_db.data(), buffer);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(buffer[0] + buffer[5] + buffer[10] + buffer[15]);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("matrix.mat4d_mul"), measurement, baseline, "Mat4d × Mat4d（double）");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Mat3 product = fixtures.matrix3_a[index & kVariantMask] * fixtures.matrix3_b;
                ++index;
                checksum += static_cast<std::uint64_t>(product(0, 0) + product(1, 1) + product(2, 2));
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         buffer[9] = {};
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index, &buffer]() {
                base_mat3_mul(fixtures.matrix3_a[baseline_index & kVariantMask].data(), fixtures.matrix3_b.data(), buffer);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(buffer[0] + buffer[4] + buffer[8]);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("matrix.mat3_mul"), measurement, baseline, "Mat3 × Mat3（3x3 标量路径，报告第 5 节 P1 观察点）");
        }

        // ---- 2. 仿射 4x4 求逆
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            Mat4           inverse{};
            auto operation = [&fixtures, &checksum, &index, &inverse]() {
                if (fixtures.matrix_a[index & kVariantMask].invert(inverse))
                {
                    checksum += static_cast<std::uint64_t>(inverse(0, 0) + inverse(1, 3) + inverse(2, 2));
                }
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         buffer[16] = {};
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index, &buffer]() {
                base_mat4_invert_affine(fixtures.matrix_a[baseline_index & kVariantMask].data(), buffer);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(buffer[0] + buffer[7] + buffer[10]);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("matrix.mat4_invert_affine"), measurement, baseline,
                               "仿射 4x4 求逆（invert(out) 走仿射快路径，报告第 5 节 P2 观察点）");
        }

        // ---- 3. 向量点积 / 叉积 / 单位化
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += static_cast<std::uint64_t>(fixtures.vec4_a[index & kVariantMask].dot(fixtures.vec4_b) * 1024.0f);
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index]() {
                baseline_checksum +=
                    static_cast<std::uint64_t>(base_dot4(fixtures.vec4_a[baseline_index & kVariantMask].data(), fixtures.vec4_b.data()) * 1024.0f);
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("vector.vec4_dot"), measurement, baseline, "Vec4 点积（4 分量）");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Vec3 product = fixtures.vec3_a[index & kVariantMask].cross(fixtures.vec3_b);
                ++index;
                checksum += static_cast<std::uint64_t>(product.x() * 1024.0f + product.z() * 512.0f);
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            const float   b[3] = { fixtures.vec3_b.x(), fixtures.vec3_b.y(), fixtures.vec3_b.z() };
            float         out[3] = {};
            auto baseline_operation = [&fixtures, &b, &out, &baseline_checksum, &baseline_index]() {
                base_cross3(fixtures.vec3_a[baseline_index & kVariantMask].data(), b, out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(out[0] * 1024.0f + out[2] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("vector.vec3_cross"), measurement, baseline, "Vec3 叉积");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            Vec3           normalized{};
            auto operation = [&fixtures, &checksum, &index, &normalized]() {
                if (fixtures.vec3_a[index & kVariantMask].try_normalized(normalized))
                {
                    checksum += static_cast<std::uint64_t>(normalized.x() * 1024.0f + normalized.y() * 512.0f);
                }
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         out[3] = {};
            auto baseline_operation = [&fixtures, &out, &baseline_checksum, &baseline_index]() {
                base_normalize3(fixtures.vec3_a[baseline_index & kVariantMask].data(), out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(out[0] * 1024.0f + out[1] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("vector.vec3_normalize"), measurement, baseline, "Vec3 零安全单位化（try_normalized）");
        }

        // ---- 4. 四元数乘 / 旋转 / slerp
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Quat product = fixtures.quat_a[index & kVariantMask] * fixtures.quat_b;
                ++index;
                checksum += static_cast<std::uint64_t>(product.w() * 1024.0f + product.x() * 512.0f);
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         out[4] = {};
            auto baseline_operation = [&fixtures, &out, &baseline_checksum, &baseline_index]() {
                base_quat_mul(fixtures.quat_a[baseline_index & kVariantMask].data(), fixtures.quat_b.data(), out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(out[3] * 1024.0f + out[0] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("quat.mul"), measurement, baseline, "四元数 Hamilton 积");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Vec3 rotated = fixtures.quat_a[index & kVariantMask].rotate(fixtures.vec3_a[index & kVariantMask]);
                ++index;
                checksum += static_cast<std::uint64_t>(rotated.x() * 1024.0f + rotated.y() * 512.0f);
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         out[3] = {};
            auto baseline_operation = [&fixtures, &out, &baseline_checksum, &baseline_index]() {
                const std::size_t slot = baseline_index & kVariantMask;
                base_quat_rotate(fixtures.quat_a[slot].data(), fixtures.vec3_a[slot].data(), out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(out[0] * 1024.0f + out[1] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("quat.rotate"), measurement, baseline, "四元数旋转向量");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Quat interpolated = Quat::slerp(fixtures.quat_a[index & kVariantMask], fixtures.quat_b, 0.35f);
                ++index;
                checksum += static_cast<std::uint64_t>(interpolated.w() * 1024.0f + interpolated.z() * 512.0f);
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         out[4] = {};
            auto baseline_operation = [&fixtures, &out, &baseline_checksum, &baseline_index]() {
                base_slerp(fixtures.quat_a[baseline_index & kVariantMask].data(), fixtures.quat_b.data(), 0.35f, out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(out[3] * 1024.0f + out[2] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("quat.slerp"), measurement, baseline,
                               "四元数 slerp（最短路径，t = 0.35；库内实现跨 TU 调用，对照在 TU 内内联）");
        }

        // ---- 5. 点 / 法线变换与标架往返
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            Pos3           transformed{};
            auto operation = [&fixtures, &checksum, &index, &transformed]() {
                if (transform_point(fixtures.matrix_a[index & kVariantMask], fixtures.point[index & kVariantMask], transformed))
                {
                    checksum += static_cast<std::uint64_t>(transformed.x() * 1024.0f + transformed.z() * 512.0f);
                }
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         out[3] = {};
            auto baseline_operation = [&fixtures, &out, &baseline_checksum, &baseline_index]() {
                const std::size_t slot = baseline_index & kVariantMask;
                base_transform_point(fixtures.matrix_a[slot].data(), fixtures.point[slot].data(), out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(out[0] * 1024.0f + out[2] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("transform.point"), measurement, baseline, "4x4 齐次点变换（含齐次除法与失败通道）");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            Mat3           normal_matrix{};
            auto operation = [&fixtures, &checksum, &index, &normal_matrix]() {
                if (try_normal_matrix(fixtures.matrix_a[index & kVariantMask], normal_matrix))
                {
                    checksum += static_cast<std::uint64_t>(normal_matrix(0, 0) + normal_matrix(2, 2));
                }
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         buffer[9] = {};
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index, &buffer]() {
                if (base_normal_matrix_build(fixtures.matrix_a[baseline_index & kVariantMask].data(), buffer))
                {
                    baseline_checksum += static_cast<std::uint64_t>(buffer[0] + buffer[8]);
                }
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("transform.normal_matrix_build"), measurement, baseline,
                               std::string("法线矩阵预计算（try_normal_matrix：3x3 求逆 + 转置，报告第 5 节 P5 观察点；"
                               "对照为同一 4x4 输入左上 3x3 的朴素余子式求逆 + 转置）") + UnstableSideNote(measurement, baseline));
        }
        {
            Mat3           normal_matrix{};
            const bool     prepared = try_normal_matrix(fixtures.matrix_a[0], normal_matrix);
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &normal_matrix, &checksum, &index, prepared]() {
                if (prepared)
                {
                    const Vec3 transformed_normal = transform_normal(normal_matrix, fixtures.vec3_a[index & kVariantMask]);
                    checksum += static_cast<std::uint64_t>(transformed_normal.x() * 1024.0f + transformed_normal.z() * 512.0f);
                }
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            const float* const normal_matrix_data = normal_matrix.data();
            std::uint64_t      baseline_checksum = 0;
            std::uint32_t      baseline_index = 0;
            float              baseline_out[3] = {};
            auto baseline_operation = [&fixtures, &normal_matrix_data, &baseline_out, &baseline_checksum, &baseline_index,
                                       prepared]() {
                if (prepared)
                {
                    base_transform_normal3(normal_matrix_data, fixtures.vec3_a[baseline_index & kVariantMask].data(), baseline_out);
                    baseline_checksum += static_cast<std::uint64_t>(baseline_out[0] * 1024.0f + baseline_out[2] * 512.0f);
                }
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("transform.normal_batch"), measurement, baseline,
                               std::string("预计算法线矩阵后的逐法线乘法（README §3.3 推荐的批量用法；同一 3x3 法线矩阵的"
                               "朴素逐分量乘作对照，不包含逐条法线的 4x4 求逆）") + UnstableSideNote(measurement, baseline));
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Pos3 parent = fixtures.frame.to_parent(fixtures.point[index & kVariantMask]);
                ++index;
                checksum += static_cast<std::uint64_t>(parent.x() * 1024.0f + parent.z() * 512.0f);
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            const float   origin[3] = { fixtures.frame.origin().x(), fixtures.frame.origin().y(), fixtures.frame.origin().z() };
            const float   quat[4] = { fixtures.frame.orientation().x(), fixtures.frame.orientation().y(),
                                      fixtures.frame.orientation().z(), fixtures.frame.orientation().w() };
            float         out[3] = {};
            auto baseline_operation = [&fixtures, &origin, &out, &quat, &baseline_checksum, &baseline_index]() {
                base_quat_rotate(quat, fixtures.point[baseline_index & kVariantMask].data(), out);
                const float x = origin[0] + out[0], z = origin[2] + out[2];
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(x * 1024.0f + z * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("coordinate.to_parent"), measurement, baseline, "标架 local → parent 点变换（R·p + origin）");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Pos3 local = fixtures.frame.to_local(fixtures.probe[index & kVariantMask]);
                ++index;
                checksum += static_cast<std::uint64_t>(local.x() * 1024.0f + local.z() * 512.0f);
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            const float   origin[3] = { fixtures.frame.origin().x(), fixtures.frame.origin().y(), fixtures.frame.origin().z() };
            const float   conjugate[4] = { -fixtures.frame.orientation().x(), -fixtures.frame.orientation().y(),
                                           -fixtures.frame.orientation().z(), fixtures.frame.orientation().w() };
            float         input[3] = {};
            float         out[3] = {};
            auto baseline_operation = [&fixtures, &origin, &conjugate, &input, &out, &baseline_checksum, &baseline_index]() {
                const Pos3& point = fixtures.probe[baseline_index & kVariantMask];
                input[0] = point.x() - origin[0];
                input[1] = point.y() - origin[1];
                input[2] = point.z() - origin[2];
                base_quat_rotate(conjugate, input, out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(out[0] * 1024.0f + out[2] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("coordinate.to_local"), measurement, baseline, "标架 parent → local 点变换（Rᵀ·(p − origin)）");
        }

        // ---- 6. 图元查询链
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += G3::contains(fixtures.box, fixtures.probe[index & kVariantMask]) ? 1u : 0u;
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &box_min, &box_max, &baseline_checksum, &baseline_index]() {
                baseline_checksum +=
                    base_aabb_contains(box_min, box_max, fixtures.probe[baseline_index & kVariantMask].data(), 1.0e-5f * 3.0f)
                        ? 1u
                        : 0u;
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("bounds.aabb3_contains_point"), measurement, baseline,
                               "3D AABB 点包含（单次 G3::contains，含有限性与有序性判定及几何容差比较）；对照为逐轴夹取距离平方的朴素判定");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += G3::contains(fixtures.obb, fixtures.obb_probe[index & kVariantMask]) ? 1u : 0u;
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index]() {
                baseline_checksum +=
                    base_obb_contains(fixtures.obb, fixtures.obb_probe[baseline_index & kVariantMask], 1.0e-5f * 2.0f) ? 1u : 0u;
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("bounds.obb3_contains_point"), measurement, baseline, "3D OBB（CenterAndAxes）点包含查询");
        }
        {
            const G2::Polygon polygon{ fixtures.polygon_vertices };
            std::uint64_t     checksum = 0;
            std::uint32_t     index = 0;
            auto operation = [&polygon, &fixtures, &checksum, &index]() {
                checksum += G2::contains(polygon, fixtures.probe2[index & kVariantMask]) ? 1u : 0u;
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index]() {
                baseline_checksum += base_polygon_contains(fixtures.polygon_vertices.data(), fixtures.polygon_vertices.size(),
                                                           fixtures.probe2[baseline_index & kVariantMask])
                                         ? 1u
                                         : 0u;
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("polygon2.contains_point"), measurement, baseline,
                               "2D 多边形（32 顶点星形，奇偶规则）点包含（报告第 5 节 P7 观察点）");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const Pos3 closest = G3::closest_point(fixtures.triangle, fixtures.probe[index & kVariantMask]);
                ++index;
                checksum += static_cast<std::uint64_t>(closest.x() * 1024.0f + closest.y() * 512.0f);
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            const float   vertex_a[3] = { fixtures.triangle.vertex_a.x(), fixtures.triangle.vertex_a.y(),
                                          fixtures.triangle.vertex_a.z() };
            const float   vertex_b[3] = { fixtures.triangle.vertex_b.x(), fixtures.triangle.vertex_b.y(),
                                          fixtures.triangle.vertex_b.z() };
            const float   vertex_c[3] = { fixtures.triangle.vertex_c.x(), fixtures.triangle.vertex_c.y(),
                                          fixtures.triangle.vertex_c.z() };
            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         baseline_out[3] = {};
            auto baseline_operation = [&fixtures, &vertex_a, &vertex_b, &vertex_c, &baseline_out, &baseline_checksum,
                                       &baseline_index]() {
                base_triangle_closest_point(vertex_a, vertex_b, vertex_c,
                                            fixtures.probe[baseline_index & kVariantMask].data(), baseline_out);
                ++baseline_index;
                baseline_checksum += static_cast<std::uint64_t>(baseline_out[0] * 1024.0f + baseline_out[1] * 512.0f);
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("triangle3.closest_point"), measurement, baseline,
                               std::string("3D 三角形最近点（区域分解；对照为平面投影 + 重心判内，不在内部时枚举三条边与三个顶点的直接算法）") + UnstableSideNote(measurement, baseline));
        }

        // ---- 7. 相交 SAT / slab
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += G3::intersects(fixtures.ray[index & kVariantMask], fixtures.box) ? 1u : 0u;
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            float         t_near = 0.0f, t_far = 0.0f;
            auto baseline_operation = [&fixtures, &box_min, &box_max, &t_near, &t_far, &baseline_checksum, &baseline_index]() {
                baseline_checksum +=
                    base_ray_aabb_slab(fixtures.ray[baseline_index & kVariantMask], box_min, box_max, t_near, t_far) ? 1u : 0u;
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("intersect.ray3_aabb3"), measurement, baseline,
                               "3D 射线 × AABB（slab 判定，报告第 5 节 P6 观察点）");
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += G3::intersects(fixtures.obb_variant[index & kVariantMask], fixtures.obb) ? 1u : 0u;
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index]() {
                baseline_checksum +=
                    base_obb_sat(fixtures.obb_variant[baseline_index & kVariantMask], fixtures.obb) ? 1u : 0u;
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("intersect.obb3_sat"), measurement, baseline,
                               std::string("3D OBB × OBB 15 轴 SAT（报告第 5 节 P6 观察点；对照为显式构造 6 根面轴 + 9 根叉积轴"
                               "并投影到归一化轴的朴素 SAT）") + UnstableSideNote(measurement, baseline));
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += G3::intersects(fixtures.segment_crossing_variant[index & kVariantMask], fixtures.triangle) ? 1u : 0u;
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            const float   vertex_a[3] = { fixtures.triangle.vertex_a.x(), fixtures.triangle.vertex_a.y(),
                                          fixtures.triangle.vertex_a.z() };
            const float   vertex_b[3] = { fixtures.triangle.vertex_b.x(), fixtures.triangle.vertex_b.y(),
                                          fixtures.triangle.vertex_b.z() };
            const float   vertex_c[3] = { fixtures.triangle.vertex_c.x(), fixtures.triangle.vertex_c.y(),
                                          fixtures.triangle.vertex_c.z() };
            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &vertex_a, &vertex_b, &vertex_c, &baseline_checksum, &baseline_index]() {
                const Seg3& segment = fixtures.segment_crossing_variant[baseline_index & kVariantMask];
                baseline_checksum += base_segment_triangle_intersect(segment.start.data(), segment.end.data(),
                                                                    vertex_a, vertex_b, vertex_c)
                                         ? 1u
                                         : 0u;
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("intersect.segment3_triangle3"), measurement, baseline,
                               std::string("3D 线段 × 三角形（重心坐标容差判定；对照为平面穿越求参数 t + 夹取 + 重心坐标判内）") + UnstableSideNote(measurement, baseline));
        }

        // ---- 8. Proximity 代表对
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const G3::ProximityResult result =
                    G3::closest_points(fixtures.segment_variant[index & kVariantMask], fixtures.proximity_box);
                checksum += static_cast<std::uint64_t>(result.distance_squared * 1024.0f + result.parameter_a * 512.0f);
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            const float   proximity_min[3] = { fixtures.proximity_box.min.x(), fixtures.proximity_box.min.y(),
                                               fixtures.proximity_box.min.z() };
            const float   proximity_max[3] = { fixtures.proximity_box.max.x(), fixtures.proximity_box.max.y(),
                                               fixtures.proximity_box.max.z() };
            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &proximity_min, &proximity_max, &baseline_checksum, &baseline_index]() {
                const Seg3& segment = fixtures.segment_variant[baseline_index & kVariantMask];
                const BaseClosestResult result =
                    base_segment_aabb_closest(segment.start.data(), segment.end.data(), proximity_min, proximity_max);
                baseline_checksum +=
                    static_cast<std::uint64_t>(result.distance_squared * 1024.0f + result.parameter_a * 512.0f);
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("proximity.segment3_aabb3"), measurement, baseline,
                               std::string("3D 线段 × AABB 最近点 / 距离（代表对；对照为起点盒内判定 + 12 条棱逐对线段最近点取最小）") + UnstableSideNote(measurement, baseline));
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                const G2::ProximityResult result = G2::closest_points(fixtures.segment2_a_variant[index & kVariantMask],
                                                                     fixtures.segment2_b_variant[index & kVariantMask]);
                checksum += static_cast<std::uint64_t>(result.distance_squared * 1024.0f + result.parameter_a * 512.0f);
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index]() {
                const std::size_t slot = baseline_index & kVariantMask;
                const G2::Segment<G2::SegmentDataStructure::TwoPoints>& segment_a = fixtures.segment2_a_variant[slot];
                const G2::Segment<G2::SegmentDataStructure::TwoPoints>& segment_b = fixtures.segment2_b_variant[slot];
                const BaseClosestResult result =
                    base_segment_segment_closest2(segment_a.start.data(), segment_a.end.data(),
                                                  segment_b.start.data(), segment_b.end.data());
                baseline_checksum +=
                    static_cast<std::uint64_t>(result.distance_squared * 1024.0f + result.parameter_a * 512.0f);
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("proximity.segment2_segment2"), measurement, baseline,
                               std::string("2D 线段 × 线段最近点 / 距离（代表对；对照为闭式夹取的线段对最近点算法）") + UnstableSideNote(measurement, baseline));
        }

        // ---- 9. Frustum 查询
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += G3::contains(fixtures.frustum, fixtures.probe[index & kVariantMask]) ? 1u : 0u;
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index]() {
                baseline_checksum += base_frustum_contains(fixtures.frustum, fixtures.probe[baseline_index & kVariantMask])
                                         ? 1u
                                         : 0u;
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("frustum.contains_point"), measurement, baseline,
                               std::string("Frustum（六平面，法向朝内）点包含；对照为逐平面归一化有符号距离 >= -tolerance 的朴素实现") + UnstableSideNote(measurement, baseline));
        }
        {
            std::uint64_t  checksum = 0;
            std::uint32_t  index = 0;
            auto operation = [&fixtures, &checksum, &index]() {
                checksum += static_cast<std::uint64_t>(G3::distance(fixtures.frustum, fixtures.probe[index & kVariantMask]) * 1024.0f);
                ++index;
            };
            const Measurement measurement = MeasurePerOp(operation);
            KeepAlive(&checksum);

            std::uint64_t baseline_checksum = 0;
            std::uint32_t baseline_index = 0;
            auto baseline_operation = [&fixtures, &baseline_checksum, &baseline_index]() {
                baseline_checksum += static_cast<std::uint64_t>(
                    base_frustum_distance(fixtures.frustum, fixtures.probe[baseline_index & kVariantMask]) * 1024.0f);
                ++baseline_index;
            };
            const Measurement baseline = MeasurePerOp(baseline_operation);
            KeepAlive(&baseline_checksum);
            RecordWithBaseline(name("frustum.distance_point"), measurement, baseline,
                               std::string("Frustum 点距离（六平面 + 无界判据；对照为有界检查 + 六面投影 / 交线裁剪 / 三平面顶点候选的朴素枚举）") + UnstableSideNote(measurement, baseline));
        }
        (void)fixtures.point_b;
    }

    void MathPerformanceNotes() noexcept
    {
        ReportLine(std::string("    - 域身份：") + BENCHMARK_MATH_DOMAIN_NAME + "（后端：" + BENCHMARK_MATH_BACKEND + "）");
        ReportLine("    - 统计口径（多轮）：预热 ≥30 ms 不计时；标定 pass 按实测单次耗时反算迭代数，"
                   "使单轮 ≈120 ms（methodology §2 要求 ≥100 ms）；固定 5 轮计时，报**中位数**，"
                   "每项 note 给出 iters / 单轮 ms / min / max / spread；进程内极差 >20% 标 unstable 并 basis 留空 → ungraded。");
        ReportLine("    - 防优化：每项操作按 `index & 31` 从 32 份固定参数构造的输入变体里轮换取输入（避免循环不变量提升把单次"
                   "计算提出循环外），并把结果累加进 per-metric checksum，循环外经 KeepAlive 写入跨 TU sink；"
                   "计时区间内不做 Check、不打印、不分配；固定输入由 Fixtures 以固定参数构造，无随机数与时间依赖。");
        ReportLine("    - 参考值依据：basis=os-baseline 的项使用**同轮同进程相邻测量**的朴素对照实现（float 指标用 float 对照、double 指标用 double 对照）"
                   "（本文件匿名命名空间内的独立函数，不调用 IDMath 对应入口）；目标倍数固定为 1.0，"
                   "理由：库内路径不应慢于等价的朴素直接实现；grade 只表示相对该对照的比值（grading.md §2 C / §5）。");
        ReportLine("    - 局限一：os-baseline 对照是同 TU 的朴素实现，两个方向都可能被编译器优化（含自动向量化），"
                   "因此比值表示的是“库内实现 vs 该朴素写法”的相对关系，不是硬件下界；本域 26 项指标均配有同轮同进程"
                   "相邻测量的朴素对照（法线矩阵预计算 / 逐法线乘法的对照为 3x3 余子式求逆 + 转置 / 同一 3x3 矩阵的"
                   "朴素逐分量乘；Triangle 最近点对照为平面投影 + 重心判内后枚举三条边与三个顶点；OBB SAT 对照为显式构造"
                   " 15 轴并归一化投影；线段 × 三角形对照为平面穿越求参数 + 重心判内；线段 × AABB 与线段 × 线段对照为"
                   " 12 条棱逐对 / 闭式夹取线段最近点；Frustum 包含对照为逐平面归一化有符号距离；Frustum 距离对照为"
                   "有界检查 + 六面投影 / 15 条交线裁剪 / 20 个三平面顶点候选枚举）；任一侧进程内 5 轮极差超出 20% "
                   "噪声带时按 unstable 处理，basis 留空 → ungraded，只做数量级比较。");
        ReportLine("    - 局限二：库内依赖三角函数的入口（slerp / from_axis_angle / from_euler_xyz 等）定义在 "
                   "src/Container/Quaternion.cpp，无 LTO 时不可跨 TU 内联；`quat.slerp` 的读数含一次跨 TU 调用成本，"
                   "对照在 TU 内内联 —— 该比值对库内实现不利，报告不做反向推断。");
        ReportLine("    - 局限三：本报告是一次运行的读数；grading.md §5 的跨进程 5 连跑资格未进入代码自动判定，"
                   "进程内极差随每项 note 给出，但不等于跨进程资格已确认。");
        ReportLine("    - 未验证组合：本构建只覆盖报告头 build 行与 compiler 行所示的工具链 / 配置 / 架构；"
                   "其它工具链、32 位目标和 Linux 未在本报告取证（MSVC 变体为 32 位 win32 目标，读数与 MinGW AMD64 不可互换）。");
        ReportLine("    - 不宣称 SIMD 更快：本域结论只来自上表实测比值；两后端之间的比较只在同机、同配置、同数据下成立，"
                   "且不得用本域结果代表 math.scalar（见技能第 9 节）。");
    }
} // namespace ID::Bench

#endif
