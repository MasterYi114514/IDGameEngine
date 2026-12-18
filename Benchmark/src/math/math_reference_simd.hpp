#pragma once

/**
 *  `math.simd` 域的**独立参考实现**（只服务本域；`math.scalar` 域有自己的一份）。
 *
 *  独立性约束（`skills/benchmark/references/methodology.md` 第三部分、`skills/id-math/SKILL.md` 第 7 节）：
 *  - 不调用 `IDMath` 的任何运算入口（`dot` / `cross` / `closest_point` / `invert` / …）；
 *    只读取图元数据载体的字段与分量（`x()/y()/z()`、`operator[]`），数值全部在本文件内重算；
 *  - 运算路径与被测实现不同：本实现统一用 `long double` 累加、用**通用下标循环**做矩阵乘与
 *    伴随矩阵求逆、用**参数搜索**做线段 / 线段与线段 / 盒的最近点、用三角面片区域分解做
 *    三角形最近点。被测的 SIMD 路径是 float / SSE2 手写展开式 + 仿射求逆快路径，两条路径
 *    没有共享代码。
 *  - 本实现只作期望值来源，不参与性能评级；性能区的同轮对照在性能文件里另写（同精度 float）。
 */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "IDMath.hpp"

namespace ID::Bench
{
    struct MathSimdReference
    {
        using Vec2 = ID::Math::Vec2;
        using Vec3 = ID::Math::Vec3;
        using Vec4 = ID::Math::Vec4;
        using Vec3d = ID::Math::Vec3d;
        using Vec4d = ID::Math::Vec4d;
        using Mat3 = ID::Math::Mat3;
        using Mat4 = ID::Math::Mat4;
        using Mat4d = ID::Math::Mat4d;
        using Quat = ID::Math::Quat;
        using Pos2 = ID::Math::Geometry2D::Position;
        using Pos3 = ID::Math::Geometry3D::Position;
        using Coordinate = ID::Math::Geometry3D::Coordinate;
        using Seg2 = ID::Math::Geometry2D::Segment<ID::Math::Geometry2D::SegmentDataStructure::TwoPoints>;
        using Seg3 = ID::Math::Geometry3D::Segment<ID::Math::Geometry3D::SegmentDataStructure::TwoPoints>;
        using Aabb2MinMax = ID::Math::Geometry2D::AABB<ID::Math::Geometry2D::AABBDataStructure::MinMax>;
        using Aabb3MinMax = ID::Math::Geometry3D::AABB<ID::Math::Geometry3D::AABBDataStructure::MinMax>;
        using Obb3Axes = ID::Math::Geometry3D::OBB<ID::Math::Geometry3D::OBBDataStructure::CenterAndAxes>;
        using Obb2Axes = ID::Math::Geometry2D::OBB<ID::Math::Geometry2D::OBBDataStructure::CenterAndAxes>;
        using Tri3 = ID::Math::Geometry3D::Triangle<ID::Math::Geometry3D::TriangleDataStructure::ThreePoints>;
        using Tri2 = ID::Math::Geometry2D::Triangle<ID::Math::Geometry2D::TriangleDataStructure::ThreePoints>;
        using PlanePN = ID::Math::Geometry3D::Plane<ID::Math::Geometry3D::PlaneDataStructure::PointAndNormal>;
        using Circle2 = ID::Math::Geometry2D::Circle;
        using Sphere3 = ID::Math::Geometry3D::Sphere;
        using Ray3 = ID::Math::Geometry3D::Ray;
        using Ray2 = ID::Math::Geometry2D::Ray;

        static constexpr long double kPiL = 3.141592653589793238462643383279502884L;

        // ------------------------------------------------------------ 标量
        static float degrees_to_radians(float degrees) noexcept
        {
            return static_cast<float>(static_cast<long double>(degrees) * kPiL / 180.0L);
        }

        static float radians_to_degrees(float radians) noexcept
        {
            return static_cast<float>(static_cast<long double>(radians) * 180.0L / kPiL);
        }

        // 用 fmod 折回（与被测实现的 floor 折回不同路），仍保证 [-π, π)
        static float wrap_angle(float radians) noexcept
        {
            const long double two_pi = 2.0L * kPiL;
            const long double pi     = kPiL;
            long double       x      = static_cast<long double>(radians);
            if (!(x == x) || x == std::numeric_limits<long double>::infinity()
                || x == -std::numeric_limits<long double>::infinity())
            {
                return std::numeric_limits<float>::quiet_NaN();
            }
            x = std::fmod(x + pi, two_pi);
            if (x < 0.0L)
            {
                x += two_pi;
            }
            x -= pi;
            return static_cast<float>(x);
        }

        // ------------------------------------------------------------ 向量
        static long double dot_n(const float* a, const float* b, std::size_t n) noexcept
        {
            long double sum = 0.0L;
            for (std::size_t index = 0; index < n; ++index)
            {
                sum += static_cast<long double>(a[index]) * static_cast<long double>(b[index]);
            }
            return sum;
        }

        static float dot3(Vec3 a, Vec3 b) noexcept
        {
            const long double x = static_cast<long double>(a.x());
            const long double y = static_cast<long double>(a.y());
            const long double z = static_cast<long double>(a.z());
            const long double sum = x * b.x() + y * b.y() + z * b.z();
            return static_cast<float>(sum);
        }

        static Vec3 cross3(Vec3 a, Vec3 b) noexcept
        {
            const long double ax = a.x(), ay = a.y(), az = a.z();
            const long double bx = b.x(), by = b.y(), bz = b.z();
            return Vec3{ static_cast<float>(ay * bz - az * by),
                         static_cast<float>(az * bx - ax * bz),
                         static_cast<float>(ax * by - ay * bx) };
        }

        static float length3(Vec3 a) noexcept
        {
            const long double sq = static_cast<long double>(a.x()) * a.x()
                                   + static_cast<long double>(a.y()) * a.y()
                                   + static_cast<long double>(a.z()) * a.z();
            return static_cast<float>(std::sqrt(sq));
        }

        static Vec3 normalize3(Vec3 a) noexcept
        {
            const long double len = std::sqrt(static_cast<long double>(a.x()) * a.x()
                                              + static_cast<long double>(a.y()) * a.y()
                                              + static_cast<long double>(a.z()) * a.z());
            return Vec3{ static_cast<float>(a.x() / len), static_cast<float>(a.y() / len),
                         static_cast<float>(a.z() / len) };
        }

        static float angle_between3(Vec3 a, Vec3 b) noexcept
        {
            const long double la = std::sqrt(static_cast<long double>(a.x()) * a.x()
                                             + static_cast<long double>(a.y()) * a.y()
                                             + static_cast<long double>(a.z()) * a.z());
            const long double lb = std::sqrt(static_cast<long double>(b.x()) * b.x()
                                             + static_cast<long double>(b.y()) * b.y()
                                             + static_cast<long double>(b.z()) * b.z());
            long double cosine = (static_cast<long double>(a.x()) * b.x() + static_cast<long double>(a.y()) * b.y()
                                  + static_cast<long double>(a.z()) * b.z())
                                 / (la * lb);
            cosine = std::max(-1.0L, std::min(1.0L, cosine));
            return static_cast<float>(std::acos(cosine));
        }

        static float signed_angle_2d(Vec2 from, Vec2 to) noexcept
        {
            const long double cross = static_cast<long double>(from.x()) * to.y()
                                      - static_cast<long double>(from.y()) * to.x();
            const long double dot = static_cast<long double>(from.x()) * to.x()
                                    + static_cast<long double>(from.y()) * to.y();
            return static_cast<float>(std::atan2(cross, dot));
        }

        // Duff 风格的切基构造（本实现按"取最不对齐坐标轴"路线独立计算）
        static void orthonormal_basis3(Vec3 normal, Vec3& tangent, Vec3& bitangent) noexcept
        {
            const Vec3        unit = normalize3(normal);
            const long double ax = std::fabs(static_cast<long double>(unit.x()));
            const long double ay = std::fabs(static_cast<long double>(unit.y()));
            const long double az = std::fabs(static_cast<long double>(unit.z()));
            Vec3              helper;
            if (ax <= ay && ax <= az)
            {
                helper = Vec3{ 1.0f, 0.0f, 0.0f };
            }
            else if (ay <= az)
            {
                helper = Vec3{ 0.0f, 1.0f, 0.0f };
            }
            else
            {
                helper = Vec3{ 0.0f, 0.0f, 1.0f };
            }
            tangent   = normalize3(cross3(helper, unit));
            bitangent = normalize3(cross3(unit, tangent));
        }

        // ------------------------------------------------------------ 矩阵（long double 循环实现）
        static Mat3 mat3_mul(Mat3 a, Mat3 b) noexcept
        {
            float out[9] = {};
            for (std::size_t row = 0; row < 3; ++row)
            {
                for (std::size_t col = 0; col < 3; ++col)
                {
                    long double sum = 0.0L;
                    for (std::size_t k = 0; k < 3; ++k)
                    {
                        sum += static_cast<long double>(a(row, k)) * static_cast<long double>(b(k, col));
                    }
                    out[row * 3 + col] = static_cast<float>(sum);
                }
            }
            return Mat3{ out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8] };
        }

        static Mat4 mat4_mul(Mat4 a, Mat4 b) noexcept
        {
            float out[16] = {};
            for (std::size_t row = 0; row < 4; ++row)
            {
                for (std::size_t col = 0; col < 4; ++col)
                {
                    long double sum = 0.0L;
                    for (std::size_t k = 0; k < 4; ++k)
                    {
                        sum += static_cast<long double>(a(row, k)) * static_cast<long double>(b(k, col));
                    }
                    out[row * 4 + col] = static_cast<float>(sum);
                }
            }
            return Mat4{ out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8], out[9], out[10],
                         out[11], out[12], out[13], out[14], out[15] };
        }

        static Mat4d mat4d_mul(Mat4d a, Mat4d b) noexcept
        {
            long double out[16] = {};
            for (std::size_t row = 0; row < 4; ++row)
            {
                for (std::size_t col = 0; col < 4; ++col)
                {
                    long double sum = 0.0L;
                    for (std::size_t k = 0; k < 4; ++k)
                    {
                        sum += static_cast<long double>(a(row, k)) * static_cast<long double>(b(k, col));
                    }
                    out[row * 4 + col] = sum;
                }
            }
            return Mat4d{ static_cast<double>(out[0]), static_cast<double>(out[1]), static_cast<double>(out[2]),
                          static_cast<double>(out[3]), static_cast<double>(out[4]), static_cast<double>(out[5]),
                          static_cast<double>(out[6]), static_cast<double>(out[7]), static_cast<double>(out[8]),
                          static_cast<double>(out[9]), static_cast<double>(out[10]), static_cast<double>(out[11]),
                          static_cast<double>(out[12]), static_cast<double>(out[13]), static_cast<double>(out[14]),
                          static_cast<double>(out[15]) };
        }

        static long double det3_ld(const long double m[9]) noexcept
        {
            return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6])
                   + m[2] * (m[3] * m[7] - m[4] * m[6]);
        }

        static long double det4_ld(const long double m[16]) noexcept
        {
            // 沿第一行做 Laplace 展开，每个 3x3 余子式由 det3_ld 计算
            long double total = 0.0L;
            for (std::size_t col = 0; col < 4; ++col)
            {
                long double minor[9] = {};
                for (std::size_t row = 1; row < 4; ++row)
                {
                    std::size_t target = 0;
                    for (std::size_t k = 0; k < 4; ++k)
                    {
                        if (k == col)
                        {
                            continue;
                        }
                        minor[(row - 1) * 3 + target] = m[row * 4 + k];
                        ++target;
                    }
                }
                const long double term = m[col] * det3_ld(minor);
                total += (col % 2 == 0) ? term : -term;
            }
            return total;
        }

        static float mat4_determinant(Mat4 m) noexcept
        {
            long double values[16];
            for (std::size_t index = 0; index < 16; ++index)
            {
                values[index] = m.data()[index];
            }
            return static_cast<float>(det4_ld(values));
        }

        // 通用 4x4 求逆：伴随矩阵 / 行列式（与仿射快路径无关，可逆性由行列式相对判据判定）
        static bool mat4_invert(Mat4 m, Mat4& out) noexcept
        {
            long double values[16];
            long double row_max[4] = { 0.0L, 0.0L, 0.0L, 0.0L };
            for (std::size_t row = 0; row < 4; ++row)
            {
                for (std::size_t col = 0; col < 4; ++col)
                {
                    const long double value = m(row, col);
                    values[row * 4 + col] = value;
                    row_max[row] = std::max(row_max[row], std::fabs(value));
                }
            }
            const long double det = det4_ld(values);
            const long double scale = row_max[0] * row_max[1] * row_max[2] * row_max[3];
            if (!(std::fabs(det) > 1.0e-6L * scale) || !(scale > 0.0L))
            {
                return false;
            }

            float inverse[16] = {};
            for (std::size_t row = 0; row < 4; ++row)
            {
                for (std::size_t col = 0; col < 4; ++col)
                {
                    long double minor[9] = {};
                    std::size_t write = 0;
                    for (std::size_t r = 0; r < 4; ++r)
                    {
                        if (r == col)
                        {
                            continue;
                        }
                        for (std::size_t c = 0; c < 4; ++c)
                        {
                            if (c == row)
                            {
                                continue;
                            }
                            minor[write++] = values[r * 4 + c];
                        }
                    }
                    const long double cofactor = ((row + col) % 2 == 0) ? det3_ld(minor) : -det3_ld(minor);
                    // 伴随矩阵的转置位置：inverse(row, col) = cofactor(col, row) / det
                    inverse[row * 4 + col] = static_cast<float>(cofactor / det);
                }
            }
            out = Mat4{ inverse[0], inverse[1], inverse[2], inverse[3], inverse[4], inverse[5], inverse[6],
                        inverse[7], inverse[8], inverse[9], inverse[10], inverse[11], inverse[12], inverse[13],
                        inverse[14], inverse[15] };
            return true;
        }

        static Mat3 mat3_invert(Mat3 m) noexcept
        {
            long double v[9];
            for (std::size_t index = 0; index < 9; ++index)
            {
                v[index] = m.data()[index];
            }
            const long double det = det3_ld(v);
            const long double inv = 1.0L / det;
            return Mat3{ static_cast<float>((v[4] * v[8] - v[5] * v[7]) * inv),
                         static_cast<float>((v[2] * v[7] - v[1] * v[8]) * inv),
                         static_cast<float>((v[1] * v[5] - v[2] * v[4]) * inv),
                         static_cast<float>((v[5] * v[6] - v[3] * v[8]) * inv),
                         static_cast<float>((v[0] * v[8] - v[2] * v[6]) * inv),
                         static_cast<float>((v[2] * v[3] - v[0] * v[5]) * inv),
                         static_cast<float>((v[3] * v[7] - v[4] * v[6]) * inv),
                         static_cast<float>((v[1] * v[6] - v[0] * v[7]) * inv),
                         static_cast<float>((v[0] * v[4] - v[1] * v[3]) * inv) };
        }

        static Mat4 translation4(Vec3 offset) noexcept
        {
            Mat4 result = Mat4::identity();
            result(0, 3) = offset.x();
            result(1, 3) = offset.y();
            result(2, 3) = offset.z();
            return result;
        }

        static Mat4 scaling4(Vec3 scale) noexcept
        {
            Mat4 result{};
            result(0, 0) = scale.x();
            result(1, 1) = scale.y();
            result(2, 2) = scale.z();
            result(3, 3) = 1.0f;
            return result;
        }

        static Mat4 rotation_z4(float radians) noexcept
        {
            const long double c = std::cos(static_cast<long double>(radians));
            const long double s = std::sin(static_cast<long double>(radians));
            Mat4              result = Mat4::identity();
            result(0, 0) = static_cast<float>(c);
            result(0, 1) = static_cast<float>(-s);
            result(1, 0) = static_cast<float>(s);
            result(1, 1) = static_cast<float>(c);
            return result;
        }

        // 法线矩阵：线性部分 3x3 的逆转置
        static Mat3 normal_matrix(Mat4 matrix) noexcept
        {
            const Mat3 linear{ matrix(0, 0), matrix(0, 1), matrix(0, 2), matrix(1, 0), matrix(1, 1),
                               matrix(1, 2), matrix(2, 0), matrix(2, 1), matrix(2, 2) };
            const Mat3 inverse = mat3_invert(linear);
            Mat3       transposed{};
            for (std::size_t row = 0; row < 3; ++row)
            {
                for (std::size_t col = 0; col < 3; ++col)
                {
                    transposed(row, col) = inverse(col, row);
                }
            }
            return transposed;
        }

        static Pos3 transform_point(Mat4 matrix, Pos3 point) noexcept
        {
            const long double x = point.x(), y = point.y(), z = point.z();
            const long double w = matrix(3, 0) * x + matrix(3, 1) * y + matrix(3, 2) * z + matrix(3, 3);
            const long double px = matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2) * z + matrix(0, 3);
            const long double py = matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2) * z + matrix(1, 3);
            const long double pz = matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2) * z + matrix(2, 3);
            return Pos3{ static_cast<float>(px / w), static_cast<float>(py / w), static_cast<float>(pz / w) };
        }

        static Vec3 transform_direction(Mat4 matrix, Vec3 direction) noexcept
        {
            const long double x = direction.x(), y = direction.y(), z = direction.z();
            return Vec3{ static_cast<float>(matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2) * z),
                         static_cast<float>(matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2) * z),
                         static_cast<float>(matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2) * z) };
        }

        static Vec4 transform_homogeneous(Mat4 matrix, Vec4 vector) noexcept
        {
            float out[4] = {};
            for (std::size_t row = 0; row < 4; ++row)
            {
                long double sum = 0.0L;
                for (std::size_t col = 0; col < 4; ++col)
                {
                    sum += static_cast<long double>(matrix(row, col)) * static_cast<long double>(vector[col]);
                }
                out[row] = static_cast<float>(sum);
            }
            return Vec4{ out[0], out[1], out[2], out[3] };
        }

        static float plane_signed_distance(PlanePN plane, Pos3 point) noexcept
        {
            const long double nx = plane.normal.x(), ny = plane.normal.y(), nz = plane.normal.z();
            const long double length = std::sqrt(nx * nx + ny * ny + nz * nz);
            const long double value = nx * (point.x() - plane.point.x()) + ny * (point.y() - plane.point.y())
                                      + nz * (point.z() - plane.point.z());
            return static_cast<float>(value / length);
        }

        // ------------------------------------------------------------ 四元数
        static Quat qmul(Quat a, Quat b) noexcept
        {
            const long double ax = a.x(), ay = a.y(), az = a.z(), aw = a.w();
            const long double bx = b.x(), by = b.y(), bz = b.z(), bw = b.w();
            return Quat{ static_cast<float>(aw * bx + ax * bw + ay * bz - az * by),
                         static_cast<float>(aw * by - ax * bz + ay * bw + az * bx),
                         static_cast<float>(aw * bz + ax * by - ay * bx + az * bw),
                         static_cast<float>(aw * bw - ax * bx - ay * by - az * bz) };
        }

        static Quat qconj(Quat q) noexcept
        {
            return Quat{ -q.x(), -q.y(), -q.z(), q.w() };
        }

        static Mat3 qmat3(Quat q) noexcept
        {
            const long double x = q.x(), y = q.y(), z = q.z(), w = q.w();
            return Mat3{ static_cast<float>(1 - 2 * (y * y + z * z)), static_cast<float>(2 * (x * y - z * w)),
                         static_cast<float>(2 * (x * z + y * w)),
                         static_cast<float>(2 * (x * y + z * w)), static_cast<float>(1 - 2 * (x * x + z * z)),
                         static_cast<float>(2 * (y * z - x * w)),
                         static_cast<float>(2 * (x * z - y * w)), static_cast<float>(2 * (y * z + x * w)),
                         static_cast<float>(1 - 2 * (x * x + y * y)) };
        }

        static Vec3 qrotate(Quat q, Vec3 v) noexcept
        {
            const Mat3        matrix = qmat3(q);
            const long double x = v.x(), y = v.y(), z = v.z();
            return Vec3{ static_cast<float>(matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2) * z),
                         static_cast<float>(matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2) * z),
                         static_cast<float>(matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2) * z) };
        }

        static Quat q_from_axis_angle(Vec3 axis, float radians) noexcept
        {
            const Vec3        unit = normalize3(axis);
            const long double half = static_cast<long double>(radians) * 0.5L;
            const long double s = std::sin(half), c = std::cos(half);
            return Quat{ static_cast<float>(unit.x() * s), static_cast<float>(unit.y() * s),
                         static_cast<float>(unit.z() * s), static_cast<float>(c) };
        }

        // 三个轴角四元数连乘（与库内半角直接展开不同路）
        static Quat q_from_euler_xyz(float x, float y, float z) noexcept
        {
            const Quat qx = q_from_axis_angle(Vec3{ 1.0f, 0.0f, 0.0f }, x);
            const Quat qy = q_from_axis_angle(Vec3{ 0.0f, 1.0f, 0.0f }, y);
            const Quat qz = q_from_axis_angle(Vec3{ 0.0f, 0.0f, 1.0f }, z);
            return qmul(qz, qmul(qy, qx));
        }

        static Quat q_from_to(Vec3 from, Vec3 to) noexcept
        {
            const Vec3        a = normalize3(from);
            const Vec3        b = normalize3(to);
            const long double cosine = std::max(
                -1.0L, std::min(1.0L, static_cast<long double>(dot3(a, b))));
            if (cosine > 1.0L - 1.0e-12L)
            {
                return Quat::identity();
            }
            if (cosine < -1.0L + 1.0e-12L)
            {
                const long double ax = std::fabs(static_cast<long double>(a.x()));
                const long double ay = std::fabs(static_cast<long double>(a.y()));
                const long double az = std::fabs(static_cast<long double>(a.z()));
                Vec3              helper;
                if (ax <= ay && ax <= az)
                {
                    helper = Vec3{ 1.0f, 0.0f, 0.0f };
                }
                else if (ay <= az)
                {
                    helper = Vec3{ 0.0f, 1.0f, 0.0f };
                }
                else
                {
                    helper = Vec3{ 0.0f, 0.0f, 1.0f };
                }
                const Vec3 axis = normalize3(cross3(a, helper));
                return Quat{ axis.x(), axis.y(), axis.z(), 0.0f };
            }
            // 未单位化形式 q = (a × b, 1 + a·b)，再整体单位化
            const Vec3        axis = cross3(a, b);
            const long double w = 1.0L + cosine;
            const long double length =
                std::sqrt(static_cast<long double>(axis.x()) * axis.x() + static_cast<long double>(axis.y()) * axis.y()
                          + static_cast<long double>(axis.z()) * axis.z() + w * w);
            return Quat{ static_cast<float>(axis.x() / length), static_cast<float>(axis.y() / length),
                         static_cast<float>(axis.z() / length), static_cast<float>(w / length) };
        }

        static Quat q_slerp(Quat a, Quat b, float t) noexcept
        {
            long double ax = a.x(), ay = a.y(), az = a.z(), aw = a.w();
            long double bx = b.x(), by = b.y(), bz = b.z(), bw = b.w();
            long double cosine = ax * bx + ay * by + az * bz + aw * bw;
            if (cosine < 0.0L)
            {
                cosine = -cosine;
                bx = -bx;
                by = -by;
                bz = -bz;
                bw = -bw;
            }
            if (cosine > 1.0L - 1.0e-12L)
            {
                const long double weight = static_cast<long double>(t);
                long double rx = ax + (bx - ax) * weight, ry = ay + (by - ay) * weight;
                long double rz = az + (bz - az) * weight, rw = aw + (bw - aw) * weight;
                const long double len = std::sqrt(rx * rx + ry * ry + rz * rz + rw * rw);
                rx /= len; ry /= len; rz /= len; rw /= len;
                return Quat{ static_cast<float>(rx), static_cast<float>(ry), static_cast<float>(rz),
                             static_cast<float>(rw) };
            }
            const long double angle = std::acos(std::max(-1.0L, std::min(1.0L, cosine)));
            const long double sine  = std::sin(angle);
            const long double wa = std::sin((1.0L - t) * angle) / sine;
            const long double wb = std::sin(t * angle) / sine;
            return Quat{ static_cast<float>(wa * ax + wb * bx), static_cast<float>(wa * ay + wb * by),
                         static_cast<float>(wa * az + wb * bz), static_cast<float>(wa * aw + wb * bw) };
        }

        static Quat q_exp(Quat q) noexcept
        {
            const long double x = q.x(), y = q.y(), z = q.z(), w = q.w();
            const long double imaginary = std::sqrt(x * x + y * y + z * z);
            const long double scale = std::exp(w);
            if (imaginary == 0.0L)
            {
                return Quat{ 0.0f, 0.0f, 0.0f, static_cast<float>(scale) };
            }
            const long double factor = scale * std::sin(imaginary) / imaginary;
            return Quat{ static_cast<float>(x * factor), static_cast<float>(y * factor),
                         static_cast<float>(z * factor), static_cast<float>(scale * std::cos(imaginary)) };
        }

        static Quat q_log(Quat q) noexcept
        {
            const long double x = q.x(), y = q.y(), z = q.z(), w = q.w();
            const long double imaginary = std::sqrt(x * x + y * y + z * z);
            const long double angle = std::atan2(imaginary, w);
            if (imaginary == 0.0L)
            {
                return Quat{ 0.0f, 0.0f, 0.0f, 0.0f };
            }
            const long double factor = angle / imaginary;
            return Quat{ static_cast<float>(x * factor), static_cast<float>(y * factor),
                         static_cast<float>(z * factor), 0.0f };
        }

        // ------------------------------------------------------------ 标架
        static Pos3 coord_to_parent(const Coordinate& frame, Pos3 local) noexcept
        {
            const Vec3        rotated = qrotate(frame.orientation(), Vec3{ local.x(), local.y(), local.z() });
            const long double ox = frame.origin().x(), oy = frame.origin().y(), oz = frame.origin().z();
            return Pos3{ static_cast<float>(ox + rotated.x()), static_cast<float>(oy + rotated.y()),
                         static_cast<float>(oz + rotated.z()) };
        }

        static Vec3 coord_to_parent_dir(const Coordinate& frame, Vec3 local) noexcept
        {
            return qrotate(frame.orientation(), local);
        }

        static Pos3 coord_to_local(const Coordinate& frame, Pos3 parent) noexcept
        {
            const long double dx = parent.x() - frame.origin().x();
            const long double dy = parent.y() - frame.origin().y();
            const long double dz = parent.z() - frame.origin().z();
            const Vec3        rotated =
                qrotate(qconj(frame.orientation()), Vec3{ static_cast<float>(dx), static_cast<float>(dy),
                                                          static_cast<float>(dz) });
            return Pos3{ rotated.x(), rotated.y(), rotated.z() };
        }

        static Coordinate coord_compose(const Coordinate& lhs, const Coordinate& rhs) noexcept
        {
            const Pos3 origin = coord_to_parent(lhs, rhs.origin());
            return Coordinate{ origin, qmul(lhs.orientation(), rhs.orientation()) };
        }

        // ------------------------------------------------------------ 图元
        static float triangle3_area(const Tri3& triangle) noexcept
        {
            const long double abx = triangle.vertex_b.x() - triangle.vertex_a.x();
            const long double aby = triangle.vertex_b.y() - triangle.vertex_a.y();
            const long double abz = triangle.vertex_b.z() - triangle.vertex_a.z();
            const long double acx = triangle.vertex_c.x() - triangle.vertex_a.x();
            const long double acy = triangle.vertex_c.y() - triangle.vertex_a.y();
            const long double acz = triangle.vertex_c.z() - triangle.vertex_a.z();
            const long double cx = aby * acz - abz * acy;
            const long double cy = abz * acx - abx * acz;
            const long double cz = abx * acy - aby * acx;
            return static_cast<float>(0.5L * std::sqrt(cx * cx + cy * cy + cz * cz));
        }

        // 最近点：参数化 p(a, b) = a + s·ab + t·ac 上的凸二次最小化（对 (s, t) 做坐标下降 / 投影梯度，
        // 独立于库内的"顶点 / 边 / 面区域分解"实现）
        static Pos3 triangle3_closest_point(const Tri3& triangle, Pos3 point) noexcept
        {
            const long double ax = triangle.vertex_a.x(), ay = triangle.vertex_a.y(), az = triangle.vertex_a.z();
            const long double e0x = triangle.vertex_b.x() - ax, e0y = triangle.vertex_b.y() - ay,
                              e0z = triangle.vertex_b.z() - az;
            const long double e1x = triangle.vertex_c.x() - ax, e1y = triangle.vertex_c.y() - ay,
                              e1z = triangle.vertex_c.z() - az;
            const long double dx = point.x() - ax, dy = point.y() - ay, dz = point.z() - az;

            const long double a = e0x * e0x + e0y * e0y + e0z * e0z;
            const long double b = e0x * e1x + e0y * e1y + e0z * e1z;
            const long double c = e1x * e1x + e1y * e1y + e1z * e1z;
            const long double d = e0x * dx + e0y * dy + e0z * dz;
            const long double e = e1x * dx + e1y * dy + e1z * dz;

            // 候选集合：顶点 A / B / C + 三条边上的精确一维最小点；内部点由无约束解给出。
            // 该枚举式实现独立于库内按 Voronoi 区域分类的实现。
            auto squared_at = [dx, dy, dz, e0x, e0y, e0z, e1x, e1y, e1z](long double s, long double t) noexcept {
                const long double rx = s * e0x + t * e1x - dx;
                const long double ry = s * e0y + t * e1y - dy;
                const long double rz = s * e0z + t * e1z - dz;
                return rx * rx + ry * ry + rz * rz;
            };
            long double best_s = 0.0L, best_t = 0.0L;
            long double best = squared_at(0.0L, 0.0L);
            const auto consider = [&best, &best_s, &best_t, &squared_at](long double s, long double t) noexcept {
                const long double value = squared_at(s, t);
                if (value < best)
                {
                    best = value;
                    best_s = s;
                    best_t = t;
                }
            };
            // 顶点 B / C
            consider(1.0L, 0.0L);
            consider(0.0L, 1.0L);
            // 边 AB（t = 0）与边 AC（s = 0）
            if (a > 0.0L)
            {
                consider(std::max(0.0L, std::min(1.0L, d / a)), 0.0L);
            }
            if (c > 0.0L)
            {
                consider(0.0L, std::max(0.0L, std::min(1.0L, e / c)));
            }
            // 边 BC（s + t = 1）
            {
                const long double denominator_edge = a + c - 2.0L * b;
                if (std::fabs(denominator_edge) > 1.0e-30L)
                {
                    const long double s_edge =
                        std::max(0.0L, std::min(1.0L, (c - b + d - e) / denominator_edge));
                    consider(s_edge, 1.0L - s_edge);
                }
            }
            // 无约束最优解落在三角形内部时直接采用
            const long double denominator = a * c - b * b;
            if (denominator > 1.0e-30L)
            {
                const long double s = (c * d - b * e) / denominator;
                const long double t = (a * e - b * d) / denominator;
                if (s >= 0.0L && t >= 0.0L && s + t <= 1.0L)
                {
                    consider(s, t);
                }
            }
            const long double px = ax + best_s * e0x + best_t * e1x;
            const long double py = ay + best_s * e0y + best_t * e1y;
            const long double pz = az + best_s * e0z + best_t * e1z;
            return Pos3{ static_cast<float>(px), static_cast<float>(py), static_cast<float>(pz) };
        }

        static float triangle3_distance_sq(const Tri3& triangle, Pos3 point) noexcept
        {
            const Pos3        closest = triangle3_closest_point(triangle, point);
            const long double dx = point.x() - closest.x();
            const long double dy = point.y() - closest.y();
            const long double dz = point.z() - closest.z();
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        static float aabb3_distance_sq(const Aabb3MinMax& box, Pos3 point) noexcept
        {
            const long double dx = std::max({ static_cast<long double>(box.min.x() - point.x()), 0.0L,
                                              static_cast<long double>(point.x() - box.max.x()) });
            const long double dy = std::max({ static_cast<long double>(box.min.y() - point.y()), 0.0L,
                                              static_cast<long double>(point.y() - box.max.y()) });
            const long double dz = std::max({ static_cast<long double>(box.min.z() - point.z()), 0.0L,
                                              static_cast<long double>(point.z() - box.max.z()) });
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        static bool obb3_contains(const Obb3Axes& obb, Pos3 point) noexcept
        {
            const long double dx = point.x() - obb.center.x();
            const long double dy = point.y() - obb.center.y();
            const long double dz = point.z() - obb.center.z();
            const long double local_x = dx * obb.axis_x.x() + dy * obb.axis_x.y() + dz * obb.axis_x.z();
            const long double local_y = dx * obb.axis_y.x() + dy * obb.axis_y.y() + dz * obb.axis_y.z();
            const long double local_z = dx * obb.axis_z.x() + dy * obb.axis_z.y() + dz * obb.axis_z.z();
            const long double ex = std::max({ static_cast<long double>(std::fabs(local_x) - obb.half_extent.x()), 0.0L });
            const long double ey = std::max({ static_cast<long double>(std::fabs(local_y) - obb.half_extent.y()), 0.0L });
            const long double ez = std::max({ static_cast<long double>(std::fabs(local_z) - obb.half_extent.z()), 0.0L });
            const long double distance_sq = ex * ex + ey * ey + ez * ez;
            // contains 的 scale 含入参 point（OBB 点包含口径）
            long double scale = 1.0L;
            const long double values[] = { std::fabs(point.x()), std::fabs(point.y()), std::fabs(point.z()),
                                           std::fabs(obb.center.x()), std::fabs(obb.center.y()),
                                           std::fabs(obb.center.z()), std::fabs(obb.half_extent.x()),
                                           std::fabs(obb.half_extent.y()), std::fabs(obb.half_extent.z()) };
            for (long double value : values)
            {
                scale = std::max(scale, value);
            }
            const long double tol = 1.0e-5L * scale;
            return distance_sq <= tol * tol;
        }

        static float obb3_distance_sq(const Obb3Axes& obb, Pos3 point) noexcept
        {
            const long double dx = point.x() - obb.center.x();
            const long double dy = point.y() - obb.center.y();
            const long double dz = point.z() - obb.center.z();
            const long double local_x = dx * obb.axis_x.x() + dy * obb.axis_x.y() + dz * obb.axis_x.z();
            const long double local_y = dx * obb.axis_y.x() + dy * obb.axis_y.y() + dz * obb.axis_y.z();
            const long double local_z = dx * obb.axis_z.x() + dy * obb.axis_z.y() + dz * obb.axis_z.z();
            const long double ex = std::max({ static_cast<long double>(std::fabs(local_x) - obb.half_extent.x()), 0.0L });
            const long double ey = std::max({ static_cast<long double>(std::fabs(local_y) - obb.half_extent.y()), 0.0L });
            const long double ez = std::max({ static_cast<long double>(std::fabs(local_z) - obb.half_extent.z()), 0.0L });
            return static_cast<float>(ex * ex + ey * ey + ez * ez);
        }

        static float polygon2_area(const std::vector<Pos2>& vertices) noexcept
        {
            long double twice = 0.0L;
            const std::size_t count = vertices.size();
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2& a = vertices[index];
                const Pos2& b = vertices[(index + 1) % count];
                twice += static_cast<long double>(a.x()) * b.y() - static_cast<long double>(b.x()) * a.y();
            }
            return static_cast<float>(std::fabs(twice) * 0.5L);
        }

        static float polygon2_signed_area(const std::vector<Pos2>& vertices) noexcept
        {
            long double twice = 0.0L;
            const std::size_t count = vertices.size();
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2& a = vertices[index];
                const Pos2& b = vertices[(index + 1) % count];
                twice += static_cast<long double>(a.x()) * b.y() - static_cast<long double>(b.x()) * a.y();
            }
            return static_cast<float>(twice * 0.5L);
        }

        static float polygon2_perimeter(const std::vector<Pos2>& vertices) noexcept
        {
            long double total = 0.0L;
            const std::size_t count = vertices.size();
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2& a = vertices[index];
                const Pos2& b = vertices[(index + 1) % count];
                const long double dx = static_cast<long double>(b.x()) - a.x();
                const long double dy = static_cast<long double>(b.y()) - a.y();
                total += std::sqrt(dx * dx + dy * dy);
            }
            return static_cast<float>(total);
        }

        // 奇偶规则：沿 +x 方向射线数穿越次数（独立于库内的实现）
        static bool polygon2_contains(const std::vector<Pos2>& vertices, Pos2 point) noexcept
        {
            bool inside = false;
            const std::size_t count = vertices.size();
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2& a = vertices[index];
                const Pos2& b = vertices[(index + 1) % count];
                const bool crosses = ((a.y() > point.y()) != (b.y() > point.y()));
                if (!crosses)
                {
                    continue;
                }
                const long double denominator = static_cast<long double>(b.y()) - a.y();
                const long double x_intersect = static_cast<long double>(b.x() - a.x())
                                                    * (point.y() - a.y()) / denominator
                                                + a.x();
                if (point.x() < x_intersect)
                {
                    inside = !inside;
                }
            }
            return inside;
        }

        // 立方体视锥 [-1,1]^3（六个面法向指向内部）
        static float cube_frustum_distance_sq(Pos3 point) noexcept
        {
            const long double dx = std::max({ static_cast<long double>(-1.0f - point.x()), 0.0L,
                                              static_cast<long double>(point.x() - 1.0f) });
            const long double dy = std::max({ static_cast<long double>(-1.0f - point.y()), 0.0L,
                                              static_cast<long double>(point.y() - 1.0f) });
            const long double dz = std::max({ static_cast<long double>(-1.0f - point.z()), 0.0L,
                                              static_cast<long double>(point.z() - 1.0f) });
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        static bool cube_frustum_contains(Pos3 point) noexcept
        {
            long double scale = 1.0L;
            scale = std::max(scale, std::fabs(static_cast<long double>(point.x())));
            scale = std::max(scale, std::fabs(static_cast<long double>(point.y())));
            scale = std::max(scale, std::fabs(static_cast<long double>(point.z())));
            const long double tol = 1.0e-5L * scale;
            const long double distance_sq = cube_frustum_distance_sq(point);
            return distance_sq <= tol * tol;
        }

        // 线段 × 线段最近距离：对 A 的参数做黄金分割搜索（凸函数，独立于库内的解析解）
        static float seg2_seg2_distance_sq(Seg2 a, Seg2 b) noexcept
        {
            auto distance_sq_at = [&a, &b](long double t) noexcept {
                const long double px = a.start.x() + t * (a.end.x() - a.start.x());
                const long double py = a.start.y() + t * (a.end.y() - a.start.y());
                // 点到 B 线段的最近点（解析式）
                const long double bx = static_cast<long double>(b.end.x()) - b.start.x();
                const long double by = static_cast<long double>(b.end.y()) - b.start.y();
                const long double denominator = bx * bx + by * by;
                long double       s = 0.0L;
                if (denominator > 0.0L)
                {
                    s = ((px - b.start.x()) * bx + (py - b.start.y()) * by) / denominator;
                    s = std::max(0.0L, std::min(1.0L, s));
                }
                const long double qx = b.start.x() + s * bx;
                const long double qy = b.start.y() + s * by;
                const long double dx = px - qx, dy = py - qy;
                return dx * dx + dy * dy;
            };
            long double low = 0.0L, high = 1.0L;
            const long double ratio = 0.6180339887498949L;
            long double left = high - ratio * (high - low), right = low + ratio * (high - low);
            long double f_left = distance_sq_at(left), f_right = distance_sq_at(right);
            for (int iteration = 0; iteration < 100; ++iteration)
            {
                if (f_left < f_right)
                {
                    high = right;
                    right = left;
                    f_right = f_left;
                    left = high - ratio * (high - low);
                    f_left = distance_sq_at(left);
                }
                else
                {
                    low = left;
                    left = right;
                    f_left = f_right;
                    right = low + ratio * (high - low);
                    f_right = distance_sq_at(right);
                }
            }
            const long double best = std::min({ f_left, f_right, distance_sq_at(0.0L), distance_sq_at(1.0L) });
            return static_cast<float>(best);
        }

        // 线段 × 盒最近距离：同样用黄金分割搜索（凸函数）
        static float seg3_aabb3_distance_sq(Seg3 segment, const Aabb3MinMax& box) noexcept
        {
            auto distance_sq_at = [&segment, &box](long double t) noexcept {
                const Pos3        point{ static_cast<float>(segment.start.x() + t * (segment.end.x() - segment.start.x())),
                                         static_cast<float>(segment.start.y() + t * (segment.end.y() - segment.start.y())),
                                         static_cast<float>(segment.start.z() + t * (segment.end.z() - segment.start.z())) };
                return static_cast<long double>(aabb3_distance_sq(box, point));
            };
            long double low = 0.0L, high = 1.0L;
            const long double ratio = 0.6180339887498949L;
            long double left = high - ratio * (high - low), right = low + ratio * (high - low);
            long double f_left = distance_sq_at(left), f_right = distance_sq_at(right);
            for (int iteration = 0; iteration < 100; ++iteration)
            {
                if (f_left < f_right)
                {
                    high = right;
                    right = left;
                    f_right = f_left;
                    left = high - ratio * (high - low);
                    f_left = distance_sq_at(left);
                }
                else
                {
                    low = left;
                    left = right;
                    f_left = f_right;
                    right = low + ratio * (high - low);
                    f_right = distance_sq_at(right);
                }
            }
            const long double best = std::min({ f_left, f_right, distance_sq_at(0.0L), distance_sq_at(1.0L) });
            return static_cast<float>(best);
        }

        static float sphere3_triangle3_distance_sq(Sphere3 sphere, const Tri3& triangle) noexcept
        {
            const float gap = static_cast<float>(std::sqrt(static_cast<long double>(triangle3_distance_sq(triangle, sphere.center))))
                              - sphere.radius;
            if (!(gap > 0.0f))
            {
                return 0.0f;
            }
            return gap * gap;
        }

        static float aabb3_aabb3_distance_sq(const Aabb3MinMax& a, const Aabb3MinMax& b) noexcept
        {
            const long double dx = std::max({ static_cast<long double>(a.min.x() - b.max.x()),
                                              static_cast<long double>(b.min.x() - a.max.x()), 0.0L });
            const long double dy = std::max({ static_cast<long double>(a.min.y() - b.max.y()),
                                              static_cast<long double>(b.min.y() - a.max.y()), 0.0L });
            const long double dz = std::max({ static_cast<long double>(a.min.z() - b.max.z()),
                                              static_cast<long double>(b.min.z() - a.max.z()), 0.0L });
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        // OBB × OBB 的 15 轴 SAT（按轴矩阵直接投影，与库内逐轴叉积实现不同路）
        static bool obb3_obb3_sat(const Obb3Axes& a, const Obb3Axes& b) noexcept
        {
            const Vec3 axes_a[3] = { a.axis_x, a.axis_y, a.axis_z };
            const Vec3 axes_b[3] = { b.axis_x, b.axis_y, b.axis_z };
            const long double extent_a[3] = { a.half_extent.x(), a.half_extent.y(), a.half_extent.z() };
            const long double extent_b[3] = { b.half_extent.x(), b.half_extent.y(), b.half_extent.z() };
            const long double delta[3] = { static_cast<long double>(b.center.x()) - a.center.x(),
                                           static_cast<long double>(b.center.y()) - a.center.y(),
                                           static_cast<long double>(b.center.z()) - a.center.z() };

            // 相对旋转矩阵 R[i][j] = axes_a[i] · axes_b[j]
            long double rotation[3][3];
            long double abs_rotation[3][3];
            for (int row = 0; row < 3; ++row)
            {
                for (int col = 0; col < 3; ++col)
                {
                    const long double value = static_cast<long double>(axes_a[row].x()) * axes_b[col].x()
                                              + static_cast<long double>(axes_a[row].y()) * axes_b[col].y()
                                              + static_cast<long double>(axes_a[row].z()) * axes_b[col].z();
                    rotation[row][col] = value;
                    abs_rotation[row][col] = std::fabs(value) + 1.0e-6L;   // SAT 的平行轴抖动量
                }
            }
            const long double tolerance = 1.0e-5L
                * std::max({ 1.0L, std::fabs(static_cast<long double>(a.center.x())),
                             std::fabs(static_cast<long double>(b.center.x())),
                             std::fabs(static_cast<long double>(a.center.y())),
                             std::fabs(static_cast<long double>(b.center.y())),
                             std::fabs(static_cast<long double>(a.center.z())),
                             std::fabs(static_cast<long double>(b.center.z())) });

            for (int row = 0; row < 3; ++row)
            {
                const long double distance_axis = std::fabs(delta[0] * axes_a[row].x() + delta[1] * axes_a[row].y()
                                                            + delta[2] * axes_a[row].z());
                const long double radius_a = extent_a[row];
                const long double radius_b = extent_b[0] * abs_rotation[row][0] + extent_b[1] * abs_rotation[row][1]
                                             + extent_b[2] * abs_rotation[row][2];
                if (distance_axis > radius_a + radius_b + tolerance)
                {
                    return false;
                }
            }
            for (int col = 0; col < 3; ++col)
            {
                const long double distance_axis = std::fabs(delta[0] * axes_b[col].x() + delta[1] * axes_b[col].y()
                                                            + delta[2] * axes_b[col].z());
                const long double radius_a = extent_a[0] * abs_rotation[0][col] + extent_a[1] * abs_rotation[1][col]
                                             + extent_a[2] * abs_rotation[2][col];
                const long double radius_b = extent_b[col];
                if (distance_axis > radius_a + radius_b + tolerance)
                {
                    return false;
                }
            }
            // 9 根叉积轴：axis = A_row × B_col，按轴长同一缩放后比较投影区间
            for (int row = 0; row < 3; ++row)
            {
                for (int col = 0; col < 3; ++col)
                {
                    const Vec3 cross_axis{ axes_a[row].y() * axes_b[col].z() - axes_a[row].z() * axes_b[col].y(),
                                           axes_a[row].z() * axes_b[col].x() - axes_a[row].x() * axes_b[col].z(),
                                           axes_a[row].x() * axes_b[col].y() - axes_a[row].y() * axes_b[col].x() };
                    const long double axis_length = std::sqrt(static_cast<long double>(cross_axis.x()) * cross_axis.x()
                                                              + static_cast<long double>(cross_axis.y()) * cross_axis.y()
                                                              + static_cast<long double>(cross_axis.z()) * cross_axis.z());
                    if (axis_length <= 1.0e-6L)
                    {
                        continue;   // 近平行轴已由前 6 根面法向轴覆盖
                    }
                    const long double distance = std::fabs(delta[0] * cross_axis.x() + delta[1] * cross_axis.y()
                                                           + delta[2] * cross_axis.z());
                    long double radius_a = 0.0L, radius_b = 0.0L;
                    for (int index = 0; index < 3; ++index)
                    {
                        radius_a += extent_a[index]
                                    * std::fabs(static_cast<long double>(axes_a[index].x()) * cross_axis.x()
                                                + axes_a[index].y() * cross_axis.y()
                                                + axes_a[index].z() * cross_axis.z());
                        radius_b += extent_b[index]
                                    * std::fabs(static_cast<long double>(axes_b[index].x()) * cross_axis.x()
                                                + axes_b[index].y() * cross_axis.y()
                                                + axes_b[index].z() * cross_axis.z());
                    }
                    if (distance > radius_a + radius_b + tolerance * axis_length)
                    {
                        return false;
                    }
                }
            }
            return true;
        }

        // 射线 × 盒：slab 求交（t_near / t_far 参数区间）
        static bool ray3_aabb3_interval(Ray3 ray, const Aabb3MinMax& box, float& t_near, float& t_far) noexcept
        {
            long double near_t = -std::numeric_limits<long double>::infinity();
            long double far_t = std::numeric_limits<long double>::infinity();
            const long double origin[3] = { ray.origin.x(), ray.origin.y(), ray.origin.z() };
            const long double direction[3] = { ray.direction.x(), ray.direction.y(), ray.direction.z() };
            const long double lower[3] = { box.min.x(), box.min.y(), box.min.z() };
            const long double upper[3] = { box.max.x(), box.max.y(), box.max.z() };
            for (int axis = 0; axis < 3; ++axis)
            {
                if (direction[axis] == 0.0L)
                {
                    if (origin[axis] < lower[axis] || origin[axis] > upper[axis])
                    {
                        return false;
                    }
                    continue;
                }
                const long double t0 = (lower[axis] - origin[axis]) / direction[axis];
                const long double t1 = (upper[axis] - origin[axis]) / direction[axis];
                const long double lo = std::min(t0, t1), hi = std::max(t0, t1);
                near_t = std::max(near_t, lo);
                far_t = std::min(far_t, hi);
            }
            if (far_t < 0.0L)
            {
                return false;
            }
            near_t = std::max(near_t, 0.0L);
            if (!(near_t <= far_t))
            {
                return false;
            }
            t_near = static_cast<float>(near_t);
            t_far = static_cast<float>(far_t);
            return true;
        }

        // ------------------------------------------------------------ 补充：轻量辅助（与上面同精度口径）
        static Mat4 quat_to_mat4(Quat q) noexcept
        {
            const Mat3 rotation = qmat3(q);
            Mat4       result{};
            for (std::size_t row = 0; row < 3; ++row)
            {
                for (std::size_t col = 0; col < 3; ++col)
                {
                    result(row, col) = rotation(row, col);
                }
            }
            result(3, 3) = 1.0f;
            return result;
        }

        static Vec3 mat3_vec(Mat3 m, Vec3 v) noexcept
        {
            const long double x = v.x(), y = v.y(), z = v.z();
            return Vec3{ static_cast<float>(m(0, 0) * x + m(0, 1) * y + m(0, 2) * z),
                         static_cast<float>(m(1, 0) * x + m(1, 1) * y + m(1, 2) * z),
                         static_cast<float>(m(2, 0) * x + m(2, 1) * y + m(2, 2) * z) };
        }

        static Mat3 translation_2d(Vec2 offset) noexcept
        {
            return Mat3{ 1.0f, 0.0f, offset.x(), 0.0f, 1.0f, offset.y(), 0.0f, 0.0f, 1.0f };
        }

        static Mat3 scaling_2d(Vec2 scale) noexcept
        {
            return Mat3{ scale.x(), 0.0f, 0.0f, 0.0f, scale.y(), 0.0f, 0.0f, 0.0f, 1.0f };
        }

        static Mat3 rotation_2d(float radians) noexcept
        {
            const long double c = std::cos(static_cast<long double>(radians));
            const long double s = std::sin(static_cast<long double>(radians));
            return Mat3{ static_cast<float>(c), static_cast<float>(-s), 0.0f,
                         static_cast<float>(s), static_cast<float>(c), 0.0f,
                         0.0f, 0.0f, 1.0f };
        }

        static Pos2 transform_point_2d(Mat3 matrix, Pos2 point) noexcept
        {
            const long double x = point.x(), y = point.y();
            const long double w = matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2);
            const long double px = matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2);
            const long double py = matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2);
            return Pos2{ static_cast<float>(px / w), static_cast<float>(py / w) };
        }

        static Vec2 transform_direction_2d(Mat3 matrix, Vec2 direction) noexcept
        {
            const long double x = direction.x(), y = direction.y();
            return Vec2{ static_cast<float>(matrix(0, 0) * x + matrix(0, 1) * y),
                         static_cast<float>(matrix(1, 0) * x + matrix(1, 1) * y) };
        }

        static float quat_dot(Quat a, Quat b) noexcept
        {
            long double sum = 0.0L;
            for (std::size_t index = 0; index < 4; ++index)
            {
                sum += static_cast<long double>(a[index]) * static_cast<long double>(b[index]);
            }
            return static_cast<float>(sum);
        }

        static float dist_pos2(Pos2 a, Pos2 b) noexcept
        {
            const long double dx = static_cast<long double>(b.x()) - a.x();
            const long double dy = static_cast<long double>(b.y()) - a.y();
            return static_cast<float>(std::sqrt(dx * dx + dy * dy));
        }

        static float dist_pos3(Pos3 a, Pos3 b) noexcept
        {
            const long double dx = static_cast<long double>(b.x()) - a.x();
            const long double dy = static_cast<long double>(b.y()) - a.y();
            const long double dz = static_cast<long double>(b.z()) - a.z();
            return static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
        }

        static Pos3 lerp_pos3(Pos3 a, Pos3 b, float t) noexcept
        {
            const long double weight = t;
            return Pos3{ static_cast<float>(a.x() + (static_cast<long double>(b.x()) - a.x()) * weight),
                         static_cast<float>(a.y() + (static_cast<long double>(b.y()) - a.y()) * weight),
                         static_cast<float>(a.z() + (static_cast<long double>(b.z()) - a.z()) * weight) };
        }

        static float circle2_distance_sq(Circle2 circle, Pos2 point) noexcept
        {
            const long double dx = static_cast<long double>(point.x()) - circle.center.x();
            const long double dy = static_cast<long double>(point.y()) - circle.center.y();
            const long double gap = std::sqrt(dx * dx + dy * dy) - circle.radius;
            return static_cast<float>(gap * gap);
        }

        static float sphere3_distance_sq(Sphere3 sphere, Pos3 point) noexcept
        {
            const long double dx = static_cast<long double>(point.x()) - sphere.center.x();
            const long double dy = static_cast<long double>(point.y()) - sphere.center.y();
            const long double dz = static_cast<long double>(point.z()) - sphere.center.z();
            const long double gap = std::sqrt(dx * dx + dy * dy + dz * dz) - sphere.radius;
            return static_cast<float>(gap * gap);
        }
    };
} // namespace ID::Bench
