#pragma once

/**
 *  二维 / 三维图元相交层：结果类型与相交函数声明。
 *
 *  本头提供三组能力（全部 `ID_FORCEINLINE constexpr noexcept`，无分配、无异常、无 RTTI）：
 *  - 2D：线性图元（`Line` / `Ray` / `Segment`）两两求唯一交点、线性图元 × `Circle` 的参数区间、
 *    两 `Circle` 求交点，以及 `AABB`×`AABB`、`OBB`×`OBB`、`Triangle`×`Triangle` 的区域重叠；
 *  - 3D：线性图元 × `Plane` / `Triangle` / `AABB` / `OBB` / `Sphere`，以及 `AABB`×`AABB`、
 *    `OBB`×`OBB`、`Sphere`×`Sphere` / `AABB` / `OBB` / `Plane`、`Plane`×`Triangle` / `AABB`
 *    的区域重叠；
 *  - 结果类型：2D 的 `LinearIntersection` / `LinearInterval` / `CircleIntersection`，3D 的
 *    `LinearIntersection` / `LinearTriangleIntersection` / `LinearInterval`。
 *
 *  统一语义（详见各函数文档块）：
 *  - 每个非区域重叠的 pair 提供 `intersects(...)` 与 `intersect(..., Out& out)` 两个重载，
 *    `intersects` 与 `intersect(out)` 判据完全相同，只是不接收出参；区域重叠类 pair 只提供
 *    `intersects`；
 *  - 退化输入（按 `GeometryTolerance.hpp` 与各图元 `is_degenerate`）返回 `false` 且不修改 `out`；
 *  - 相交但没有唯一见证（共线、共面内重叠、线在平面内、平行等）返回 `false` 且不修改 `out`；
 *  - 参数在容差 `kGeometryZeroTolerance` 内越出线性图元定义域时夹到定义域边界，超出容差失败；
 *  - 区域重叠的容差为 `tol = geometry_tolerance(scale)`，容差内相切算相交；`scale` 构成写在各函数文档块里。
 *
 *  实现放在 `IDMath/Detail/IntersectCalcImpl.hpp`（本头末尾包含）。容差口径的唯一来源是
 *  `IDMath/Calculation/Geometry/GeometryTolerance.hpp`，消费者不要另定 eps。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Position.hpp"
#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/2D/Ray.hpp"
#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/2D/Circle.hpp"
#include "IDMath/Geometry/2D/Polygon.hpp"

#include "IDMath/Geometry/3D/Position.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/3D/Sphere.hpp"
#include "IDMath/Geometry/3D/Frustum.hpp"

#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Geometry/SegmentCalc.hpp"
#include "IDMath/Calculation/Geometry/RayCalc.hpp"
#include "IDMath/Calculation/Geometry/LineCalc.hpp"
#include "IDMath/Calculation/Geometry/TriangleCalc.hpp"
#include "IDMath/Calculation/Geometry/AABBCalc.hpp"
#include "IDMath/Calculation/Geometry/OBBCalc.hpp"
#include "IDMath/Calculation/Geometry/CircleCalc.hpp"
#include "IDMath/Calculation/Geometry/PolygonCalc.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/SphereCalc.hpp"
#include "IDMath/Calculation/Geometry/FrustumCalc.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 两条 2D 线性图元的唯一交点
     *  @note `t` 为沿第一个图元的参数、`s` 为沿第二个图元的参数（均已收敛到各自定义域内），
     *        `point` 由第一个图元按夹取后的 `t` 重建；纯数据，平凡可拷贝、standard layout
     */
    struct LinearIntersection
    {
        float    t;
        float    s;
        Position point;
    };

    /**
     *  @brief 沿线性图元的参数区间（线性 × 圆 的进入 / 离开参数）
     *  @note 已与线性图元的参数定义域求交，`t_near <= t_far`；相切时两者相等
     */
    struct LinearInterval
    {
        float t_near;
        float t_far;
    };

    /**
     *  @brief 两圆的交点
     *  @note 相切时 `point0` 与 `point1` 相同；两点顺序不作承诺
     */
    struct CircleIntersection
    {
        Position point0;
        Position point1;
    };

    // ---------------------------------------------------------------- 2D 线性 × 线性
    /**
     *  @brief 两直线的唯一交点
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @param out 成功时写入 `t` / `s` / `point`；失败时不修改
     *  @return 有唯一交点且两参数都在各自定义域内（容差内夹取）时为 `true`；任一输入退化、
     *          两方向平行（`|cross(d1, d2)| <= kGeometryRelativeEpsilon * |d1| * |d2|`）或平行共线时为 `false`
     *  @note 参数域为 `(-∞, +∞)`；平行判据使用方向向量长度，不涉及 `geometry_tolerance`
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b, LinearIntersection& out) noexcept;

    /**
     *  @brief 两直线是否存在唯一交点
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return 与 `intersect(line_a, line_b, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 直线与射线的唯一交点
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param out 成功时写入 `t`（沿直线）/ `s`（沿射线）/ `point`；失败时不修改
     *  @return 有唯一交点且两参数都在各自定义域内（容差内夹取）时为 `true`；退化、平行或交点落在
     *          射线反向延长线上时为 `false`
     *  @note 平行判据同两直线；参数边界容差为 `kGeometryZeroTolerance`
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Ray& ray, LinearIntersection& out) noexcept;

    /**
     *  @brief 直线与射线是否存在唯一交点
     *  @param line 直线（任意表示）
     *  @param ray 射线
     *  @return 与 `intersect(line, ray, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与线段的唯一交点
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param out 成功时写入 `t`（沿直线）/ `s`（沿线段）/ `point`；失败时不修改
     *  @return 有唯一交点且两参数都在各自定义域内（容差内夹取）时为 `true`；退化、平行或交点落在
     *          线段端点外（超出 `kGeometryZeroTolerance`）时为 `false`
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept;

    /**
     *  @brief 直线与线段是否存在唯一交点
     *  @param line 直线（任意表示）
     *  @param segment 线段（任意表示）
     *  @return 与 `intersect(line, segment, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两射线的唯一交点
     *  @param ray_a 第一条射线（参数域 `[0, +∞)`）
     *  @param ray_b 第二条射线（参数域 `[0, +∞)`）
     *  @param out 成功时写入 `t` / `s` / `point`；失败时不修改
     *  @return 有唯一交点且两参数都在各自定义域内（容差内夹取）时为 `true`；退化或平行时为 `false`
     */
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray_a, const Ray& ray_b, LinearIntersection& out) noexcept;

    /**
     *  @brief 两射线是否存在唯一交点
     *  @param ray_a 第一条射线
     *  @param ray_b 第二条射线
     *  @return 与 `intersect(ray_a, ray_b, out)` 同一判据，仅不接收出参
     */
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 射线与线段的唯一交点
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param out 成功时写入 `t`（沿射线）/ `s`（沿线段）/ `point`；失败时不修改
     *  @return 有唯一交点且两参数都在各自定义域内（容差内夹取）时为 `true`；退化或平行时为 `false`
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept;

    /**
     *  @brief 射线与线段是否存在唯一交点
     *  @param ray 射线
     *  @param segment 线段（任意表示）
     *  @return 与 `intersect(ray, segment, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两线段的唯一交点
     *  @param segment_a 第一条线段（任意表示，参数域 `[0, 1]`）
     *  @param segment_b 第二条线段（任意表示，参数域 `[0, 1]`）
     *  @param out 成功时写入 `t` / `s` / `point`；失败时不修改
     *  @return 有唯一交点且两参数都在 `[0, 1]` 内（容差内夹取）时为 `true`；退化、平行或
     *          共线重叠（无唯一见证）时为 `false`
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b, LinearIntersection& out) noexcept;

    /**
     *  @brief 两线段是否存在唯一交点
     *  @param segment_a 第一条线段（任意表示）
     *  @param segment_b 第二条线段（任意表示）
     *  @return 与 `intersect(segment_a, segment_b, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    // ---------------------------------------------------------------- 2D 线性 × 圆
    /**
     *  @brief 直线与圆的参数区间
     *  @param line 直线（任意表示）
     *  @param circle 圆
     *  @param out 成功时写入 `t_near` / `t_far`（已与直线定义域求交，`t_near <= t_far`）；失败时不修改
     *  @return 判别式 `disc >= 0` 且区间非空时为 `true`；任一输入退化、相离或在容差外与定义域无交时为 `false`
     *  @note 判别式不做容差放宽；相切时 `t_near == t_far` 合法；参数域边界容差为 `kGeometryZeroTolerance`
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Circle& circle, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与圆是否相交
     *  @param line 直线（任意表示）
     *  @param circle 圆
     *  @return 与 `intersect(line, circle, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Circle& circle) noexcept;

    /**
     *  @brief 射线与圆的参数区间
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param circle 圆
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return 判别式 `disc >= 0` 且与射线定义域有交时为 `true`；退化、相离或在容差外落在射线反向时为 `false`
     *  @note 判别式不做容差放宽；参数域边界容差为 `kGeometryZeroTolerance`
     */
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Circle& circle, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与圆是否相交
     *  @param ray 射线
     *  @param circle 圆
     *  @return 与 `intersect(ray, circle, out)` 同一判据，仅不接收出参
     */
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Circle& circle) noexcept;

    /**
     *  @brief 线段与圆的参数区间
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param circle 圆
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return 判别式 `disc >= 0` 且与线段定义域有交时为 `true`；退化、相离或在容差外与 `[0, 1]` 无交时为 `false`
     *  @note 判别式不做容差放宽；参数域边界容差为 `kGeometryZeroTolerance`
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Circle& circle, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与圆是否相交
     *  @param segment 线段（任意表示）
     *  @param circle 圆
     *  @return 与 `intersect(segment, circle, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Circle& circle) noexcept;

    // ---------------------------------------------------------------- 2D 圆 × 圆
    /**
     *  @brief 两圆的交点
     *  @param circle_a 第一个圆
     *  @param circle_b 第二个圆
     *  @param out 成功时写入 `point0` / `point1`（相切时两点相同，顺序不承诺）；失败时不修改
     *  @return 两圆相交、相切或容差内相切时为 `true`；任一输入退化、同心或相离 / 内含超出容差时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取两圆 `center` 全部分量与 `radius` 的绝对值最大者
     */
    ID_FORCEINLINE constexpr bool intersect(const Circle& circle_a, const Circle& circle_b, CircleIntersection& out) noexcept;

    /**
     *  @brief 两圆是否相交
     *  @param circle_a 第一个圆
     *  @param circle_b 第二个圆
     *  @return 与 `intersect(circle_a, circle_b, out)` 同一判据，仅不接收出参
     */
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle_a, const Circle& circle_b) noexcept;

    // ---------------------------------------------------------------- 2D 区域重叠
    /**
     *  @brief 两个 2D AABB 的区域重叠测试
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return 两盒在所有轴上重叠或容差内相切时为 `true`；任一输入退化或某轴分离超出容差时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取两盒换算后的 `min` / `max` 全部分量绝对值最大者；
     *        逐轴判据为 `a.min_i <= b.max_i + tol && b.min_i <= a.max_i + tol`
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 两个 2D OBB 的区域重叠测试（SAT，4 根轴）
     *  @param obb_a 第一个有向包围盒（任意表示）
     *  @param obb_b 第二个有向包围盒（任意表示）
     *  @return 两 OBB 在两个 OBB 的 4 根局部轴上投影都重叠或容差内相切时为 `true`；任一输入退化或某轴分离时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取两 OBB 的 `center`、局部轴与 `half_extent` 全部分量绝对值最大者
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief 两个 2D 三角形的区域重叠测试（SAT，6 条边法向）
     *  @param triangle_a 第一个三角形（任意表示）
     *  @param triangle_b 第二个三角形（任意表示）
     *  @return 两三角形在两个三角形的 6 条边法向上投影都重叠或容差内相切时为 `true`；任一输入退化或某轴分离时为 `false`
     *  @note 边法向归一化为单位向量后比较；`tol = geometry_tolerance(scale)`，`scale` 取两三角形全部顶点分量绝对值最大者
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    /**
     *  @brief 线性图元与平面的唯一交点
     *  @note `t` 为沿线性图元的参数（已收敛到定义域内），`point = o + d * t`；纯数据，平凡可拷贝、standard layout
     */
    struct LinearIntersection
    {
        float    t;
        Position point;
    };

    /**
     *  @brief 线性图元与三角形的唯一交点
     *  @note `t` 沿线性图元（已收敛到定义域内），`u` 对应 `vertex_b`、`v` 对应 `vertex_c`，
     *        `point = (1 - u - v) * vertex_a + u * vertex_b + v * vertex_c`；`u` / `v` 不夹取，
     *        容差内可轻微越界；纯数据，平凡可拷贝、standard layout
     */
    struct LinearTriangleIntersection
    {
        float    t;
        float    u;
        float    v;
        Position point;
    };

    /**
     *  @brief 沿线性图元的参数区间（线性 × AABB / OBB / 球）
     *  @note 已与线性图元的参数定义域求交，`t_near <= t_far`；无界情形可取 `±infinity`
     */
    struct LinearInterval
    {
        float t_near;
        float t_far;
    };

    // ---------------------------------------------------------------- 3D 线性 × 平面
    /**
     *  @brief 直线与平面的唯一交点
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param plane 平面（任意表示）
     *  @param out 成功时写入 `t` / `point`；失败时不修改
     *  @return 有唯一交点时为 `true`；任一输入退化、方向与平面平行或直线落在平面内时为 `false`
     *  @note 平行判据 `|dot(normal, d)| <= kGeometryRelativeEpsilon * |normal| * |d|`，参数边界容差
     *        `kGeometryZeroTolerance`，不涉及 `geometry_tolerance`
     */
    template <LineDataStructure LineDS, PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Plane<DataStructure>& plane, LinearIntersection& out) noexcept;

    /**
     *  @brief 直线与平面是否存在唯一交点
     *  @param line 直线（任意表示）
     *  @param plane 平面（任意表示）
     *  @return 与 `intersect(line, plane, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 射线与平面的唯一交点
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param plane 平面（任意表示）
     *  @param out 成功时写入 `t` / `point`；失败时不修改
     *  @return 有唯一交点且 `t` 在 `[0, +∞)` 内（容差内夹取）时为 `true`；退化、平行或交点在射线反向时为 `false`
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Plane<DataStructure>& plane, LinearIntersection& out) noexcept;

    /**
     *  @brief 射线与平面是否存在唯一交点
     *  @param ray 射线
     *  @param plane 平面（任意表示）
     *  @return 与 `intersect(ray, plane, out)` 同一判据，仅不接收出参
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 线段与平面的唯一交点
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param plane 平面（任意表示）
     *  @param out 成功时写入 `t` / `point`；失败时不修改
     *  @return 有唯一交点且 `t` 在 `[0, 1]` 内（容差内夹取）时为 `true`；退化、平行或交点在线段外时为 `false`
     *  @note 端点在容差 `kGeometryZeroTolerance` 内越界时夹到 `0` 或 `1` 并视为命中
     */
    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane, LinearIntersection& out) noexcept;

    /**
     *  @brief 线段与平面是否存在唯一交点
     *  @param segment 线段（任意表示）
     *  @param plane 平面（任意表示）
     *  @return 与 `intersect(segment, plane, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept;

    // ---------------------------------------------------------------- 3D 线性 × 三角形
    /**
     *  @brief 直线与三角形平面的唯一交点（Möller–Trumbore，双面）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param triangle 三角形（任意表示）
     *  @param out 成功时写入 `t` / `u` / `v` / `point`；失败时不修改
     *  @return `det` 不平行、交点重心坐标在容差内且 `t` 在定义域内时为 `true`；任一输入退化、
     *          平行 / 共面或交点不在三角形内时为 `false`
     *  @note 平行判据 `|det| <= kGeometryRelativeEpsilon * |e1| * |e2| * |d|`；`u` / `v` 的重心容差为
     *        `kGeometryZeroTolerance`（`u + v` 上界容差为 `2 * kGeometryZeroTolerance`），不夹取；`t` 夹取到定义域
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept;

    /**
     *  @brief 直线与三角形是否存在唯一交点
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return 与 `intersect(line, triangle, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与三角形平面的唯一交点（Möller–Trumbore，双面）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param triangle 三角形（任意表示）
     *  @param out 成功时写入 `t` / `u` / `v` / `point`；失败时不修改
     *  @return 有唯一交点且 `t` 在 `[0, +∞)` 内（容差内夹取）时为 `true`；退化、平行 / 共面、
     *          交点不在三角形内或落在射线反向时为 `false`
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept;

    /**
     *  @brief 射线与三角形是否存在唯一交点
     *  @param ray 射线
     *  @param triangle 三角形（任意表示）
     *  @return 与 `intersect(ray, triangle, out)` 同一判据，仅不接收出参
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与三角形平面的唯一交点（Möller–Trumbore，双面）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param triangle 三角形（任意表示）
     *  @param out 成功时写入 `t` / `u` / `v` / `point`；失败时不修改
     *  @return 有唯一交点且 `t` 在 `[0, 1]` 内（容差内夹取）时为 `true`；退化、平行 / 共面、
     *          交点不在三角形内或在线段外时为 `false`
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept;

    /**
     *  @brief 线段与三角形是否存在唯一交点
     *  @param segment 线段（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return 与 `intersect(segment, triangle, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    // ---------------------------------------------------------------- 3D 线性 × AABB
    /**
     *  @brief 直线与 AABB 的参数区间（slab）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param box 包围盒（任意表示）
     *  @param out 成功时写入 `t_near` / `t_far`（已与定义域求交）；失败时不修改
     *  @return slab 区间与线性定义域有交时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取盒子换算后的 `min` / `max` 与线性图元原点 `o`
     *        全部分量绝对值最大者；各轴边界向外扩 `tol`；`|d_i| <= kGeometryRelativeEpsilon * |d|` 视为该轴平行
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const AABB<DataStructure>& box, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与 AABB 是否有交（区间非空）
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return 与 `intersect(line, box, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 AABB 的参数区间（slab）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param box 包围盒（任意表示）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return slab 区间与 `[0, +∞)` 有交时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, AABB, out)`
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const AABB<DataStructure>& box, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与 AABB 是否有交（区间非空）
     *  @param ray 射线
     *  @param box 包围盒（任意表示）
     *  @return 与 `intersect(ray, box, out)` 同一判据，仅不接收出参
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 AABB 的参数区间（slab）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param box 包围盒（任意表示）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return slab 区间与 `[0, 1]` 有交时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, AABB, out)`
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与 AABB 是否有交（区间非空）
     *  @param segment 线段（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return 与 `intersect(segment, box, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    // ---------------------------------------------------------------- 3D 线性 × OBB
    /**
     *  @brief 直线与 OBB 的参数区间（局部坐标 slab）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param obb 有向包围盒（任意表示）
     *  @param out 成功时写入 `t_near` / `t_far`（已与定义域求交）；失败时不修改
     *  @return slab 区间与线性定义域有交时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note 在 OBB 局部坐标做与 AABB 相同的 slab（`lo_i = dot(o - center, axis_i)`、
     *        `ld_i = dot(d, axis_i)`，半尺寸各轴扩 `tol`，`t` 不变）；`CenterHalfExtentOrientation`
     *        由 `orientation.rotate(e_i)` 取轴；`tol = geometry_tolerance(scale)`，`scale` 取 OBB 的
     *        `center` / `half_extent` / 局部轴（朝向表示为四元数四个分量）与线性图元原点 `o` 全部分量绝对值最大者
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const OBB<DataStructure>& obb, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与 OBB 是否有交（区间非空）
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return 与 `intersect(line, obb, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 OBB 的参数区间（局部坐标 slab）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param obb 有向包围盒（任意表示）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return slab 区间与 `[0, +∞)` 有交时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, OBB, out)`
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const OBB<DataStructure>& obb, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与 OBB 是否有交（区间非空）
     *  @param ray 射线
     *  @param obb 有向包围盒（任意表示）
     *  @return 与 `intersect(ray, obb, out)` 同一判据，仅不接收出参
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 OBB 的参数区间（局部坐标 slab）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param obb 有向包围盒（任意表示）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return slab 区间与 `[0, 1]` 有交时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, OBB, out)`
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与 OBB 是否有交（区间非空）
     *  @param segment 线段（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return 与 `intersect(segment, obb, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;

    // ---------------------------------------------------------------- 3D 线性 × 球
    /**
     *  @brief 直线与球的参数区间
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param sphere 球
     *  @param out 成功时写入 `t_near` / `t_far`（已与定义域求交）；失败时不修改
     *  @return 判别式 `disc >= 0` 且与定义域有交时为 `true`；任一输入退化或相离时为 `false`
     *  @note 判别式不做容差放宽；相切时 `t_near == t_far` 合法；参数域边界容差为 `kGeometryZeroTolerance`
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Sphere& sphere, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与球是否相交
     *  @param line 直线（任意表示）
     *  @param sphere 球
     *  @return 与 `intersect(line, sphere, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Sphere& sphere) noexcept;

    /**
     *  @brief 射线与球的参数区间
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param sphere 球
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return 判别式 `disc >= 0` 且与 `[0, +∞)` 有交时为 `true`；退化、相离或交点在射线反向时为 `false`
     *  @note 判别式不做容差放宽；参数域边界容差为 `kGeometryZeroTolerance`
     */
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Sphere& sphere, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与球是否相交
     *  @param ray 射线
     *  @param sphere 球
     *  @return 与 `intersect(ray, sphere, out)` 同一判据，仅不接收出参
     */
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Sphere& sphere) noexcept;

    /**
     *  @brief 线段与球的参数区间
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param sphere 球
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return 判别式 `disc >= 0` 且与 `[0, 1]` 有交时为 `true`；退化、相离或交在线段外时为 `false`
     *  @note 判别式不做容差放宽；相切时 `t_near == t_far` 合法；参数域边界容差为 `kGeometryZeroTolerance`
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Sphere& sphere, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与球是否相交
     *  @param segment 线段（任意表示）
     *  @param sphere 球
     *  @return 与 `intersect(segment, sphere, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept;

    // ---------------------------------------------------------------- 3D 区域重叠
    /**
     *  @brief 两个 3D AABB 的区域重叠测试
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return 两盒在三轴上都重叠或容差内相切时为 `true`；任一输入退化或某轴分离超出容差时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取两盒换算后的 `min` / `max` 全部分量绝对值最大者
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 两个 3D OBB 的区域重叠测试（15 轴 SAT）
     *  @param obb_a 第一个有向包围盒（任意表示）
     *  @param obb_b 第二个有向包围盒（任意表示）
     *  @return 所有测试轴上的投影都重叠或容差内相切时为 `true`；任一输入退化或某轴分离时为 `false`
     *  @note 测试两 OBB 的各 3 根局部轴与 9 个叉积轴；`|axis|² <= kGeometryZeroToleranceSquared` 的叉积轴跳过；
     *        叉积轴归一化为单位向量后按世界距离与 `tol` 比较；`tol = geometry_tolerance(scale)`，
     *        `scale` 取两 OBB 的 `center` / `half_extent` / 局部轴（朝向表示为四元数四个分量）全部分量绝对值最大者
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief 两个球的区域重叠测试
     *  @param sphere_a 第一个球
     *  @param sphere_b 第二个球
     *  @return `distance_squared(c1, c2) <= (r1 + r2 + tol)²` 时为 `true`；任一输入退化时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取两球 `center` 全部分量与 `radius` 的绝对值最大者
     */
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere_a, const Sphere& sphere_b) noexcept;

    /**
     *  @brief 球与 AABB 的区域重叠测试
     *  @param sphere 球
     *  @param box 包围盒（任意表示）
     *  @return `distance_squared(box, sphere.center) <= (radius + tol)²` 时为 `true`；任一输入退化时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取球 `center` / `radius` 与盒换算后 `min` / `max` 全部分量绝对值最大者
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 球与 OBB 的区域重叠测试
     *  @param sphere 球
     *  @param obb 有向包围盒（任意表示）
     *  @return `distance_squared(obb, sphere.center) <= (radius + tol)²` 时为 `true`；任一输入退化时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取球 `center` / `radius` 与 OBB 的 `center` / `half_extent` /
     *        局部轴（朝向表示为四元数四个分量）全部分量绝对值最大者
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 球与平面的区域重叠测试
     *  @param sphere 球
     *  @param plane 平面（任意表示）
     *  @return `|dot(normal, center - plane.point)| <= (radius + tol) * |normal|`（`NormalAndOffset` 用
     *          `dot(normal, center) + offset`）时为 `true`；任一输入退化时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取球 `center` / `radius` 与平面 `normal` +
     *        `point`（或 `offset`）全部分量绝对值最大者
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 平面与三角形的区域重叠测试
     *  @param plane 平面（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return 三顶点带符号距离不全同侧且不全超出容差时为 `true`（跨过或容差内相切）；
     *          三值全 `> tol * |normal|` 或全 `< -tol * |normal|` 时为 `false`；任一输入退化时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取平面 `normal` + `point`（或 `offset`）与
     *        三角形全部顶点全部分量绝对值最大者
     */
    template <PlaneDataStructure PlaneDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Plane<PlaneDS>& plane, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 平面与 AABB 的区域重叠测试
     *  @param plane 平面（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return 中心到平面的距离不超过盒在该平面法向上的支撑半径加容差时为 `true`；任一输入退化时为 `false`
     *  @note 取 `c = (min + max) * 0.5`、`h = (max - min) * 0.5`，判据等价于
     *        `|signed(c)| <= |normal.x| * h.x + |normal.y| * h.y + |normal.z| * h.z + tol * |normal|`；
     *        `tol = geometry_tolerance(scale)`，`scale` 取平面 `normal` + `point`（或 `offset`）与盒换算后
     *        `min` / `max` 全部分量绝对值最大者
     */
    template <PlaneDataStructure PlaneDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Plane<PlaneDS>& plane, const AABB<DataStructure>& box) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/IntersectCalcImpl.hpp"
