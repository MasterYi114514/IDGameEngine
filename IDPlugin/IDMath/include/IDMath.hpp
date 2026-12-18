#pragma once

/**
 *  IDMath 的聚合入口头。
 *
 *  只做一件事：把公开头按依赖顺序包含进来，使消费者 `#include "IDMath.hpp"` 即可
 *  拿到全部能力。想减少编译期依赖时，单独包含需要的子头（例如只含
 *  `IDMath/Container/Vector.hpp`）。
 *
 *  注意：这里**不列** `Detail/` 下的实现头。每个公开头在自己末尾包含自己那份实现头，
 *  因此“只包含公开头”就已经是自包含的；实现头不是第二套入口，不要直接包含。
 *
 *  目录职责：
 *  - `Container/`：值类型与容器外壳（Vector / Matrix / Quaternion / ContainerWrapper）；
 *  - `Geometry/`：2D 与 3D 的几何表示（`2D/` 与 `3D/` 各一层，各自定义 `Position`；
 *    3D 另有刚体标架 `Coordinate`）；
 *  - `Calculation/`：标量、向量、矩阵变换的自由函数，以及图元容差、图元运算、图元最近点 /
 *    距离（`Geometry/ProximityCalc.hpp`）与图元相交（`Geometry/IntersectCalc.hpp`）（`Calculation/Geometry/`）；
 *  - `Detail/`：实现细节，**不属于公开契约**，消费者不要直接包含：
 *    - `Detail/XxxImpl.hpp`：对应公开头的模板 / constexpr 实现（每个公开头末尾自行包含）；
 *    - `Detail/Simd.hpp`、`Detail/ScalarMath.hpp`：只给实现用的 SIMD 层与标量数学；
 *    - `Detail/GeoCalcCommon.hpp`、`Detail/GeoCalcChecker.hpp`：图元实现共享的内部辅助与
 *      `convert_structure` 完整性编译期检查。
 */

#include "IDMathCore.hpp"

#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/Matrix.hpp"
#include "IDMath/Container/Quaternion.hpp"

#include "IDMath/Container/ContainerWrapper.hpp"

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
#include "IDMath/Geometry/3D/Coordinate.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/3D/Sphere.hpp"
#include "IDMath/Geometry/3D/Frustum.hpp"

#include "IDMath/Calculation/ScalarCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Container/VectorCalc.hpp"
#include "IDMath/Calculation/Container/MatrixCalc.hpp"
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
#include "IDMath/Calculation/Geometry/ProximityCalc.hpp"
#include "IDMath/Calculation/Geometry/IntersectCalc.hpp"

namespace ID::Math
{
} // namespace ID::Math
