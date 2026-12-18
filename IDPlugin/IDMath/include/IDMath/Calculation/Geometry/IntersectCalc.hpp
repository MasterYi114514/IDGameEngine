#pragma once

/**
 *  二维 / 三维图元相交层：结果类型与相交函数声明。
 *
 *  本头提供四组能力（全部 `ID_FORCEINLINE constexpr noexcept`，无分配、无异常、无 RTTI）：
 *  - 2D：线性图元（`Line` / `Ray` / `Segment`）两两求唯一交点与三态富结果、线性图元 × `Circle` 的参数区间、
 *    线性图元 × `Triangle` / `AABB` / `OBB` / `Polygon` 的参数区间（各 3 对）、两 `Circle` 求交点，
 *    `Circle` × `AABB` / `OBB` / `Triangle` / `Polygon` 的区域重叠，以及 `AABB`×`AABB`、`OBB`×`OBB`、
 *    `Triangle`×`Triangle`、`Triangle`×`AABB`、`Triangle`×`OBB`、`AABB`×`OBB`、
 *    `AABB` / `OBB` / `Triangle` × `Polygon`、`Polygon`×`Polygon` 的区域重叠；
 *  - 3D：线性图元两两（6 对）求唯一交点与三态富结果、线性图元 × `Plane` / `Triangle` / `AABB` / `OBB` /
 *    `Sphere`，`Plane`×`Plane` 的相交判定与交线富结果，`Frustum` × `Line` / `Ray` / `Segment` 的参数区间
 *    裁剪（`intersects` + `intersect(..., LinearInterval&)`）与 `Frustum` × `Plane` / `Triangle` / `AABB` /
 *    `OBB` / `Sphere` / `Frustum` 的区域重叠，以及 `AABB`×`AABB`、`OBB`×`OBB`、
 *    `Sphere`×`Sphere` / `AABB` / `OBB` / `Plane` / `Triangle`、`Plane`×`Triangle` / `AABB` / `OBB`、
 *    `Triangle`×`Triangle` / `AABB` / `OBB`、`AABB`×`OBB` 的区域重叠；
 *  - 结果类型：2D 的 `LinearIntersection` / `LinearInterval` / `CircleIntersection` /
 *    `LinearPairIntersection`，3D 的 `LinearIntersection` / `LinearTriangleIntersection` /
 *    `LinearInterval` / `LinearPairIntersection` / `PlanePairIntersection`。
 *
 *  统一语义（详见各函数文档块）：
 *  - 每个非区域重叠的 pair 提供 `intersects(...)` 与 `intersect(..., Out& out)` 两个重载，
 *    `intersects` 与 `intersect(out)` 共用同一判据辅助，`intersects` 不接收出参、也不重建见证点；
 *    唯一例外是 2D 线性图元 × `Polygon`：`intersects` 用奇偶填充的精确判定，`intersect(..., LinearInterval&)`
 *    给沿直线的跨越包络（凹多边形多个内部段不区分间隙，详见各函数文档块）；区域重叠类 pair 只提供 `intersects`；
 *  - 每对只提供一种实参顺序，与既有配对一致：`Circle` / 线性图元 / `Plane` 在前，随后依次为
 *    `Triangle`、`AABB`、`OBB`、`Polygon`（`AABB` 在 `OBB` 前，`Triangle` 在 `AABB` / `OBB` 前）；
 *    3D 的 `Frustum` 配对恒以 `Frustum` 在前（`Frustum` × 线性图元 / 区域 / `Frustum`）；
 *  - 退化输入（按 `GeometryTolerance.hpp` 与各图元 `is_degenerate`）返回 `false` 且不修改 `out`；
 *  - 非有限输入（NaN / ±Inf）一律失败：布尔入口返回 `false`，`intersect(..., out)` 不修改 `out`，
 *    富结果返回 `state == None` 且其余字段全部为 NaN（全部入口同一口径）；
 *  - 相交但没有唯一见证（共线、共面内重叠、线在平面内、平行等）返回 `false` 且不修改 `out`；
 *  - 参数定义域越界按 `kGeometryZeroTolerance` 夹取（越出该容差才判失败），夹取后仍按配对的扩展半径 /
 *    容差口径判相切；区域重叠与相切的容差为 `tol = geometry_tolerance(scale)`，容差内相切算相交，`scale`
 *    构成写在各函数文档块里；线性图元 × `Circle` / `Sphere` 的相切判定与 `Circle`×`Circle` / `Sphere`×`Sphere`
 *    同一相对容差口径（圆心 / 球心到线性图元（含参数定义域）的距离不超过 `radius + tol`）；容差内相切的
 *    单点见证不保证精确落在圆面 / 球面上（容差内的近似单点：`Circle`×`Circle` 由两圆标准求交式给出，
 *    线性 × 圆 / 球取切点参数或定义域内最近点参数）；
 *  - `Polygon` 按偶数-奇数填充语义（边界含容差）与边相交判定：`AABB` / `OBB` / `Triangle` × `Polygon`
 *    为 O(n)（n 为多边形顶点数）、`Polygon`×`Polygon` 为 O(n·m)、线性图元 × `Polygon` 的 `intersects`
 *    与 `intersect(..., LinearInterval&)` 均为 O(n)，均无分配。
 *
 *  三态富结果：
 *  - `ID::Math::IntersectionState` 是全部富结果共用的状态词汇：`None`（公共点集合为空：相离、平行不重合、
 *    异面、退化 / 非有限输入）、`Point`（公共点集合是唯一一点）、`Line`（公共点集合是一条直线，只由
 *    `Plane`×`Plane` 相交成线产生）、`Overlap`（共线 / 共面重叠且至少一方有界，给出双方参数区间）、
 *    `Coincident`（两图元点集完全相同）；`Count` 是哨兵，不是几何状态。
 *  - 富结果入口统一命名为 `intersect_pair(...)`，按值返回小 POD（2D / 3D 线性两两为
 *    `LinearPairIntersection`，3D `Plane`×`Plane` 为 `PlanePairIntersection`）；字段语义与见证选法写在各结果
 *    类型文档块里。它**不改变** `intersects` / `intersect(..., out)` 的语义：后两者仍只表达“唯一交点 /
 *    唯一见证”，共线、共面、平行、异面与相离均返回 `false`。
 *  - 布尔 / 区间入口：3D 线性两两的 `intersects` / `intersect(..., LinearIntersection&)`，2D 线性 ×
 *    `Triangle` / `AABB` / `OBB` / `Polygon` 的 `intersects` / `intersect(..., LinearInterval&)`，
 *    3D `Plane`×`Plane` 的 `intersects`，3D `Sphere`×`Triangle` 的 `intersects`。
 *  - 全部入口对 NaN / ±Inf 输入一律按失败处理：布尔入口返回 `false`，`intersect(..., out)` 不修改 `out`，
 *    富结果返回 `state == None` 且数值与见证字段全部为 NaN 的结果。
 *
 *  实现放在 `IDMath/Detail/IntersectCalcImpl.hpp`（本头末尾包含）。容差口径的唯一来源是
 *  `IDMath/Calculation/Geometry/GeometryTolerance.hpp`，消费者不要另定 eps。
 */

#include <cstdint>
#include <type_traits>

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

namespace ID::Math
{
    /**
     *  @brief 富结果相交入口的公共状态词汇：两图元公共点集合的形态
     *  @note 枚举只描述“公共点集合是什么”，不是错误码；成功 / 失败由布尔入口的返回值与富结果的
     *        `state == None` 加字段是否为 NaN 区分。`None` 覆盖相离、平行不重合、异面、退化与非有限输入；
     *        `Line` 只由 `Plane`×`Plane` 相交成线产生；`Coincident` 表示两图元的点集完全相同（两条同线、
     *        同一射线、同一线段、同一平面）；`Count` 是哨兵，不是合法几何状态。
     */
    enum class IntersectionState : std::uint8_t
    {
        None       = 0,   // 公共点集合为空
        Point      = 1,   // 公共点集合是唯一一点
        Line       = 2,   // 公共点集合是一条直线（仅 Plane × Plane）
        Overlap    = 3,   // 共线 / 共面重叠，至少一方有界
        Coincident = 4,   // 两图元点集完全相同

        Count      = 5,   // 哨兵：合法状态个数，不是几何状态
    };

    static_assert(sizeof(IntersectionState) == sizeof(std::uint8_t),
                  "IntersectionState 的底层类型必须是 std::uint8_t，否则与富结果的布局契约不符");
} // namespace ID::Math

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
     *  @brief 沿线性图元的参数区间（线性 × 圆 / 三角形 / AABB / OBB / 多边形的进入 / 离开参数）
     *  @note 已与线性图元的参数定义域求交，`t_near <= t_far`；两端均为有限值
     *        （被交图元有界，裁剪必给出有限参数；极端量级导致的溢出按非有限输入失败）；
     *        相切不保证两端相等：线性 × 圆 / 球在容差内相切（含 `disc > 0` 但两实根整体落在有界定义域之外、
     *        改判定义域内最近点的情形）时给单点区间（`t_near == t_far`），该参数点是容差内的近似见证，
     *        不保证精确落在圆面 / 球面上（与两圆 / 两球容差内相切的见证同口径）；线性 × 多边形给包络两端
     *        外扩容差后的区间；线性 × 多边形时 `[t_near, t_far]` 是沿所在直线与闭合边界相交参数的包络
     *        （两端外扩 `tol / |d|`），是填充内参数集合的超集：凹多边形有多个内部段时不区分间隙，
     *        需要精确判定时用 `intersects`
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

    /**
     *  @brief 两条 2D 线性图元的三态相交结果（按值返回的小 POD）
     *  @note 字段语义（`state` 取自 `ID::Math::IntersectionState`；2D 线性对不产生 `Line`）：
     *        - `Point`：唯一公共点；`t_near == t_far`、`s_near == s_far` 是该点在两侧图元上的参数，
     *          `point_a` / `point_b` 是按各自参数在两侧图元上重建的交点；
     *        - `Overlap` / `Coincident`：共线公共集合；`t_near` / `t_far` 与 `s_near` / `s_far` 是它在两侧
     *          参数域上的闭区间（无界侧取 `±infinity`），`Coincident` 表示两个点集完全相同；
     *          `point_a` / `point_b` 是公共集合上的同一点（取 A 参数区间内最靠近 `0` 的参数
     *          `clamp(0, t_near, t_far)` 对应的点）；
     *        - `None`：无公共点；`t_near == t_far`、`s_near == s_far` 是两侧**最近点**的参数，
     *          `distance_squared` 是最近距离平方，`point_a` / `point_b` 是最近点对见证；
     *        `distance_squared` 在 `Point` / `Overlap` / `Coincident` 时为 `0`；退化或含 NaN / ±Inf 的输入
     *        得到 `state == None` 且其余字段全部为 NaN 的结果。纯数据：无成员函数、平凡可拷贝、
     *        standard layout，共 40 字节（`state` 后有 3 字节对齐填充）
     */
    struct LinearPairIntersection
    {
        IntersectionState state            = IntersectionState::None;
        float             t_near           = 0.0f;
        float             t_far            = 0.0f;
        float             s_near           = 0.0f;
        float             s_far            = 0.0f;
        float             distance_squared = 0.0f;
        Position          point_a          = {};
        Position          point_b          = {};
    };

    static_assert(std::is_trivially_copyable_v<LinearPairIntersection> && std::is_standard_layout_v<LinearPairIntersection>,
                  "LinearPairIntersection（2D）必须是平凡可拷贝的 standard layout 小 POD，否则按值返回与跨模块传递失效");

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
     *  @return 圆心到所在直线的距离不超过 `radius + tol` 且区间与直线定义域有交时为 `true`；
     *          任一输入退化、相离或在容差外与定义域无交时为 `false`
     *  @note 相切判定用与 `Circle`×`Circle` / `Sphere`×`Sphere` 同一相对容差口径：圆心到直线（含参数
     *        定义域）点集的距离不超过 `radius + tol`，等价于判别式 `disc >= -4 * a * tol * (2 * radius + tol)`；
     *        `disc > 0` 时给两个实根之间的区间，`disc <= 0`（容差内相切）时给切点单点区间
     *        （`t_near == t_far == -b / (2 a)`，是容差内的近似见证，不保证精确落在圆面上）；直线定义域无界，
     *        参数域不越界；`tol = geometry_tolerance(scale)`，`scale` 取线性图元原点 / 方向与圆 `center` /
     *        `radius` 全部分量绝对值最大者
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
     *  @return 圆心到所在直线的距离不超过 `radius + tol` 且与射线定义域有交时为 `true`；退化、相离或
     *          定义域内最近点距离超过 `radius + tol` 时为 `false`
     *  @note 相切判定、`tol` 与 `scale` 构成同 `intersect(Line, Circle, out)`（射线原点被视为线性图元原点）：
     *        圆心到射线（含参数定义域）点集的距离不超过 `radius + tol` 即命中；`disc <= 0`（容差内相切）或
     *        `disc > 0` 但两实根整体落在定义域外时，取定义域内最近点参数 `clamp(-b / (2 a), 0, +∞)`，仅当
     *        该点距离不超过 `radius + tol` 时给该点单点区间（切点落在射线反向时不得当成交点，单点是容差内
     *        的近似见证）；参数域边界按 `kGeometryZeroTolerance` 夹取，夹取后仍按 `radius + tol` 判相切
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
     *  @return 圆心到所在直线的距离不超过 `radius + tol` 且与线段定义域有交时为 `true`；退化、相离或
     *          定义域内最近点距离超过 `radius + tol` 时为 `false`
     *  @note 相切判定、`tol` 与 `scale` 构成同 `intersect(Line, Circle, out)`（线段起点被视为线性图元原点）：
     *        圆心到线段（含参数定义域）点集的距离不超过 `radius + tol` 即命中；`disc <= 0`（容差内相切）或
     *        `disc > 0` 但两实根整体落在定义域外时，取定义域内最近点参数 `clamp(-b / (2 a), 0, 1)`，仅当
     *        该点距离不超过 `radius + tol` 时给该点单点区间（单点是容差内的近似见证）；参数域边界按
     *        `kGeometryZeroTolerance` 夹取，夹取后仍按 `radius + tol` 判相切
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
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取两圆 `center` 全部分量与 `radius` 的绝对值最大者；
     *        半径比较为 `|r_a - r_b| - tol <= distance <= r_a + r_b + tol`（外离侧放宽到 `r_a + r_b + tol`、
     *        内含侧放宽到 `|r_a - r_b| - tol`）；容差内相切时 `point0` / `point1` 取自两圆标准求交式，
     *        是容差内的近似单点，**不保证精确落在圆面上**
     */
    ID_FORCEINLINE constexpr bool intersect(const Circle& circle_a, const Circle& circle_b, CircleIntersection& out) noexcept;

    /**
     *  @brief 两圆是否相交
     *  @param circle_a 第一个圆
     *  @param circle_b 第二个圆
     *  @return 与 `intersect(circle_a, circle_b, out)` 共用同一判据（圆心距满足 `|r_a - r_b| - tol <= distance
     *          <= r_a + r_b + tol`），但不重建两个交点见证；圆心重合或容差外相离 / 包含时为 `false`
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
     *  @note 边法向按未单位化向量使用，容差折算为 `tol * |法向|`（与归一化后比较等价，避免每轴归一化除法）；
     *        退化边法向（`|法向|² <= kGeometryZeroToleranceSquared`）跳过；`tol = geometry_tolerance(scale)`，
     *        `scale` 取两三角形全部顶点分量绝对值最大者
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 2D 三角形与 AABB 的区域重叠测试（SAT，5 根轴）
     *  @param triangle 三角形（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return AABB 的世界两轴与三角形三条边法向上都未在容差外分离时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 投影与容差折算口径同 `intersects(Triangle, Triangle)`；`tol = geometry_tolerance(scale)`，
     *        `scale` 取三角形全顶点与盒换算后 `min` / `max` 全部分量绝对值最大者
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 2D 三角形与 OBB 的区域重叠测试（SAT，5 根轴）
     *  @param triangle 三角形（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return OBB 的两根局部轴与三角形三条边法向上都未在容差外分离时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 投影与容差口径同 `intersects(Triangle, AABB)`；`tol = geometry_tolerance(scale)`，`scale` 取
     *        三角形全顶点与 OBB 的 `center` / `half_extent` / 局部轴（`CenterAndXAxis` 只取 `axis_x`）
     *        全部分量绝对值最大者
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 2D AABB 与 OBB 的区域重叠测试（SAT，4 根轴）
     *  @param box 包围盒（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return AABB 的世界两轴与 OBB 的两根局部轴上投影都未在容差外分离时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取盒换算后 `min` / `max` 与 OBB 的 `center` /
     *        `half_extent` / 局部轴（`CenterAndXAxis` 只取 `axis_x`）全部分量绝对值最大者
     */
    template <AABBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box, const OBB<DataStructureB>& obb) noexcept;

    /**
     *  @brief 2D AABB 与多边形的区域重叠测试
     *  @param box 包围盒（任意表示）
     *  @param polygon 多边形（偶数-奇数填充，边界含容差）
     *  @return 多边形某个顶点落在容差扩张后的盒内、或盒的某个角点落在多边形填充内、或某条多边形边
     *          与容差扩张后的盒相交时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 边与盒的相交判定用局部坐标 slab（与线性 × AABB 同一裁剪核）；`tol = geometry_tolerance(scale)`，
     *        `scale` 取盒换算后 `min` / `max` 与多边形全部顶点全部分量绝对值最大者；复杂度 O(n)，无分配
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructure>& box, const Polygon& polygon) noexcept;

    /**
     *  @brief 2D OBB 与多边形的区域重叠测试
     *  @param obb 有向包围盒（任意表示）
     *  @param polygon 多边形（偶数-奇数填充，边界含容差）
     *  @return 判据同 `intersects(AABB, Polygon)`（在 OBB 局部坐标下判定）；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 局部轴假定正交单位（与 2D OBB 的既有前提一致）；`tol = geometry_tolerance(scale)`，`scale` 取
     *        多边形全顶点与 OBB 的 `center` / `half_extent` / 局部轴（`CenterAndXAxis` 只取 `axis_x`）
     *        全部分量绝对值最大者；复杂度 O(n)，无分配
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept;

    /**
     *  @brief 2D 三角形与多边形的区域重叠测试
     *  @param triangle 三角形（任意表示）
     *  @param polygon 多边形（偶数-奇数填充，边界含容差）
     *  @return 多边形某个顶点落在三角形内、或三角形某个顶点落在多边形填充内、或某条多边形边与三角形
     *          相交时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 边与三角形的相交判定用半空间裁剪核（与线性 × 三角形同一口径）；三个子判据的容差都由被调用的
     *        图元运算按自己的 `scale` 构成给出（`TriangleCalc::contains`、`PolygonCalc::contains`、
     *        `intersect(Linear, Triangle, LinearInterval&)` 各自的 `geometry_tolerance(scale)`）；
     *        复杂度 O(n)，无分配
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept;

    /**
     *  @brief 2D 多边形与多边形的区域重叠测试
     *  @param polygon_a 第一个多边形
     *  @param polygon_b 第二个多边形
     *  @return A 的某个顶点落在 B 的填充内、或 B 的某个顶点落在 A 的填充内、或某对边的最近距离
     *          不超过 `tol` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 顶点包含用 `PolygonCalc::contains`（偶数-奇数规则带容差），边与边相交由最近距离为 `0` 覆盖；
     *        `tol = geometry_tolerance(scale)`，`scale` 取两多边形全部顶点全部分量绝对值最大者；
     *        复杂度 O(n·m)，无分配
     */
    ID_FORCEINLINE constexpr bool intersects(const Polygon& polygon_a, const Polygon& polygon_b) noexcept;

    // ---------------------------------------------------------------- 2D 圆 × 区域
    /**
     *  @brief 圆与 2D AABB 的区域重叠测试
     *  @param circle 圆（填充圆盘）
     *  @param box 包围盒（任意表示，填充区域含边界）
     *  @return `distance_squared(box, circle.center) <= (radius + tol)²` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取圆 `center` / `radius` 与盒换算后 `min` / `max`
     *        全部分量绝对值最大者；圆心到盒的距离平方逐轴夹取计算，不开方
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 圆与 2D OBB 的区域重叠测试
     *  @param circle 圆（填充圆盘）
     *  @param obb 有向包围盒（任意表示，填充区域含边界）
     *  @return 圆心到 OBB 的距离平方不超过 `(radius + tol)²` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 圆心先换算到 OBB 局部坐标再逐轴夹取求距离平方；局部轴假定正交单位（与 2D OBB 的既有前提
     *        一致）；`tol = geometry_tolerance(scale)`，`scale` 取圆 `center` / `radius` 与 OBB 的 `center` /
     *        `half_extent` / 局部轴（`CenterAndXAxis` 只取 `axis_x`）全部分量绝对值最大者
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 圆与 2D 三角形的区域重叠测试
     *  @param circle 圆（填充圆盘）
     *  @param triangle 三角形（任意表示，填充区域含边界）
     *  @return `distance_squared(triangle, circle.center) <= (radius + tol)²` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 判据覆盖圆心在三角形内、圆盘包含整三角形与容差内相切；`tol = geometry_tolerance(scale)`，
     *        `scale` 取圆 `center` / `radius` 与三角形全部顶点全部分量绝对值最大者
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 圆与 2D 多边形的区域重叠测试
     *  @param circle 圆（填充圆盘）
     *  @param polygon 多边形（偶数-奇数填充，边界含容差）
     *  @return `distance_squared(polygon, circle.center) <= (radius + tol)²` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 圆心在多边形填充内时距离平方为 `0`；`tol = geometry_tolerance(scale)`，`scale` 取圆 `center` /
     *        `radius` 与多边形全部顶点全部分量绝对值最大者；复杂度 O(n)，无分配
     */
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const Polygon& polygon) noexcept;

    // ---------------------------------------------------------------- 2D 线性 × 多边形
    /**
     *  @brief 直线与 2D 多边形的参数区间
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param polygon 多边形（偶数-奇数填充，边界含容差）
     *  @param out 成功时写入 `t_near` / `t_far`（已与直线定义域求交，`t_near <= t_far`）；失败时不修改
     *  @return 直线与多边形填充区域相交或容差内近接触时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 结果语义是沿直线的**包络**（凸多边形下与填充内的参数集合一致）：逐边收集与闭合边界的相交参数
     *        （普通跨越按半开奇偶规则；与所在直线共线的边把两端参数都计入，使正反向直线给出同一区间），
     *        取外包 `[t_low, t_high]` 后两端各沿参数轴外扩 `tol / |d|`；外扩后两端非有限时按失败处理；
     *        没有任何相交参数（相离或与边相切的退化情形）时退回 `closest_points(linear, polygon)`，最近距离
     *        平方不超过 `tol²` 时以最近点参数给退化区间。**凹多边形限制**：多个内部段时不区分间隙，
     *        结果是填充内参数集合的超集（缺口内的线段也可能落入区间）；奇偶填充的精确判定用
     *        `intersects(line, polygon)`；`tol = geometry_tolerance(scale)`，`scale` 取直线原点 / 方向与
     *        多边形全部顶点全部分量绝对值最大者；参数域边界夹取用 `kGeometryZeroTolerance`；复杂度 O(n)，无分配
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Polygon& polygon, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与 2D 多边形是否相交（奇偶填充精确判定）
     *  @param line 直线（任意表示）
     *  @param polygon 多边形（偶数-奇数填充）
     *  @return 直线（含定义域）与闭合填充区域的最近距离不超过 `tol` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 判据为 `closest_points(line, polygon).distance_squared <= tol²`，用奇偶填充的精确判定
     *        （直线原点在填充内时距离为 `0`，否则是到闭合边界的距离）；与 `intersect(line, polygon, out)` 的
     *        包络语义不同：凹多边形下本函数不把缺口内的部分误判为相交；`tol` 与 `scale` 构成同
     *        `intersect(line, polygon, out)`；复杂度 O(n)，无分配
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Polygon& polygon) noexcept;

    /**
     *  @brief 射线与 2D 多边形的参数区间
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param polygon 多边形（偶数-奇数填充，边界含容差）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return 射线与多边形填充区域相交或容差内近接触时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 包络语义、凹多边形限制与 `scale` 构成同 `intersect(Line, Polygon, out)`（射线原点被视为线性图元原点）；复杂度 O(n)
     */
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Polygon& polygon, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与 2D 多边形是否相交（奇偶填充精确判定）
     *  @param ray 射线
     *  @param polygon 多边形（偶数-奇数填充）
     *  @return 射线（含定义域）与闭合填充区域的最近距离不超过 `tol` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 判据与精度口径同 `intersects(line, polygon)`（奇偶填充精确判定，不用包络）；
     *        `tol` 与 `scale` 构成同 `intersect(ray, polygon, out)`
     */
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Polygon& polygon) noexcept;

    /**
     *  @brief 线段与 2D 多边形的参数区间
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param polygon 多边形（偶数-奇数填充，边界含容差）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return 线段与多边形填充区域相交或容差内近接触时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 包络语义、凹多边形限制与 `scale` 构成同 `intersect(Line, Polygon, out)`（线段起点被视为线性图元原点）；复杂度 O(n)
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Polygon& polygon, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与 2D 多边形是否相交（奇偶填充精确判定）
     *  @param segment 线段（任意表示）
     *  @param polygon 多边形（偶数-奇数填充）
     *  @return 线段（含定义域）与闭合填充区域的最近距离不超过 `tol` 时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 判据与精度口径同 `intersects(line, polygon)`（奇偶填充精确判定，不用包络）；
     *        `tol` 与 `scale` 构成同 `intersect(segment, polygon, out)`
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept;

    // ---------------------------------------------------------------- 2D 线性两两（三态富结果）
    /**
     *  @brief 两条直线的三态相交分析
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `LinearPairIntersection`：不平行且唯一交点落在两个定义域内（容差内夹取）时为 `Point`；
     *          平行共线时按公共集合给出 `Overlap` / `Coincident`，公共集合退化为单点时给 `Point`，区间在
     *          `kGeometryZeroTolerance` 外分离时给 `None`；平行不共线或交点越出定义域时为 `None` 并给出
     *          最近点对的参数、见证与距离平方；任一输入退化或含 NaN / ±Inf 时 `state == None` 且其余
     *          字段全为 NaN
     *  @note 平行判据与 `intersect(line_a, line_b, out)` 相同：`|cross(d1, d2)| <= kGeometryRelativeEpsilon * |d1| * |d2|`；
     *        共线判据是第二条原点到底一条所在直线的垂直距离不超过 `tol = geometry_tolerance(scale)`，
     *        `scale` 取两侧原点与方向全部分量绝对值最大者；`None` 的最近点对取自 `ProximityCalc` 的
     *        `closest_points(line_a, line_b)`（同一见证与参数口径）
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 直线与射线的三态相交分析
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          `t_*` 沿直线、`s_*` 沿射线
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与线段的三态相交分析
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          `t_*` 沿直线、`s_*` 沿线段
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两射线的三态相交分析
     *  @param ray_a 第一条射线（参数域 `[0, +∞)`）
     *  @param ray_b 第二条射线（参数域 `[0, +∞)`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`
     */
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 射线与线段的三态相交分析
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          `t_*` 沿射线、`s_*` 沿线段
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两线段的三态相交分析
     *  @param segment_a 第一条线段（任意表示，参数域 `[0, 1]`）
     *  @param segment_b 第二条线段（任意表示，参数域 `[0, 1]`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          共线重叠给 `Overlap`，同一点集（同一线段）给 `Coincident`，仅端点相切给 `Point`
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    // ---------------------------------------------------------------- 2D 线性 × 三角形
    /**
     *  @brief 直线与 2D 三角形的参数区间（半空间裁剪）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param triangle 三角形（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与直线定义域求交，`t_near <= t_far`）；失败时不修改
     *  @return 直线与三角形有交或容差内相切时为 `true`；任一输入退化或与三角形在容差外分离时为 `false`
     *  @note 三条边各按单位内法向做半空间裁剪，边界向外扩 `tol = geometry_tolerance(scale)`，`scale` 取
     *        直线原点与三角形全部顶点全部分量绝对值最大者；参数域边界夹取用 `kGeometryZeroTolerance`
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Triangle<DataStructure>& triangle, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与 2D 三角形是否相交
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return 与 `intersect(line, triangle, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与 2D 三角形的参数区间（半空间裁剪）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param triangle 三角形（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return 射线与三角形有交或容差内相切时为 `true`；任一输入退化或相离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, Triangle, out)`（射线原点被视为线性图元原点）
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Triangle<DataStructure>& triangle, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与 2D 三角形是否相交
     *  @param ray 射线
     *  @param triangle 三角形（任意表示）
     *  @return 与 `intersect(ray, triangle, out)` 同一判据，仅不接收出参
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与 2D 三角形的参数区间（半空间裁剪）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param triangle 三角形（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return 线段与三角形有交或容差内相切时为 `true`；任一输入退化或相离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, Triangle, out)`（线段起点被视为线性图元原点）
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与 2D 三角形是否相交
     *  @param segment 线段（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return 与 `intersect(segment, triangle, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    // ---------------------------------------------------------------- 2D 线性 × AABB
    /**
     *  @brief 直线与 2D AABB 的参数区间（slab）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param box 包围盒（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与直线定义域求交）；失败时不修改
     *  @return 直线与盒有交或容差内相切时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取盒子换算后的 `min` / `max` 与直线原点全部分量
     *        绝对值最大者；各轴边界向外扩 `tol`；`|d_i| <= kGeometryRelativeEpsilon * |d|` 视为该轴平行；
     *        参数域边界夹取用 `kGeometryZeroTolerance`
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const AABB<DataStructure>& box, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与 2D AABB 是否相交
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return 与 `intersect(line, box, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 2D AABB 的参数区间（slab）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param box 包围盒（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return 射线与盒有交或容差内相切时为 `true`；任一输入退化或相离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, AABB, out)`（射线原点被视为线性图元原点）
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const AABB<DataStructure>& box, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与 2D AABB 是否相交
     *  @param ray 射线
     *  @param box 包围盒（任意表示）
     *  @return 与 `intersect(ray, box, out)` 同一判据，仅不接收出参
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 2D AABB 的参数区间（slab）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param box 包围盒（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return 线段与盒有交或容差内相切时为 `true`；任一输入退化或相离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, AABB, out)`（线段起点被视为线性图元原点）
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与 2D AABB 是否相交
     *  @param segment 线段（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return 与 `intersect(segment, box, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    // ---------------------------------------------------------------- 2D 线性 × OBB
    /**
     *  @brief 直线与 2D OBB 的参数区间（局部坐标 slab）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param obb 有向包围盒（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与直线定义域求交）；失败时不修改
     *  @return 直线与盒有交或容差内相切时为 `true`；任一输入退化或某轴在容差外分离时为 `false`
     *  @note 先把线性图元的原点与方向换算到 OBB 局部坐标（`lo_i = dot(o - center, axis_i)`、
     *        `ld_i = dot(d, axis_i)`，`t` 不变）再做与 AABB 相同的 slab 裁剪，半尺寸各轴扩 `tol`；
     *        `CenterAndXAxis` 由 `ccw(axis_x)` 还原局部 Y 轴；`tol = geometry_tolerance(scale)`，`scale`
     *        取 OBB 的 `center` / `half_extent` / 局部轴（`CenterAndXAxis` 只取 `axis_x`，其局部 Y 轴分量与
     *        之等幅）与直线原点全部分量绝对值最大者；局部轴假定正交单位（与 2D OBB 的 `contains` 及
     *        既有 OBB×OBB 相交同一前提）；参数域边界夹取用 `kGeometryZeroTolerance`
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const OBB<DataStructure>& obb, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与 2D OBB 是否相交
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return 与 `intersect(line, obb, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 2D OBB 的参数区间（局部坐标 slab）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param obb 有向包围盒（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return 射线与盒有交或容差内相切时为 `true`；任一输入退化或相离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, OBB, out)`（射线原点被视为线性图元原点）
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const OBB<DataStructure>& obb, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与 2D OBB 是否相交
     *  @param ray 射线
     *  @param obb 有向包围盒（任意表示）
     *  @return 与 `intersect(ray, obb, out)` 同一判据，仅不接收出参
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 2D OBB 的参数区间（局部坐标 slab）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param obb 有向包围盒（任意表示，填充区域含边界）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交）；失败时不修改
     *  @return 线段与盒有交或容差内相切时为 `true`；任一输入退化或相离时为 `false`
     *  @note 容差与 `scale` 构成同 `intersect(Line, OBB, out)`（线段起点被视为线性图元原点）
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与 2D OBB 是否相交
     *  @param segment 线段（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return 与 `intersect(segment, obb, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;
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
     *  @brief 沿线性图元的参数区间（线性 × AABB / OBB / 球 / 视锥）
     *  @note 已与线性图元的参数定义域求交，`t_near <= t_far`；两端均为有限值（盒与球有界，裁剪必给出
     *        有限参数；极端量级导致的溢出按非有限输入失败；唯一例外是 `Frustum` 无界时端点可为 `±infinity`，
     *        见 `intersect(Frustum, Linear, LinearInterval&)` 各条）；线性 × 球在容差内相切（含 `disc > 0` 但两实根
     *        整体落在有界定义域之外、改判定义域内最近点的情形）时给单点区间（`t_near == t_far`），该参数点是
     *        容差内的近似见证，不保证精确落在球面上（与两球容差内相切的见证同口径）；线性 × AABB / OBB 的
     *        slab 相切不保证两端相等
     */
    struct LinearInterval
    {
        float t_near;
        float t_far;
    };

    /**
     *  @brief 两条 3D 线性图元的三态相交结果（按值返回的小 POD）
     *  @note 字段语义（`state` 取自 `ID::Math::IntersectionState`；3D 线性对不产生 `Line`）：
     *        - `Point`：唯一公共点；`t_near == t_far`、`s_near == s_far` 是该点在两侧图元上的参数，
     *          `point_a` / `point_b` 是按各自参数在两侧图元上重建的交点；
     *        - `Overlap` / `Coincident`：共线公共集合；`t_near` / `t_far` 与 `s_near` / `s_far` 是它在两侧
     *          参数域上的闭区间（无界侧取 `±infinity`），`Coincident` 表示两个点集完全相同；
     *          `point_a` / `point_b` 是公共集合上的同一点（取 A 参数区间内最靠近 `0` 的参数
     *          `clamp(0, t_near, t_far)` 对应的点）；
     *        - `None`：无公共点（相离、平行不共线、异面）；`t_near == t_far`、`s_near == s_far` 是两侧
     *          **最近点**的参数，`distance_squared` 是最近距离平方（异面与平行不共线时为两图元间最小
     *          距离平方），`point_a` / `point_b` 是最近点对见证；
     *        `distance_squared` 在 `Point` / `Overlap` / `Coincident` 时为 `0`；退化或含 NaN / ±Inf 的输入
     *        得到 `state == None` 且其余字段全部为 NaN 的结果。纯数据：无成员函数、平凡可拷贝、
     *        standard layout，共 48 字节（`state` 后有 3 字节对齐填充）
     */
    struct LinearPairIntersection
    {
        IntersectionState state            = IntersectionState::None;
        float             t_near           = 0.0f;
        float             t_far            = 0.0f;
        float             s_near           = 0.0f;
        float             s_far            = 0.0f;
        float             distance_squared = 0.0f;
        Position          point_a          = {};
        Position          point_b          = {};
    };

    static_assert(std::is_trivially_copyable_v<LinearPairIntersection> && std::is_standard_layout_v<LinearPairIntersection>,
                  "LinearPairIntersection（3D）必须是平凡可拷贝的 standard layout 小 POD，否则按值返回与跨模块传递失效");

    /**
     *  @brief 两张 3D 平面的相交结果（按值返回的小 POD）
     *  @note `state`（取自 `ID::Math::IntersectionState`）：`None` 平行不重合，`Coincident` 两平面重合，
     *        `Line` 相交成一条直线。只有 `state == Line` 时 `point` 与 `direction` 有意义：`direction`
     *        是交线的单位方向 `normalize(cross(n_a, n_b))`（朝向由输入平面顺序决定），`point` 是交线上离
     *        **世界原点**最近的点（原点在交线上的正交投影；确定性选法，与平面表示和法向长度无关）；
     *        `None` / `Coincident` 时 `point` 与 `direction` 均为 NaN。退化或含 NaN / ±Inf 的输入得到
     *        `state == None` 且其余字段全部为 NaN 的结果。纯数据：无成员函数、平凡可拷贝、standard layout，
     *        共 28 字节（`state` 后有 3 字节对齐填充）
     */
    struct PlanePairIntersection
    {
        IntersectionState state     = IntersectionState::None;
        Position          point     = {};
        Vec3              direction = {};
    };

    static_assert(std::is_trivially_copyable_v<PlanePairIntersection> && std::is_standard_layout_v<PlanePairIntersection>,
                  "PlanePairIntersection 必须是平凡可拷贝的 standard layout 小 POD，否则按值返回与跨模块传递失效");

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
     *  @return 与 `intersect(line, plane, out)` 共用同一判据（平行判据 + 参数定义域夹取），但不重建交点见证
     *          `point`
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
     *  @return 与 `intersect(ray, plane, out)` 共用同一判据，但不重建交点见证 `point`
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
     *  @return 与 `intersect(segment, plane, out)` 共用同一判据，但不重建交点见证 `point`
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
     *  @return 球心到所在直线的距离不超过 `radius + tol` 且与定义域有交时为 `true`；任一输入退化或相离时为 `false`
     *  @note 相切判定用与 `Circle`×`Circle` / `Sphere`×`Sphere` 同一相对容差口径：球心到直线（含参数
     *        定义域）点集的距离不超过 `radius + tol`，等价于判别式 `disc >= -4 * a * tol * (2 * radius + tol)`；
     *        `disc > 0` 时给两个实根之间的区间，`disc <= 0`（容差内相切）时给切点单点区间
     *        （`t_near == t_far == -b / (2 a)`，是容差内的近似见证，不保证精确落在球面上）；直线定义域无界，
     *        参数域不越界；`tol = geometry_tolerance(scale)`，`scale` 取线性图元原点 / 方向与球 `center` /
     *        `radius` 全部分量绝对值最大者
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
     *  @return 球心到所在直线的距离不超过 `radius + tol` 且与 `[0, +∞)` 有交时为 `true`；退化、相离或定义域内最近点距离超过 `radius + tol` 时为 `false`
     *  @note 相切判定、`tol` 与 `scale` 构成同 `intersect(Line, Sphere, out)`（射线原点被视为线性图元原点）：
     *        球心到射线（含参数定义域）点集的距离不超过 `radius + tol` 即命中；`disc <= 0`（容差内相切）或
     *        `disc > 0` 但两实根整体落在定义域外时，取定义域内最近点参数 `clamp(-b / (2 a), 0, +∞)`，仅当
     *        该点距离不超过 `radius + tol` 时给该点单点区间（切点落在射线反向时不得当成交点，单点是容差内
     *        的近似见证）；参数域边界按 `kGeometryZeroTolerance` 夹取，夹取后仍按 `radius + tol` 判相切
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
     *  @return 球心到所在直线的距离不超过 `radius + tol` 且与 `[0, 1]` 有交时为 `true`；退化、相离或定义域内最近点距离超过 `radius + tol` 时为 `false`
     *  @note 相切判定、`tol` 与 `scale` 构成同 `intersect(Line, Sphere, out)`（线段起点被视为线性图元原点）：
     *        球心到线段（含参数定义域）点集的距离不超过 `radius + tol` 即命中；`disc <= 0`（容差内相切）或
     *        `disc > 0` 但两实根整体落在定义域外时，取定义域内最近点参数 `clamp(-b / (2 a), 0, 1)`，仅当
     *        该点距离不超过 `radius + tol` 时给该点单点区间（单点是容差内的近似见证）；参数域边界按
     *        `kGeometryZeroTolerance` 夹取，夹取后仍按 `radius + tol` 判相切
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
     *        所有轴按未单位化向量使用，容差折算为 `tol * |axis|`（等价于归一化为单位向量后按世界距离与 `tol`
     *        比较）；`tol = geometry_tolerance(scale)`，`scale` 取两 OBB 的 `center` / `half_extent` / 局部轴
     *        （朝向表示为四元数四个分量）全部分量绝对值最大者；局部轴的正交单位性是 OBB 的既有输入前提
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief 平面与 OBB 的区域重叠测试
     *  @param plane 平面（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return 盒中心到平面的距离不超过盒在平面法向上的支撑半径加容差时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 判据为 `|signed(plane, obb.center)| <= Σ_k half_extent_k * |dot(normal, axis_k)| + tol * |normal|`；
     *        `tol = geometry_tolerance(scale)`，`scale` 取平面 `normal` + `point`（或 `offset`）与 OBB 的
     *        `center` / `half_extent` / 局部轴（朝向表示为四元数四个分量）全部分量绝对值最大者
     */
    template <PlaneDataStructure PlaneDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Plane<PlaneDS>& plane, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 两个 3D 三角形的区域重叠测试（11 轴 SAT + 共面补充轴）
     *  @param triangle_a 第一个三角形（任意表示）
     *  @param triangle_b 第二个三角形（任意表示）
     *  @return 两三角形法向、9 根边叉积轴与（仅当前述轴未分离时）6 个面内边法向均未在容差外分离时为 `true`；
     *          任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 测试轴为两三角形平面法向（各取自身两边叉积）与 9 根边叉积轴；两三角形共面且存在平行边时
     *        这 11 轴无法分离，因此在前述轴均未分离时再试 6 个面内边法向（`法向 × 边`）；所有轴按
     *        未单位化向量使用，容差折算为 `tol * |轴|`（等价于归一化后按世界距离比较），
     *        `|轴|² <= kGeometryZeroToleranceSquared` 的退化轴跳过；`tol = geometry_tolerance(scale)`，
     *        `scale` 取两三角形全部顶点全部分量绝对值最大者
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 3D 三角形与 AABB 的区域重叠测试（13 轴 SAT）
     *  @param triangle 三角形（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return 世界三轴、三角形法向与 9 根边 × 世界轴叉积轴上均未在容差外分离时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 轴集与容差折算口径同 `intersects(Triangle, Triangle)`；`tol = geometry_tolerance(scale)`，
     *        `scale` 取三角形全顶点与盒换算后 `min` / `max` 全部分量绝对值最大者
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 3D 三角形与 OBB 的区域重叠测试（13 轴 SAT）
     *  @param triangle 三角形（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return OBB 三根局部轴、三角形法向与 9 根边 × OBB 轴叉积轴上均未在容差外分离时为 `true`；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 轴集与容差折算口径同 `intersects(Triangle, Triangle)`；`tol = geometry_tolerance(scale)`，
     *        `scale` 取三角形全顶点与 OBB 的 `center` / `half_extent` / 局部轴（朝向表示为四元数四个分量）
     *        全部分量绝对值最大者
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 3D AABB 与 OBB 的区域重叠测试（15 轴 SAT）
     *  @param box 包围盒（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return 世界三轴、OBB 三根局部轴与 9 根世界轴 × OBB 轴叉积轴上均未在容差外分离时为 `true`；
     *          任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 轴集与容差折算口径同 `intersects(Triangle, Triangle)`；`tol = geometry_tolerance(scale)`，
     *        `scale` 取盒换算后 `min` / `max` 与 OBB 的 `center` / `half_extent` / 局部轴（朝向表示为
     *        四元数四个分量）全部分量绝对值最大者
     */
    template <AABBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box, const OBB<DataStructureB>& obb) noexcept;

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

    // ---------------------------------------------------------------- 3D 线性两两
    /**
     *  @brief 直线与直线的唯一交点
     *  @param line_a 第一条直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param line_b 第二条直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param out 成功时写入 `t`（沿 `line_a`）/ `point`；失败时不修改
     *  @return 不平行且唯一交点落在两个定义域内（容差内夹取）时为 `true`；退化、平行、共线（重叠或
     *          相离）、异面或交点越出定义域时为 `false`
     *  @note 与 2D `LinearIntersection` 同口径（只表达唯一交点）；`point = line_a` 在 `t` 处的参数点；
     *        平行判据 `|cross(d_a, d_b)|² <= kGeometryRelativeEpsilon² * |d_a|² * |d_b|²`（不开方）；
     *        共面判据为异面距离 `|dot(o_b - o_a, cross(d_a, d_b))| / |cross(d_a, d_b)|` 不超过
     *        `tol = geometry_tolerance(scale)`，`scale` 取两侧原点与方向全部分量绝对值最大者；
     *        参数域边界夹取用 `kGeometryZeroTolerance`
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
     *  @brief 两直线的三态相交分析
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `LinearPairIntersection`：不平行且唯一交点落在两个定义域内时为 `Point`；平行共线时按公共
     *          集合给出 `Overlap` / `Coincident`，公共集合退化为单点时给 `Point`，区间在
     *          `kGeometryZeroTolerance` 外分离时给 `None`；平行不共线或异面时为 `None` 并给出最近点对
     *          的参数、见证与距离平方；退化或含 NaN / ±Inf 时 `state == None` 且其余字段全为 NaN
     *  @note 平行判据 `|cross(d_a, d_b)|² <= kGeometryRelativeEpsilon² * |d_a|² * |d_b|²`（不开方）与 2D
     *        同口径；异面判据为异面距离 `|dot(o_b - o_a, cross(d_a, d_b))| / |cross(d_a, d_b)|` 不超过
     *        `tol = geometry_tolerance(scale)`，共线判据为第二条原点到底一条所在直线的垂直距离不超过
     *        同一个 `tol`，其中 `scale` 取两侧原点与方向全部分量绝对值最大者；`None` 的最近点对取自
     *        `ProximityCalc` 的 `closest_points(line_a, line_b)`（同一见证与参数口径）
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 直线与射线的唯一交点
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param out 成功时写入 `t`（沿直线）/ `point`；失败时不修改
     *  @return 不平行且唯一交点落在两个定义域内（容差内夹取）时为 `true`；退化、平行、共线、异面或
     *          交点落在射线反向时为 `false`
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
     *  @brief 直线与射线的三态相交分析
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          `t_*` 沿直线、`s_*` 沿射线
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与线段的唯一交点
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param out 成功时写入 `t`（沿直线）/ `point`；失败时不修改
     *  @return 不平行且唯一交点落在两个定义域内（容差内夹取）时为 `true`；退化、平行、共线、异面或
     *          交点落在线段端点外时为 `false`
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
     *  @brief 直线与线段的三态相交分析
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          `t_*` 沿直线、`s_*` 沿线段
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两射线的唯一交点
     *  @param ray_a 第一条射线（参数域 `[0, +∞)`）
     *  @param ray_b 第二条射线（参数域 `[0, +∞)`）
     *  @param out 成功时写入 `t`（沿 `ray_a`）/ `point`；失败时不修改
     *  @return 不平行且唯一交点落在两条射线定义域内（容差内夹取）时为 `true`；退化、平行、共线、
     *          异面或交点落在任一射线反向时为 `false`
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
     *  @brief 两射线的三态相交分析
     *  @param ray_a 第一条射线（参数域 `[0, +∞)`）
     *  @param ray_b 第二条射线（参数域 `[0, +∞)`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`
     */
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 射线与线段的唯一交点
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param out 成功时写入 `t`（沿射线）/ `point`；失败时不修改
     *  @return 不平行且唯一交点落在两个定义域内（容差内夹取）时为 `true`；退化、平行、共线、异面或
     *          交点越出定义域时为 `false`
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
     *  @brief 射线与线段的三态相交分析
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          `t_*` 沿射线、`s_*` 沿线段
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两线段的唯一交点
     *  @param segment_a 第一条线段（任意表示，参数域 `[0, 1]`）
     *  @param segment_b 第二条线段（任意表示，参数域 `[0, 1]`）
     *  @param out 成功时写入 `t`（沿 `segment_a`）/ `point`；失败时不修改
     *  @return 不平行且唯一交点落在两个 `[0, 1]` 定义域内（容差内夹取）时为 `true`；退化、平行、共线、
     *          异面或交点越出定义域时为 `false`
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

    /**
     *  @brief 两线段的三态相交分析
     *  @param segment_a 第一条线段（任意表示，参数域 `[0, 1]`）
     *  @param segment_b 第二条线段（任意表示，参数域 `[0, 1]`）
     *  @return `LinearPairIntersection`：语义、平行 / 共线判据与容差同 `intersect_pair(line_a, line_b)`；
     *          共线重叠给 `Overlap`，同一点集（同一线段）给 `Coincident`，仅端点相切给 `Point`
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    // ---------------------------------------------------------------- 3D 平面 × 平面
    /**
     *  @brief 两张 3D 平面的三态相交分析
     *  @param plane_a 第一个平面（任意表示）
     *  @param plane_b 第二个平面（任意表示）
     *  @return `PlanePairIntersection`：平行不重合给 `None`，两平面重合给 `Coincident`，相交成一条直线给
     *          `Line`（此时 `point` / `direction` 有效）；任一输入退化或含 NaN / ±Inf 时 `state == None`
     *          且其余字段全为 NaN
     *  @note 平行判据 `|cross(n_a, n_b)|² <= kGeometryRelativeEpsilon² * |n_a|² * |n_b|²`（不开方）；
     *        重合判据为 `contains(plane_a, closest_point(plane_b, 原点))`，其容差沿用 `PlaneCalc::contains`
     *        的 `scale` 构成（`plane_a` 的 `normal` 与 `point` 或 `offset`，加 `plane_b` 上采样点的全部分量
     *        绝对值最大者；与 `intersects(Plane, Plane)` 同一判据）；
     *        交线的 `point` 取原点在交线上的正交投影（确定性选法，不依赖平面表示与法向长度），
     *        `direction` 取 `normalize(cross(n_a, n_b))`
     */
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr PlanePairIntersection intersect_pair(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept;

    /**
     *  @brief 两平面是否存在公共点（重合或相交成线）
     *  @param plane_a 第一个平面（任意表示）
     *  @param plane_b 第二个平面（任意表示）
     *  @return 两平面重合或相交成一条直线时为 `true`；平行不重合、任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 与 `intersect_pair(plane_a, plane_b).state != IntersectionState::None` 同一判据；
     *        需要区分重合与交线时用 `intersect_pair`
     */
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept;

    // ---------------------------------------------------------------- 3D 球 × 三角形
    /**
     *  @brief 球与三维三角形的区域重叠测试
     *  @param sphere 球（填充球体）
     *  @param triangle 三角形（任意表示，填充区域含边界）
     *  @return 球与三角形相交或容差内相切时为 `true`：含球内含整个三角形、三角形内含球心、球面与
     *          三角形边界相切；任一输入退化或含 NaN / ±Inf 时为 `false`
     *  @note 判据为 `distance_squared(triangle, sphere) <= tol²`，距离平方取自 `ProximityCalc` 的
     *        `Triangle`×`Sphere` 最近距离平方（重叠 / 包含时为 `0`，相离时为间隙平方，其内部已按
     *        `contains` 语义把容差内的近接触算作重叠）；`tol = geometry_tolerance(scale)`，`scale` 取球
     *        `center` / `radius` 与三角形全部顶点全部分量绝对值最大者；退化 / 非有限输入下该距离平方
     *        为 NaN，比较不成立
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const Triangle<DataStructure>& triangle) noexcept;

    // ---------------------------------------------------------------- 3D 视锥 × 线性
    /**
     *  @brief 视锥体与直线的参数区间（六个半空间逐面裁剪）
     *  @param frustum 视锥体（六平面法向指向内部，冻结朝向见 `Geometry/3D/Frustum.hpp`）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param out 成功时写入 `t_near` / `t_far`（已与直线定义域求交，`t_near <= t_far`）；失败时不修改
     *  @return 直线与六个闭半空间的交集非空（含容差内相切）时为 `true`；视锥退化 / 线性退化或非有限、
     *          某面整条线在外侧或裁剪区间为空时为 `false`
     *  @note 逐面判据为 `dot(n, origin) + offset + tol * |n| = b`、`dot(n, direction) = a` 下的 `a t + b >= 0`
     *        （`offset = -dot(n, point)`，两边同除 `|n|` 即 `signed_distance >= -tol`）；`|a| <= kGeometryRelativeEpsilon
     *        * |n| * |direction|` 视为与该面平行；参数域边界按 `kGeometryZeroTolerance` 夹取。
     *        `tol = geometry_tolerance(scale)`，`scale` 取六平面 `normal` / `point` 与直线原点 / 方向全部分量
     *        绝对值最大者。不校验六平面能否围成有效视锥；视锥无界时区间端点可为 `±infinity`（例如整条直线
     *        落在视锥内时得到 `[-infinity, +infinity]`），有界视锥两端有限
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Frustum& frustum, const Line<DataStructure>& line, LinearInterval& out) noexcept;

    /**
     *  @brief 直线与视锥体是否有交
     *  @param frustum 视锥体（六平面法向指向内部）
     *  @param line 直线（任意表示）
     *  @return 与 `intersect(frustum, line, out)` 同一判据，仅不接收出参
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 视锥体与射线的参数区间（六个半空间逐面裁剪）
     *  @param frustum 视锥体（六平面法向指向内部）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, +∞)` 求交）；失败时不修改
     *  @return 射线与六个闭半空间的交集非空（含容差内相切）时为 `true`；退化 / 非有限 / 相离时为 `false`
     *  @note 判据、`tol`、`scale` 构成与无界端点说明同 `intersect(Frustum, Line, out)`（射线原点被视为线性
     *        图元原点，参数域下界为 `0`）
     */
    ID_FORCEINLINE constexpr bool intersect(const Frustum& frustum, const Ray& ray, LinearInterval& out) noexcept;

    /**
     *  @brief 射线与视锥体是否有交
     *  @param frustum 视锥体（六平面法向指向内部）
     *  @param ray 射线
     *  @return 与 `intersect(frustum, ray, out)` 同一判据，仅不接收出参
     */
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Ray& ray) noexcept;

    /**
     *  @brief 视锥体与线段的参数区间（六个半空间逐面裁剪）
     *  @param frustum 视锥体（六平面法向指向内部）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param out 成功时写入 `t_near` / `t_far`（已与 `[0, 1]` 求交，两端均为有限值）；失败时不修改
     *  @return 线段与六个闭半空间的交集非空（含容差内相切）时为 `true`；退化 / 非有限 / 相离时为 `false`
     *  @note 判据、`tol`、`scale` 构成同 `intersect(Frustum, Line, out)`（线段起点被视为线性图元原点）
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Frustum& frustum, const Segment<DataStructure>& segment, LinearInterval& out) noexcept;

    /**
     *  @brief 线段与视锥体是否有交
     *  @param frustum 视锥体（六平面法向指向内部）
     *  @param segment 线段（任意表示）
     *  @return 与 `intersect(frustum, segment, out)` 同一判据，仅不接收出参
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept;

    // ---------------------------------------------------------------- 3D 视锥 × 区域
    /**
     *  @brief 视锥体与平面的区域重叠测试
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param plane 平面（任意表示）
     *  @return 平面与视锥区域的最近距离不超过 `tol`（含相交与容差内相切）时为 `true`；退化 / 非有限 /
     *          视锥无界时为 `false`
     *  @note 判据为 `distance_squared(frustum, plane) <= tol²`，距离平方取自 `ProximityCalc` 的
     *        `Frustum`×`Plane` 最近距离平方（相交时严格为 `0`）；`tol = geometry_tolerance(scale)`，`scale`
     *        取六平面 `normal` / `point` 与平面 `normal` / `point`（或 `offset`）全部分量绝对值最大者
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 视锥体与三角形的区域重叠测试
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param triangle 三角形（任意表示，填充区域含边界）
     *  @return 三角形与视锥区域的最近距离不超过 `tol` 时为 `true`；退化 / 非有限 / 视锥无界时为 `false`
     *  @note 判据为 `distance_squared(frustum, triangle) <= tol²`（取自 `ProximityCalc` 的 `Frustum`×
     *        `Triangle` 最近距离平方，含顶点落入、棱穿越与容差内近接触）；`tol = geometry_tolerance(scale)`，
     *        `scale` 取六平面全部分量与三角形三个顶点全部分量绝对值最大者
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 视锥体与 AABB 的区域重叠测试
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param box 包围盒（任意表示，填充实体）
     *  @return 盒与视锥区域的最近距离不超过 `tol` 时为 `true`；退化 / 非有限 / 视锥无界时为 `false`
     *  @note 判据为 `distance_squared(frustum, box) <= tol²`（取自 `ProximityCalc` 的 `Frustum`×`AABB`）；
     *        `tol = geometry_tolerance(scale)`，`scale` 取六平面全部分量与盒换算后 `min` / `max` 全部分量
     *        绝对值最大者
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 视锥体与 OBB 的区域重叠测试
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return 盒与视锥区域的最近距离不超过 `tol` 时为 `true`；退化 / 非有限 / 视锥无界时为 `false`
     *  @note 判据为 `distance_squared(frustum, obb) <= tol²`（取自 `ProximityCalc` 的 `Frustum`×`OBB`）；
     *        `tol = geometry_tolerance(scale)`，`scale` 取六平面全部分量与 OBB 中心 / 半尺寸 / 朝向（或局部轴）
     *        全部分量绝对值最大者
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 视锥体与球（填充球）的区域重叠测试
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param sphere 球
     *  @return 球与视锥区域的最近距离不超过 `tol`（含球内含于视锥、球心在视锥内、容差内相切）时为 `true`；
     *          退化 / 非有限 / 视锥无界时为 `false`
     *  @note 判据为 `distance_squared(frustum, sphere) <= tol²`，等价于「`contains(frustum, center)` 或
     *        `distance_squared(frustum, center) <= radius²` 或二者间距在 `tol` 内」；`tol = geometry_tolerance(scale)`，
     *        `scale` 取六平面全部分量与球 `center` / `radius` 全部分量绝对值最大者
     */
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Sphere& sphere) noexcept;

    /**
     *  @brief 两个视锥体的区域重叠测试
     *  @param frustum_a 第一个视锥体（六平面法向指向内部，区域须有界）
     *  @param frustum_b 第二个视锥体（同上）
     *  @return 两视锥区域的最近距离不超过 `tol` 时为 `true`；任一侧退化 / 非有限 / 无界时为 `false`
     *  @note 判据为 `distance_squared(frustum_a, frustum_b) <= tol²`，距离平方取自 `ProximityCalc` 的
     *        `Frustum`×`Frustum`（顶点落入、棱对棱与棱穿越点枚举，复杂度 O(1) 但常数较大：`C(6,3)` 顶点、
     *        `C(6,2)` 棱、最多 225 个棱对）；`tol = geometry_tolerance(scale)`，`scale` 取两组六平面全部
     *        `normal` / `point` 分量绝对值最大者
     */
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum_a, const Frustum& frustum_b) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/IntersectCalcImpl.hpp"
