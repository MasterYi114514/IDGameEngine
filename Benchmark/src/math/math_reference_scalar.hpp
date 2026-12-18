#pragma once

/**
 *  `math.scalar` 域的**独立参考实现**（只服务本域；`math.simd` 域有自己的一份）。
 *
 *  独立性约束（`skills/benchmark/references/methodology.md` 第三部分、`skills/id-math/SKILL.md` 第 7 节）：
 *  - 不调用 `IDMath` 的任何运算入口，只读取图元数据载体的字段与分量，数值全部在本文件内重算；
 *  - 运算路径与被测实现、也与 `math.simd` 的参考实现不同：本实现用 `double` 累加、用
 *    **显式展开的矩阵乘**、用**带主元的高斯消元**求 4x4 逆、用**解析线段-线段最近点**、
 *    用**Voronoi 区域分类**做三角形最近点、用**Gottschalk 相对旋转矩阵**形式做 OBB SAT。
 *    被测的标量路径是 float 标量手写实现，两条路径没有共享代码。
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
    struct MathScalarReference
    {
        using Vec2 = ID::Math::Vec2;
        using Vec3 = ID::Math::Vec3;
        using Vec4 = ID::Math::Vec4;
        using Mat3 = ID::Math::Mat3;
        using Mat4 = ID::Math::Mat4;
        using Mat4d = ID::Math::Mat4d;
        using Quat = ID::Math::Quat;
        using Pos2 = ID::Math::Geometry2D::Position;
        using Pos3 = ID::Math::Geometry3D::Position;
        using Coordinate = ID::Math::Geometry3D::Coordinate;
        using Seg2 = ID::Math::Geometry2D::Segment<ID::Math::Geometry2D::SegmentDataStructure::TwoPoints>;
        using Seg3 = ID::Math::Geometry3D::Segment<ID::Math::Geometry3D::SegmentDataStructure::TwoPoints>;
        using Aabb3MinMax = ID::Math::Geometry3D::AABB<ID::Math::Geometry3D::AABBDataStructure::MinMax>;
        using Obb3Axes = ID::Math::Geometry3D::OBB<ID::Math::Geometry3D::OBBDataStructure::CenterAndAxes>;
        using Tri3 = ID::Math::Geometry3D::Triangle<ID::Math::Geometry3D::TriangleDataStructure::ThreePoints>;
        using PlanePN = ID::Math::Geometry3D::Plane<ID::Math::Geometry3D::PlaneDataStructure::PointAndNormal>;
        using Sphere3 = ID::Math::Geometry3D::Sphere;
        using Ray3 = ID::Math::Geometry3D::Ray;

        static constexpr double kPiD = 3.1415926535897931159979634685441851616;

        // ------------------------------------------------------------ 标量
        static float degrees_to_radians(float degrees) noexcept
        {
            return static_cast<float>(static_cast<double>(degrees) * (kPiD / 180.0));
        }

        static float radians_to_degrees(float radians) noexcept
        {
            return static_cast<float>(static_cast<double>(radians) * (180.0 / kPiD));
        }

        // 折回：先用 floor(x / 2π) 求周期序号，再回到 [-π, π)；极大有限输入经 double 中间量检测后返回 NaN
        static float wrap_angle(float radians) noexcept
        {
            const double value = static_cast<double>(radians);
            if (!std::isfinite(value))
            {
                return std::numeric_limits<float>::quiet_NaN();
            }
            const double period = 2.0 * kPiD;
            double       shifted = value - period * std::floor((value + kPiD) / period);
            if (shifted >= kPiD)
            {
                shifted -= period;
            }
            if (shifted < -kPiD)
            {
                shifted += period;
            }
            if (!(shifted >= -kPiD && shifted < kPiD))
            {
                return std::numeric_limits<float>::quiet_NaN();
            }
            return static_cast<float>(shifted);
        }

        // ------------------------------------------------------------ 向量
        static float dot3(Vec3 a, Vec3 b) noexcept
        {
            const double sum = static_cast<double>(a.x()) * b.x() + static_cast<double>(a.y()) * b.y()
                               + static_cast<double>(a.z()) * b.z();
            return static_cast<float>(sum);
        }

        static Vec3 cross3(Vec3 a, Vec3 b) noexcept
        {
            const double ax = a.x(), ay = a.y(), az = a.z();
            const double bx = b.x(), by = b.y(), bz = b.z();
            return Vec3{ static_cast<float>(ay * bz - az * by), static_cast<float>(az * bx - ax * bz),
                         static_cast<float>(ax * by - ay * bx) };
        }

        static float length3(Vec3 a) noexcept
        {
            const double x = a.x(), y = a.y(), z = a.z();
            return static_cast<float>(std::sqrt(x * x + y * y + z * z));
        }

        static Vec3 normalize3(Vec3 a) noexcept
        {
            const double x = a.x(), y = a.y(), z = a.z();
            const double length = std::sqrt(x * x + y * y + z * z);
            return Vec3{ static_cast<float>(x / length), static_cast<float>(y / length),
                         static_cast<float>(z / length) };
        }

        static float angle_between3(Vec3 a, Vec3 b) noexcept
        {
            const double ax = a.x(), ay = a.y(), az = a.z();
            const double bx = b.x(), by = b.y(), bz = b.z();
            const double la = std::sqrt(ax * ax + ay * ay + az * az);
            const double lb = std::sqrt(bx * bx + by * by + bz * bz);
            double       cosine = (ax * bx + ay * by + az * bz) / (la * lb);
            cosine = cosine > 1.0 ? 1.0 : (cosine < -1.0 ? -1.0 : cosine);
            return static_cast<float>(std::acos(cosine));
        }

        static float signed_angle_2d(Vec2 from, Vec2 to) noexcept
        {
            const double fx = from.x(), fy = from.y(), tx = to.x(), ty = to.y();
            return static_cast<float>(std::atan2(fx * ty - fy * tx, fx * tx + fy * ty));
        }

        // 正交基：先按法向的主分量选参考轴再叉积（与 simd 域的参考实现同为独立构造，不作被测路径对照）
        static void orthonormal_basis3(Vec3 normal, Vec3& tangent, Vec3& bitangent) noexcept
        {
            const Vec3   unit = normalize3(normal);
            const double ax = std::fabs(static_cast<double>(unit.x()));
            const double ay = std::fabs(static_cast<double>(unit.y()));
            const double az = std::fabs(static_cast<double>(unit.z()));
            Vec3         helper;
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

        // ------------------------------------------------------------ 矩阵（double 累加 + 显式展开）
        static Mat3 mat3_mul(Mat3 a, Mat3 b) noexcept
        {
            float out[9];
            for (std::size_t row = 0; row < 3; ++row)
            {
                const double a0 = a(row, 0), a1 = a(row, 1), a2 = a(row, 2);
                for (std::size_t col = 0; col < 3; ++col)
                {
                    out[row * 3 + col] = static_cast<float>(a0 * b(0, col) + a1 * b(1, col) + a2 * b(2, col));
                }
            }
            return Mat3{ out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8] };
        }

        static Mat4 mat4_mul(Mat4 a, Mat4 b) noexcept
        {
            float out[16];
            for (std::size_t row = 0; row < 4; ++row)
            {
                const double a0 = a(row, 0), a1 = a(row, 1), a2 = a(row, 2), a3 = a(row, 3);
                for (std::size_t col = 0; col < 4; ++col)
                {
                    out[row * 4 + col] =
                        static_cast<float>(a0 * b(0, col) + a1 * b(1, col) + a2 * b(2, col) + a3 * b(3, col));
                }
            }
            return Mat4{ out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8], out[9], out[10],
                         out[11], out[12], out[13], out[14], out[15] };
        }

        static Mat4d mat4d_mul(Mat4d a, Mat4d b) noexcept
        {
            double out[16];
            for (std::size_t row = 0; row < 4; ++row)
            {
                const double a0 = a(row, 0), a1 = a(row, 1), a2 = a(row, 2), a3 = a(row, 3);
                for (std::size_t col = 0; col < 4; ++col)
                {
                    out[row * 4 + col] =
                        a0 * b(0, col) + a1 * b(1, col) + a2 * b(2, col) + a3 * b(3, col);
                }
            }
            return Mat4d{ out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8], out[9], out[10],
                          out[11], out[12], out[13], out[14], out[15] };
        }

        // 用高斯消元（列主元）同时得到行列式与逆；与伴随矩阵法不同路
        static bool gauss_invert(double augmented[4][8], double& determinant) noexcept
        {
            determinant = 1.0;
            for (int pivot = 0; pivot < 4; ++pivot)
            {
                int    best_row = pivot;
                double best     = std::fabs(augmented[pivot][pivot]);
                for (int row = pivot + 1; row < 4; ++row)
                {
                    const double candidate = std::fabs(augmented[row][pivot]);
                    if (candidate > best)
                    {
                        best     = candidate;
                        best_row = row;
                    }
                }
                if (!(best > 0.0))
                {
                    return false;
                }
                if (best_row != pivot)
                {
                    for (int col = 0; col < 8; ++col)
                    {
                        std::swap(augmented[pivot][col], augmented[best_row][col]);
                    }
                    determinant = -determinant;
                }
                const double diagonal = augmented[pivot][pivot];
                determinant *= diagonal;
                for (int col = 0; col < 8; ++col)
                {
                    augmented[pivot][col] /= diagonal;
                }
                for (int row = 0; row < 4; ++row)
                {
                    if (row == pivot)
                    {
                        continue;
                    }
                    const double factor = augmented[row][pivot];
                    if (factor == 0.0)
                    {
                        continue;
                    }
                    for (int col = 0; col < 8; ++col)
                    {
                        augmented[row][col] -= factor * augmented[pivot][col];
                    }
                }
            }
            return true;
        }

        static float mat4_determinant(Mat4 m) noexcept
        {
            double augmented[4][8] = {};
            for (int row = 0; row < 4; ++row)
            {
                for (int col = 0; col < 4; ++col)
                {
                    augmented[row][col] = m(static_cast<std::size_t>(row), static_cast<std::size_t>(col));
                }
                augmented[row][row + 4] = 1.0;
            }
            double determinant = 0.0;
            if (!gauss_invert(augmented, determinant))
            {
                return 0.0f;
            }
            return static_cast<float>(determinant);
        }

        static bool mat4_invert(Mat4 m, Mat4& out) noexcept
        {
            double augmented[4][8] = {};
            double row_max = 0.0;
            for (int row = 0; row < 4; ++row)
            {
                for (int col = 0; col < 4; ++col)
                {
                    const double value = m(static_cast<std::size_t>(row), static_cast<std::size_t>(col));
                    augmented[row][col] = value;
                    row_max             = std::max(row_max, std::fabs(value));
                }
                augmented[row][row + 4] = 1.0;
            }
            double determinant = 0.0;
            if (!gauss_invert(augmented, determinant))
            {
                return false;
            }
            // 可逆性判定：归一化行列式 |det| / max|元素|^4 与库同量级阈值（1e-6）比较
            const double scale = row_max * row_max * row_max * row_max;
            if (!(std::fabs(determinant) > 1.0e-6 * scale) || !(scale > 0.0))
            {
                return false;
            }
            float inverse[16];
            for (int row = 0; row < 4; ++row)
            {
                for (int col = 0; col < 4; ++col)
                {
                    inverse[row * 4 + col] =
                        static_cast<float>(augmented[row][col + 4]);
                }
            }
            out = Mat4{ inverse[0], inverse[1], inverse[2], inverse[3], inverse[4], inverse[5], inverse[6],
                        inverse[7], inverse[8], inverse[9], inverse[10], inverse[11], inverse[12], inverse[13],
                        inverse[14], inverse[15] };
            return true;
        }

        static Mat3 mat3_invert(Mat3 m) noexcept
        {
            const double a00 = m(0, 0), a01 = m(0, 1), a02 = m(0, 2);
            const double a10 = m(1, 0), a11 = m(1, 1), a12 = m(1, 2);
            const double a20 = m(2, 0), a21 = m(2, 1), a22 = m(2, 2);
            const double c00 = a11 * a22 - a12 * a21;
            const double c01 = a12 * a20 - a10 * a22;
            const double c02 = a10 * a21 - a11 * a20;
            const double determinant = a00 * c00 + a01 * c01 + a02 * c02;
            const double inv = 1.0 / determinant;
            return Mat3{ static_cast<float>(c00 * inv), static_cast<float>((a02 * a21 - a01 * a22) * inv),
                         static_cast<float>((a01 * a12 - a02 * a11) * inv),
                         static_cast<float>(c01 * inv), static_cast<float>((a00 * a22 - a02 * a20) * inv),
                         static_cast<float>((a02 * a10 - a00 * a12) * inv),
                         static_cast<float>(c02 * inv), static_cast<float>((a01 * a20 - a00 * a21) * inv),
                         static_cast<float>((a00 * a11 - a01 * a10) * inv) };
        }

        static Mat4 translation4(Vec3 offset) noexcept
        {
            return Mat4{ 1.0f, 0.0f, 0.0f, offset.x(), 0.0f, 1.0f, 0.0f, offset.y(),
                         0.0f, 0.0f, 1.0f, offset.z(), 0.0f, 0.0f, 0.0f, 1.0f };
        }

        static Mat4 scaling4(Vec3 scale) noexcept
        {
            return Mat4{ scale.x(), 0.0f, 0.0f, 0.0f, 0.0f, scale.y(), 0.0f, 0.0f,
                         0.0f, 0.0f, scale.z(), 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
        }

        static Mat4 rotation_z4(float radians) noexcept
        {
            const double c = std::cos(static_cast<double>(radians));
            const double s = std::sin(static_cast<double>(radians));
            return Mat4{ static_cast<float>(c), static_cast<float>(-s), 0.0f, 0.0f,
                         static_cast<float>(s), static_cast<float>(c), 0.0f, 0.0f,
                         0.0f, 0.0f, 1.0f, 0.0f,
                         0.0f, 0.0f, 0.0f, 1.0f };
        }

        static Mat3 normal_matrix(Mat4 matrix) noexcept
        {
            const Mat3 linear{ matrix(0, 0), matrix(0, 1), matrix(0, 2), matrix(1, 0), matrix(1, 1),
                               matrix(1, 2), matrix(2, 0), matrix(2, 1), matrix(2, 2) };
            const Mat3 inverse = mat3_invert(linear);
            return Mat3{ inverse(0, 0), inverse(1, 0), inverse(2, 0), inverse(0, 1), inverse(1, 1),
                         inverse(2, 1), inverse(0, 2), inverse(1, 2), inverse(2, 2) };
        }

        static Pos3 transform_point(Mat4 matrix, Pos3 point) noexcept
        {
            const double x = point.x(), y = point.y(), z = point.z();
            const double w = matrix(3, 0) * x + matrix(3, 1) * y + matrix(3, 2) * z + matrix(3, 3);
            const double px = matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2) * z + matrix(0, 3);
            const double py = matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2) * z + matrix(1, 3);
            const double pz = matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2) * z + matrix(2, 3);
            return Pos3{ static_cast<float>(px / w), static_cast<float>(py / w), static_cast<float>(pz / w) };
        }

        static Vec3 transform_direction(Mat4 matrix, Vec3 direction) noexcept
        {
            const double x = direction.x(), y = direction.y(), z = direction.z();
            return Vec3{ static_cast<float>(matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2) * z),
                         static_cast<float>(matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2) * z),
                         static_cast<float>(matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2) * z) };
        }

        static Vec4 transform_homogeneous(Mat4 matrix, Vec4 vector) noexcept
        {
            float out[4];
            for (std::size_t row = 0; row < 4; ++row)
            {
                const double value = matrix(row, 0) * static_cast<double>(vector[0])
                                     + matrix(row, 1) * static_cast<double>(vector[1])
                                     + matrix(row, 2) * static_cast<double>(vector[2])
                                     + matrix(row, 3) * static_cast<double>(vector[3]);
                out[row] = static_cast<float>(value);
            }
            return Vec4{ out[0], out[1], out[2], out[3] };
        }

        static float plane_signed_distance(PlanePN plane, Pos3 point) noexcept
        {
            const double nx = plane.normal.x(), ny = plane.normal.y(), nz = plane.normal.z();
            const double length = std::sqrt(nx * nx + ny * ny + nz * nz);
            const double value = nx * (point.x() - plane.point.x()) + ny * (point.y() - plane.point.y())
                                 + nz * (point.z() - plane.point.z());
            return static_cast<float>(value / length);
        }

        // ------------------------------------------------------------ 四元数
        static Quat qmul(Quat a, Quat b) noexcept
        {
            const double ax = a.x(), ay = a.y(), az = a.z(), aw = a.w();
            const double bx = b.x(), by = b.y(), bz = b.z(), bw = b.w();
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
            const double x = q.x(), y = q.y(), z = q.z(), w = q.w();
            const double xx = x * x, yy = y * y, zz = z * z;
            const double xy = x * y, xz = x * z, yz = y * z;
            const double wx = w * x, wy = w * y, wz = w * z;
            return Mat3{ static_cast<float>(1.0 - 2.0 * (yy + zz)), static_cast<float>(2.0 * (xy - wz)),
                         static_cast<float>(2.0 * (xz + wy)),
                         static_cast<float>(2.0 * (xy + wz)), static_cast<float>(1.0 - 2.0 * (xx + zz)),
                         static_cast<float>(2.0 * (yz - wx)),
                         static_cast<float>(2.0 * (xz - wy)), static_cast<float>(2.0 * (yz + wx)),
                         static_cast<float>(1.0 - 2.0 * (xx + yy)) };
        }

        static Vec3 qrotate(Quat q, Vec3 v) noexcept
        {
            const double ux = q.x(), uy = q.y(), uz = q.z(), w = q.w();
            const double vx = v.x(), vy = v.y(), vz = v.z();
            // t = 2 * (u × v)，结果 = v + w t + u × t
            const double tx = 2.0 * (uy * vz - uz * vy);
            const double ty = 2.0 * (uz * vx - ux * vz);
            const double tz = 2.0 * (ux * vy - uy * vx);
            return Vec3{ static_cast<float>(vx + w * tx + (uy * tz - uz * ty)),
                         static_cast<float>(vy + w * ty + (uz * tx - ux * tz)),
                         static_cast<float>(vz + w * tz + (ux * ty - uy * tx)) };
        }

        static Quat q_from_axis_angle(Vec3 axis, float radians) noexcept
        {
            const Vec3   unit = normalize3(axis);
            const double half = static_cast<double>(radians) * 0.5;
            const double s = std::sin(half), c = std::cos(half);
            return Quat{ static_cast<float>(unit.x() * s), static_cast<float>(unit.y() * s),
                         static_cast<float>(unit.z() * s), static_cast<float>(c) };
        }

        static Quat q_from_euler_xyz(float x, float y, float z) noexcept
        {
            const Quat qx = q_from_axis_angle(Vec3{ 1.0f, 0.0f, 0.0f }, x);
            const Quat qy = q_from_axis_angle(Vec3{ 0.0f, 1.0f, 0.0f }, y);
            const Quat qz = q_from_axis_angle(Vec3{ 0.0f, 0.0f, 1.0f }, z);
            return qmul(qz, qmul(qy, qx));
        }

        static Quat q_from_to(Vec3 from, Vec3 to) noexcept
        {
            const Vec3   a = normalize3(from);
            const Vec3   b = normalize3(to);
            const double cosine =
                a.x() * static_cast<double>(b.x()) + a.y() * static_cast<double>(b.y()) + a.z() * static_cast<double>(b.z());
            if (cosine > 1.0 - 1.0e-12)
            {
                return Quat::identity();
            }
            if (cosine < -1.0 + 1.0e-12)
            {
                const double ax = std::fabs(static_cast<double>(a.x()));
                const double ay = std::fabs(static_cast<double>(a.y()));
                const double az = std::fabs(static_cast<double>(a.z()));
                Vec3         helper;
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
            const Vec3   axis = cross3(a, b);
            const double w = 1.0 + cosine;
            const double length = std::sqrt(static_cast<double>(axis.x()) * axis.x()
                                            + static_cast<double>(axis.y()) * axis.y()
                                            + static_cast<double>(axis.z()) * axis.z() + w * w);
            return Quat{ static_cast<float>(axis.x() / length), static_cast<float>(axis.y() / length),
                         static_cast<float>(axis.z() / length), static_cast<float>(w / length) };
        }

        static Quat q_slerp(Quat a, Quat b, float t) noexcept
        {
            double ax = a.x(), ay = a.y(), az = a.z(), aw = a.w();
            double bx = b.x(), by = b.y(), bz = b.z(), bw = b.w();
            double cosine = ax * bx + ay * by + az * bz + aw * bw;
            if (cosine < 0.0)
            {
                cosine = -cosine;
                bx = -bx; by = -by; bz = -bz; bw = -bw;
            }
            if (cosine > 1.0 - 1.0e-12)
            {
                const double weight = t;
                double rx = ax + (bx - ax) * weight, ry = ay + (by - ay) * weight;
                double rz = az + (bz - az) * weight, rw = aw + (bw - aw) * weight;
                const double length = std::sqrt(rx * rx + ry * ry + rz * rz + rw * rw);
                return Quat{ static_cast<float>(rx / length), static_cast<float>(ry / length),
                             static_cast<float>(rz / length), static_cast<float>(rw / length) };
            }
            const double angle = std::acos(cosine > 1.0 ? 1.0 : cosine);
            const double sine  = std::sin(angle);
            const double wa = std::sin((1.0 - t) * angle) / sine;
            const double wb = std::sin(t * angle) / sine;
            return Quat{ static_cast<float>(wa * ax + wb * bx), static_cast<float>(wa * ay + wb * by),
                         static_cast<float>(wa * az + wb * bz), static_cast<float>(wa * aw + wb * bw) };
        }

        static Quat q_exp(Quat q) noexcept
        {
            const double x = q.x(), y = q.y(), z = q.z(), w = q.w();
            const double imaginary = std::sqrt(x * x + y * y + z * z);
            const double scale = std::exp(w);
            if (imaginary == 0.0)
            {
                return Quat{ 0.0f, 0.0f, 0.0f, static_cast<float>(scale) };
            }
            const double factor = scale * std::sin(imaginary) / imaginary;
            return Quat{ static_cast<float>(x * factor), static_cast<float>(y * factor),
                         static_cast<float>(z * factor), static_cast<float>(scale * std::cos(imaginary)) };
        }

        static Quat q_log(Quat q) noexcept
        {
            const double x = q.x(), y = q.y(), z = q.z(), w = q.w();
            const double imaginary = std::sqrt(x * x + y * y + z * z);
            const double angle = std::atan2(imaginary, w);
            if (imaginary == 0.0)
            {
                return Quat{ 0.0f, 0.0f, 0.0f, 0.0f };
            }
            const double factor = angle / imaginary;
            return Quat{ static_cast<float>(x * factor), static_cast<float>(y * factor),
                         static_cast<float>(z * factor), 0.0f };
        }

        // ------------------------------------------------------------ 标架
        static Pos3 coord_to_parent(const Coordinate& frame, Pos3 local) noexcept
        {
            const Vec3   rotated = qrotate(frame.orientation(), Vec3{ local.x(), local.y(), local.z() });
            const double ox = frame.origin().x(), oy = frame.origin().y(), oz = frame.origin().z();
            return Pos3{ static_cast<float>(ox + rotated.x()), static_cast<float>(oy + rotated.y()),
                         static_cast<float>(oz + rotated.z()) };
        }

        static Vec3 coord_to_parent_dir(const Coordinate& frame, Vec3 local) noexcept
        {
            return qrotate(frame.orientation(), local);
        }

        static Pos3 coord_to_local(const Coordinate& frame, Pos3 parent) noexcept
        {
            const Vec3   delta{ parent.x() - frame.origin().x(), parent.y() - frame.origin().y(),
                                parent.z() - frame.origin().z() };
            const Vec3   rotated = qrotate(qconj(frame.orientation()), delta);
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
            const double abx = static_cast<double>(triangle.vertex_b.x()) - triangle.vertex_a.x();
            const double aby = static_cast<double>(triangle.vertex_b.y()) - triangle.vertex_a.y();
            const double abz = static_cast<double>(triangle.vertex_b.z()) - triangle.vertex_a.z();
            const double acx = static_cast<double>(triangle.vertex_c.x()) - triangle.vertex_a.x();
            const double acy = static_cast<double>(triangle.vertex_c.y()) - triangle.vertex_a.y();
            const double acz = static_cast<double>(triangle.vertex_c.z()) - triangle.vertex_a.z();
            const double cx = aby * acz - abz * acy;
            const double cy = abz * acx - abx * acz;
            const double cz = abx * acy - aby * acx;
            return static_cast<float>(0.5 * std::sqrt(cx * cx + cy * cy + cz * cz));
        }

        // 最近点：Ericson 的 Voronoi 区域分类（顶点 / 边 / 面），double 计算
        static Pos3 triangle3_closest_point(const Tri3& triangle, Pos3 point) noexcept
        {
            const double ax = triangle.vertex_a.x(), ay = triangle.vertex_a.y(), az = triangle.vertex_a.z();
            const double bx = triangle.vertex_b.x(), by = triangle.vertex_b.y(), bz = triangle.vertex_b.z();
            const double cx = triangle.vertex_c.x(), cy = triangle.vertex_c.y(), cz = triangle.vertex_c.z();
            const double px = point.x(), py = point.y(), pz = point.z();

            const double abx = bx - ax, aby = by - ay, abz = bz - az;
            const double acx = cx - ax, acy = cy - ay, acz = cz - az;
            const double apx = px - ax, apy = py - ay, apz = pz - az;
            const double d1 = abx * apx + aby * apy + abz * apz;
            const double d2 = acx * apx + acy * apy + acz * apz;
            if (d1 <= 0.0 && d2 <= 0.0)
            {
                return Pos3{ static_cast<float>(ax), static_cast<float>(ay), static_cast<float>(az) };
            }
            const double bpx = px - bx, bpy = py - by, bpz = pz - bz;
            const double d3 = abx * bpx + aby * bpy + abz * bpz;
            const double d4 = acx * bpx + acy * bpy + acz * bpz;
            if (d3 >= 0.0 && d4 <= d3)
            {
                return Pos3{ static_cast<float>(bx), static_cast<float>(by), static_cast<float>(bz) };
            }
            const double vc = d1 * d4 - d3 * d2;
            if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
            {
                const double denominator = d1 - d3;
                const double v = (denominator != 0.0) ? d1 / denominator : 0.0;
                return Pos3{ static_cast<float>(ax + v * abx), static_cast<float>(ay + v * aby),
                             static_cast<float>(az + v * abz) };
            }
            const double cpx = px - cx, cpy = py - cy, cpz = pz - cz;
            const double d5 = abx * cpx + aby * cpy + abz * cpz;
            const double d6 = acx * cpx + acy * cpy + acz * cpz;
            if (d6 >= 0.0 && d5 <= d6)
            {
                return Pos3{ static_cast<float>(cx), static_cast<float>(cy), static_cast<float>(cz) };
            }
            const double vb = d5 * d2 - d1 * d6;
            if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
            {
                const double denominator = d2 - d6;
                const double w = (denominator != 0.0) ? d2 / denominator : 0.0;
                return Pos3{ static_cast<float>(ax + w * acx), static_cast<float>(ay + w * acy),
                             static_cast<float>(az + w * acz) };
            }
            const double va = d3 * d6 - d5 * d4;
            if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0)
            {
                const double denominator = (d4 - d3) + (d5 - d6);
                const double w = (denominator != 0.0) ? (d4 - d3) / denominator : 0.0;
                return Pos3{ static_cast<float>(bx + w * (cx - bx)), static_cast<float>(by + w * (cy - by)),
                             static_cast<float>(bz + w * (cz - bz)) };
            }
            const double denominator = va + vb + vc;
            if (!(std::fabs(denominator) > 1.0e-30))
            {
                return Pos3{ static_cast<float>(ax), static_cast<float>(ay), static_cast<float>(az) };
            }
            const double v = vb / denominator;
            const double w = vc / denominator;
            return Pos3{ static_cast<float>(ax + abx * v + acx * w),
                         static_cast<float>(ay + aby * v + acy * w),
                         static_cast<float>(az + abz * v + acz * w) };
        }

        static float triangle3_distance_sq(const Tri3& triangle, Pos3 point) noexcept
        {
            const Pos3   closest = triangle3_closest_point(triangle, point);
            const double dx = static_cast<double>(point.x()) - closest.x();
            const double dy = static_cast<double>(point.y()) - closest.y();
            const double dz = static_cast<double>(point.z()) - closest.z();
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        static float aabb3_distance_sq(const Aabb3MinMax& box, Pos3 point) noexcept
        {
            const double dx = point.x() < box.min.x() ? static_cast<double>(box.min.x()) - point.x()
                                : (point.x() > box.max.x() ? static_cast<double>(point.x()) - box.max.x() : 0.0);
            const double dy = point.y() < box.min.y() ? static_cast<double>(box.min.y()) - point.y()
                                : (point.y() > box.max.y() ? static_cast<double>(point.y()) - box.max.y() : 0.0);
            const double dz = point.z() < box.min.z() ? static_cast<double>(box.min.z()) - point.z()
                                : (point.z() > box.max.z() ? static_cast<double>(point.z()) - box.max.z() : 0.0);
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        static bool obb3_contains(const Obb3Axes& obb, Pos3 point) noexcept
        {
            const double delta_x = static_cast<double>(point.x()) - obb.center.x();
            const double delta_y = static_cast<double>(point.y()) - obb.center.y();
            const double delta_z = static_cast<double>(point.z()) - obb.center.z();
            const double local_x = delta_x * obb.axis_x.x() + delta_y * obb.axis_x.y() + delta_z * obb.axis_x.z();
            const double local_y = delta_x * obb.axis_y.x() + delta_y * obb.axis_y.y() + delta_z * obb.axis_y.z();
            const double local_z = delta_x * obb.axis_z.x() + delta_y * obb.axis_z.y() + delta_z * obb.axis_z.z();
            const double ex = std::max(0.0, std::fabs(local_x) - static_cast<double>(obb.half_extent.x()));
            const double ey = std::max(0.0, std::fabs(local_y) - static_cast<double>(obb.half_extent.y()));
            const double ez = std::max(0.0, std::fabs(local_z) - static_cast<double>(obb.half_extent.z()));
            const double distance_sq = ex * ex + ey * ey + ez * ez;
            double       scale = 1.0;
            scale = std::max(scale, std::fabs(static_cast<double>(point.x())));
            scale = std::max(scale, std::fabs(static_cast<double>(point.y())));
            scale = std::max(scale, std::fabs(static_cast<double>(point.z())));
            scale = std::max(scale, std::fabs(static_cast<double>(obb.center.x())));
            scale = std::max(scale, std::fabs(static_cast<double>(obb.center.y())));
            scale = std::max(scale, std::fabs(static_cast<double>(obb.center.z())));
            scale = std::max(scale, std::fabs(static_cast<double>(obb.half_extent.x())));
            scale = std::max(scale, std::fabs(static_cast<double>(obb.half_extent.y())));
            scale = std::max(scale, std::fabs(static_cast<double>(obb.half_extent.z())));
            const double tol = 1.0e-5 * scale;
            return distance_sq <= tol * tol;
        }

        static float obb3_distance_sq(const Obb3Axes& obb, Pos3 point) noexcept
        {
            const double delta_x = static_cast<double>(point.x()) - obb.center.x();
            const double delta_y = static_cast<double>(point.y()) - obb.center.y();
            const double delta_z = static_cast<double>(point.z()) - obb.center.z();
            const double local_x = delta_x * obb.axis_x.x() + delta_y * obb.axis_x.y() + delta_z * obb.axis_x.z();
            const double local_y = delta_x * obb.axis_y.x() + delta_y * obb.axis_y.y() + delta_z * obb.axis_y.z();
            const double local_z = delta_x * obb.axis_z.x() + delta_y * obb.axis_z.y() + delta_z * obb.axis_z.z();
            const double ex = std::max(0.0, std::fabs(local_x) - static_cast<double>(obb.half_extent.x()));
            const double ey = std::max(0.0, std::fabs(local_y) - static_cast<double>(obb.half_extent.y()));
            const double ez = std::max(0.0, std::fabs(local_z) - static_cast<double>(obb.half_extent.z()));
            return static_cast<float>(ex * ex + ey * ey + ez * ez);
        }

        static float polygon2_signed_area(const std::vector<Pos2>& vertices) noexcept
        {
            double            twice = 0.0;
            const std::size_t count = vertices.size();
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2& a = vertices[index];
                const Pos2& b = vertices[(index + 1) % count];
                twice += static_cast<double>(a.x()) * b.y() - static_cast<double>(b.x()) * a.y();
            }
            return static_cast<float>(twice * 0.5);
        }

        static float polygon2_area(const std::vector<Pos2>& vertices) noexcept
        {
            double            twice = 0.0;
            const std::size_t count = vertices.size();
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2& a = vertices[index];
                const Pos2& b = vertices[(index + 1) % count];
                twice += static_cast<double>(a.x()) * b.y() - static_cast<double>(b.x()) * a.y();
            }
            return static_cast<float>(std::fabs(twice) * 0.5);
        }

        static float polygon2_perimeter(const std::vector<Pos2>& vertices) noexcept
        {
            double            total = 0.0;
            const std::size_t count = vertices.size();
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2&  a = vertices[index];
                const Pos2&  b = vertices[(index + 1) % count];
                const double dx = static_cast<double>(b.x()) - a.x();
                const double dy = static_cast<double>(b.y()) - a.y();
                total += std::sqrt(dx * dx + dy * dy);
            }
            return static_cast<float>(total);
        }

        // 奇偶规则（Dan Sunday 的 isLeft / winding 形式，与被测实现及 simd 域参考实现不同路）
        static bool polygon2_contains(const std::vector<Pos2>& vertices, Pos2 point) noexcept
        {
            bool              inside = false;
            const std::size_t count = vertices.size();
            const auto        is_left = [&point](const Pos2& a, const Pos2& b) noexcept {
                return (static_cast<double>(b.x()) - a.x()) * (point.y() - a.y())
                       - (point.x() - a.x()) * (static_cast<double>(b.y()) - a.y());
            };
            for (std::size_t index = 0; index < count; ++index)
            {
                const Pos2& a = vertices[index];
                const Pos2& b = vertices[(index + 1) % count];
                if (a.y() <= point.y())
                {
                    if (b.y() > point.y() && is_left(a, b) > 0.0)
                    {
                        inside = !inside;
                    }
                }
                else if (b.y() <= point.y() && is_left(a, b) < 0.0)
                {
                    inside = !inside;
                }
            }
            return inside;
        }

        static float cube_frustum_distance_sq(Pos3 point) noexcept
        {
            const double dx = point.x() < -1.0f ? static_cast<double>(-1.0f) - point.x()
                                : (point.x() > 1.0f ? static_cast<double>(point.x()) - 1.0f : 0.0);
            const double dy = point.y() < -1.0f ? static_cast<double>(-1.0f) - point.y()
                                : (point.y() > 1.0f ? static_cast<double>(point.y()) - 1.0f : 0.0);
            const double dz = point.z() < -1.0f ? static_cast<double>(-1.0f) - point.z()
                                : (point.z() > 1.0f ? static_cast<double>(point.z()) - 1.0f : 0.0);
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        static bool cube_frustum_contains(Pos3 point) noexcept
        {
            double scale = 1.0;
            scale = std::max(scale, std::fabs(static_cast<double>(point.x())));
            scale = std::max(scale, std::fabs(static_cast<double>(point.y())));
            scale = std::max(scale, std::fabs(static_cast<double>(point.z())));
            const double tol = 1.0e-5 * scale;
            return static_cast<double>(cube_frustum_distance_sq(point)) <= tol * tol;
        }

        // 线段 × 线段最近距离：解析解（Ericson 的 clamped 参数迭代）
        static float seg2_seg2_distance_sq(Seg2 a, Seg2 b) noexcept
        {
            const double d1x = static_cast<double>(a.end.x()) - a.start.x();
            const double d1y = static_cast<double>(a.end.y()) - a.start.y();
            const double d2x = static_cast<double>(b.end.x()) - b.start.x();
            const double d2y = static_cast<double>(b.end.y()) - b.start.y();
            const double rx  = static_cast<double>(a.start.x()) - b.start.x();
            const double ry  = static_cast<double>(a.start.y()) - b.start.y();
            const double aa = d1x * d1x + d1y * d1y;
            const double ee = d2x * d2x + d2y * d2y;
            const double ff = d2x * rx + d2y * ry;
            double       s = 0.0, t = 0.0;
            if (aa <= 1.0e-30 && ee <= 1.0e-30)
            {
                return static_cast<float>(rx * rx + ry * ry);
            }
            if (aa <= 1.0e-30)
            {
                t = std::max(0.0, std::min(1.0, ff / ee));
            }
            else
            {
                const double cc = d1x * rx + d1y * ry;
                if (ee <= 1.0e-30)
                {
                    s = std::max(0.0, std::min(1.0, -cc / aa));
                }
                else
                {
                    const double bb = d1x * d2x + d1y * d2y;
                    const double denominator = aa * ee - bb * bb;
                    if (std::fabs(denominator) > 1.0e-30)
                    {
                        s = std::max(0.0, std::min(1.0, (bb * ff - cc * ee) / denominator));
                    }
                    t = (bb * s + ff) / ee;
                    if (t < 0.0)
                    {
                        t = 0.0;
                        s = std::max(0.0, std::min(1.0, -cc / aa));
                    }
                    else if (t > 1.0)
                    {
                        t = 1.0;
                        s = std::max(0.0, std::min(1.0, (bb - cc) / aa));
                    }
                }
            }
            const double px = a.start.x() + d1x * s, py = a.start.y() + d1y * s;
            const double qx = b.start.x() + d2x * t, qy = b.start.y() + d2y * t;
            const double dx = px - qx, dy = py - qy;
            return static_cast<float>(dx * dx + dy * dy);
        }

        // 线段 × 盒最近距离：对线段参数做三分搜索（125 步，区间缩到 1e-24 量级）
        static float seg3_aabb3_distance_sq(Seg3 segment, const Aabb3MinMax& box) noexcept
        {
            auto distance_sq_at = [&segment, &box](double t) noexcept {
                const Pos3 point{ static_cast<float>(static_cast<double>(segment.start.x())
                                                     + t * (static_cast<double>(segment.end.x()) - segment.start.x())),
                                  static_cast<float>(static_cast<double>(segment.start.y())
                                                     + t * (static_cast<double>(segment.end.y()) - segment.start.y())),
                                  static_cast<float>(static_cast<double>(segment.start.z())
                                                     + t * (static_cast<double>(segment.end.z()) - segment.start.z())) };
                return static_cast<double>(aabb3_distance_sq(box, point));
            };
            double low = 0.0, high = 1.0;
            for (int iteration = 0; iteration < 125; ++iteration)
            {
                const double left = low + (high - low) / 3.0;
                const double right = high - (high - low) / 3.0;
                if (distance_sq_at(left) < distance_sq_at(right))
                {
                    high = right;
                }
                else
                {
                    low = left;
                }
            }
            const double middle = 0.5 * (low + high);
            double       best = std::min(distance_sq_at(middle), std::min(distance_sq_at(0.0), distance_sq_at(1.0)));
            return static_cast<float>(best);
        }

        static float sphere3_triangle3_distance_sq(Sphere3 sphere, const Tri3& triangle) noexcept
        {
            const double centre_gap = std::sqrt(static_cast<double>(triangle3_distance_sq(triangle, sphere.center)));
            const double gap = centre_gap - sphere.radius;
            if (!(gap > 0.0))
            {
                return 0.0f;
            }
            return static_cast<float>(gap * gap);
        }

        static float aabb3_aabb3_distance_sq(const Aabb3MinMax& a, const Aabb3MinMax& b) noexcept
        {
            const double dx = std::max(std::max(static_cast<double>(a.min.x()) - b.max.x(),
                                                static_cast<double>(b.min.x()) - a.max.x()), 0.0);
            const double dy = std::max(std::max(static_cast<double>(a.min.y()) - b.max.y(),
                                                static_cast<double>(b.min.y()) - a.max.y()), 0.0);
            const double dz = std::max(std::max(static_cast<double>(a.min.z()) - b.max.z(),
                                                static_cast<double>(b.min.z()) - a.max.z()), 0.0);
            return static_cast<float>(dx * dx + dy * dy + dz * dz);
        }

        // OBB SAT：Gottschalk 形式——在 A 的局部基里构造相对旋转矩阵 R 与相对平移 T
        static bool obb3_obb3_sat(const Obb3Axes& a, const Obb3Axes& b) noexcept
        {
            const Vec3 a_axis[3] = { a.axis_x, a.axis_y, a.axis_z };
            const Vec3 b_axis[3] = { b.axis_x, b.axis_y, b.axis_z };
            const double a_extent[3] = { a.half_extent.x(), a.half_extent.y(), a.half_extent.z() };
            const double b_extent[3] = { b.half_extent.x(), b.half_extent.y(), b.half_extent.z() };
            const Vec3   delta{ b.center.x() - a.center.x(), b.center.y() - a.center.y(), b.center.z() - a.center.z() };

            double rotation[3][3];
            double absolute[3][3];
            for (int row = 0; row < 3; ++row)
            {
                for (int col = 0; col < 3; ++col)
                {
                    rotation[row][col] = a_axis[row].x() * static_cast<double>(b_axis[col].x())
                                         + a_axis[row].y() * static_cast<double>(b_axis[col].y())
                                         + a_axis[row].z() * static_cast<double>(b_axis[col].z());
                    absolute[row][col] = std::fabs(rotation[row][col]) + 1.0e-9;
                }
            }
            const double translation[3] = { delta.x() * static_cast<double>(a_axis[0].x())
                                                + delta.y() * static_cast<double>(a_axis[0].y())
                                                + delta.z() * static_cast<double>(a_axis[0].z()),
                                            delta.x() * static_cast<double>(a_axis[1].x())
                                                + delta.y() * static_cast<double>(a_axis[1].y())
                                                + delta.z() * static_cast<double>(a_axis[1].z()),
                                            delta.x() * static_cast<double>(a_axis[2].x())
                                                + delta.y() * static_cast<double>(a_axis[2].y())
                                                + delta.z() * static_cast<double>(a_axis[2].z()) };
            double scale = 1.0;
            scale = std::max(scale, std::fabs(static_cast<double>(a.center.x())));
            scale = std::max(scale, std::fabs(static_cast<double>(a.center.y())));
            scale = std::max(scale, std::fabs(static_cast<double>(a.center.z())));
            scale = std::max(scale, std::fabs(static_cast<double>(b.center.x())));
            scale = std::max(scale, std::fabs(static_cast<double>(b.center.y())));
            scale = std::max(scale, std::fabs(static_cast<double>(b.center.z())));
            const double tolerance = 1.0e-5 * scale;

            // 3 根 A 轴
            for (int row = 0; row < 3; ++row)
            {
                const double ra = a_extent[row];
                const double rb = b_extent[0] * absolute[row][0] + b_extent[1] * absolute[row][1]
                                  + b_extent[2] * absolute[row][2];
                if (std::fabs(translation[row]) > ra + rb + tolerance)
                {
                    return false;
                }
            }
            // 3 根 B 轴
            for (int col = 0; col < 3; ++col)
            {
                const double ra = a_extent[0] * absolute[0][col] + a_extent[1] * absolute[1][col]
                                  + a_extent[2] * absolute[2][col];
                const double rb = b_extent[col];
                const double t = translation[0] * rotation[0][col] + translation[1] * rotation[1][col]
                                 + translation[2] * rotation[2][col];
                if (std::fabs(t) > ra + rb + tolerance)
                {
                    return false;
                }
            }
            // 9 根叉积轴
            for (int row = 0; row < 3; ++row)
            {
                const int row1 = (row + 1) % 3;
                const int row2 = (row + 2) % 3;
                for (int col = 0; col < 3; ++col)
                {
                    const int col1 = (col + 1) % 3;
                    const int col2 = (col + 2) % 3;
                    // 轴 = A_row × B_col 在 A 基里的长度与投影
                    const double ra = a_extent[row1] * absolute[row2][col] + a_extent[row2] * absolute[row1][col];
                    const double rb = b_extent[col1] * absolute[row][col2] + b_extent[col2] * absolute[row][col1];
                    const double t = std::fabs(translation[row2] * rotation[row1][col]
                                               - translation[row1] * rotation[row2][col]);
                    // 叉积轴长度 = |A_row × B_col| = sqrt(1 - (A_row·B_col)²)（两基都是单位正交基）
                    const double axis_squared = 1.0 - rotation[row][col] * rotation[row][col];
                    if (!(axis_squared > 1.0e-12))
                    {
                        continue;   // 近平行轴已由前 6 根面法向轴覆盖
                    }
                    const double axis_length = std::sqrt(axis_squared);
                    if (t > ra + rb + tolerance * axis_length)
                    {
                        return false;
                    }
                }
            }
            return true;
        }

        static bool ray3_aabb3_interval(Ray3 ray, const Aabb3MinMax& box, float& t_near, float& t_far) noexcept
        {
            double near_t = -std::numeric_limits<double>::infinity();
            double far_t = std::numeric_limits<double>::infinity();
            const double origin[3] = { ray.origin.x(), ray.origin.y(), ray.origin.z() };
            const double direction[3] = { ray.direction.x(), ray.direction.y(), ray.direction.z() };
            const double lower[3] = { box.min.x(), box.min.y(), box.min.z() };
            const double upper[3] = { box.max.x(), box.max.y(), box.max.z() };
            for (int axis = 0; axis < 3; ++axis)
            {
                if (direction[axis] == 0.0)
                {
                    if (origin[axis] < lower[axis] || origin[axis] > upper[axis])
                    {
                        return false;
                    }
                    continue;
                }
                const double inverse = 1.0 / direction[axis];
                const double t0 = (lower[axis] - origin[axis]) * inverse;
                const double t1 = (upper[axis] - origin[axis]) * inverse;
                const double lo = t0 < t1 ? t0 : t1;
                const double hi = t0 < t1 ? t1 : t0;
                near_t = lo > near_t ? lo : near_t;
                far_t = hi < far_t ? hi : far_t;
            }
            if (far_t < 0.0)
            {
                return false;
            }
            near_t = near_t < 0.0 ? 0.0 : near_t;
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
            return Mat4{ rotation(0, 0), rotation(0, 1), rotation(0, 2), 0.0f,
                         rotation(1, 0), rotation(1, 1), rotation(1, 2), 0.0f,
                         rotation(2, 0), rotation(2, 1), rotation(2, 2), 0.0f,
                         0.0f, 0.0f, 0.0f, 1.0f };
        }

        static Vec3 mat3_vec(Mat3 m, Vec3 v) noexcept
        {
            const double x = v.x(), y = v.y(), z = v.z();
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
            const double c = std::cos(static_cast<double>(radians));
            const double s = std::sin(static_cast<double>(radians));
            return Mat3{ static_cast<float>(c), static_cast<float>(-s), 0.0f,
                         static_cast<float>(s), static_cast<float>(c), 0.0f,
                         0.0f, 0.0f, 1.0f };
        }

        static Pos2 transform_point_2d(Mat3 matrix, Pos2 point) noexcept
        {
            const double x = point.x(), y = point.y();
            const double w = matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2);
            const double px = matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2);
            const double py = matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2);
            return Pos2{ static_cast<float>(px / w), static_cast<float>(py / w) };
        }

        static Vec2 transform_direction_2d(Mat3 matrix, Vec2 direction) noexcept
        {
            const double x = direction.x(), y = direction.y();
            return Vec2{ static_cast<float>(matrix(0, 0) * x + matrix(0, 1) * y),
                         static_cast<float>(matrix(1, 0) * x + matrix(1, 1) * y) };
        }

        static float quat_dot(Quat a, Quat b) noexcept
        {
            const double sum = static_cast<double>(a[0]) * b[0] + static_cast<double>(a[1]) * b[1]
                               + static_cast<double>(a[2]) * b[2] + static_cast<double>(a[3]) * b[3];
            return static_cast<float>(sum);
        }

        static float dist_pos2(Pos2 a, Pos2 b) noexcept
        {
            const double dx = static_cast<double>(b.x()) - a.x();
            const double dy = static_cast<double>(b.y()) - a.y();
            return static_cast<float>(std::sqrt(dx * dx + dy * dy));
        }

        static float dist_pos3(Pos3 a, Pos3 b) noexcept
        {
            const double dx = static_cast<double>(b.x()) - a.x();
            const double dy = static_cast<double>(b.y()) - a.y();
            const double dz = static_cast<double>(b.z()) - a.z();
            return static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
        }

        static Pos3 lerp_pos3(Pos3 a, Pos3 b, float t) noexcept
        {
            const double weight = t;
            return Pos3{ static_cast<float>(a.x() + (static_cast<double>(b.x()) - a.x()) * weight),
                         static_cast<float>(a.y() + (static_cast<double>(b.y()) - a.y()) * weight),
                         static_cast<float>(a.z() + (static_cast<double>(b.z()) - a.z()) * weight) };
        }

        static float circle2_distance_sq(ID::Math::Geometry2D::Circle circle, Pos2 point) noexcept
        {
            const double dx = static_cast<double>(point.x()) - circle.center.x();
            const double dy = static_cast<double>(point.y()) - circle.center.y();
            const double gap = std::sqrt(dx * dx + dy * dy) - circle.radius;
            return static_cast<float>(gap * gap);
        }

        static float sphere3_distance_sq(Sphere3 sphere, Pos3 point) noexcept
        {
            const double dx = static_cast<double>(point.x()) - sphere.center.x();
            const double dy = static_cast<double>(point.y()) - sphere.center.y();
            const double dz = static_cast<double>(point.z()) - sphere.center.z();
            const double gap = std::sqrt(dx * dx + dy * dy + dz * dz) - sphere.radius;
            return static_cast<float>(gap * gap);
        }
    };
} // namespace ID::Bench
