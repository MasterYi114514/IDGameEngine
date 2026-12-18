#pragma once

/**
 *  `math.simd` 域冻结容差表（先冻结、再判定；失败不放宽）。
 *
 *  `math.simd` 是默认 Release 构建（`ID_MATH_NO_SIMD` 未定义）下被测的编译期 SIMD 路径。
 *  本表只服务本域，与 `math.scalar` 的表分设：两张表分别按各自被测路径的舍入结构拟定，
 *  互不引用、互不替代。
 *
 *  拟定依据（与 `GeometryTolerance.hpp` 的口径一致，取其量级而不改被测容差）：
 *  - 被测实现按 float 存储、SSE2/FMA 分支的乘加次序与标量次序不同，单个乘加的舍入误差界
 *    仍是 0.5 ulp（float eps = 1.1920929e-7）；FMA 只是少一次中间舍入，不改变误差量级；
 *  - 向量点积 / 叉积 / 长度：≤ 8 项乘加，误差界 ≈ 8 eps ≈ 1e-6，取 5e-6（约 40 ulp 余量）；
 *  - 矩阵乘 4x4：每元素 4 项乘加 + 4 项求和 ≈ 8 eps ≈ 1e-6，取 2e-5（含输入矩阵自身已含舍入）；
 *  - 仿射求逆：条件数放大 + 两次乘加链，取 5e-5 相对；
 *  - 派生角度（acos / atan2）：输入接近 ±1 时 acos 的条件数放大，取 2e-5 绝对（弧度）；
 *  - 几何查询（最近点 / 距离 / 包含）：被测容差口径 `kGeometryRelativeEpsilon = 1e-5`，
 *    数值查询结果再经夹取与开方，取 1e-4 绝对 / 5e-5 相对；
 *  - 常量族与整型 / 布尔 / 状态类结果按逐位或精确相等判定（容差 0）；
 *  - 单步 / 少量算术（`lerp` / `smoothstep` / `inverse_lerp` / `sqrt` / 中点 / 度量求和）：
 *    结果量级 ~1 时误差界 ≈ 4 eps ≈ 5e-7，取 1e-6（约 8 ulp 余量）绝对。
 *
 *  表内分三类常量，**不得混用**：
 *  - **基础判定容差**（`k...`，不含 `Input` 与下一类列出的派生名）：用例断言 `|actual − expected| <= abs + rel·max(|a|,|e|)`
 *    的阈值，先冻结再判定；超容差即失败，不放宽本表；
 *  - **派生判定阈值**（`kMatrix*Abs` / `kMatrixInvertResidualAbs` / `kParameterPairAbs` / `kFrustum*` /
 *    `kExactZeroRel`）：
 *    由上面的基础容差按注释写明的误差累积倍率（2 / 4 / 8 均为 2 的幂，float 乘不引入舍入）或
 *    文档化公式在表内推导的判定阈值，用例只读取，不在用例内写裸倍率或裸零值；
 *  - **API 输入容差**（`kInput...`）：作为实参喂给被测接口（`is_close` / `is_close_zero` /
 *    `approx_equal` / `is_orthogonal` / `side_of`）的容差，属于输入数据的一部分，不参与用例判定；
 *    集中登记只为不让用例里出现裸魔数，改动它们等于改测试输入而非放宽判定。
 *  这些取值是**冻结表**：本文件是唯一来源，用例只读取，不在用例内另定 eps。
 *  本表不包含任何被测库头，也不调用被测库函数：几何容差按被测契约的文档化公式在表内用冻结常量
 *  复算（见 `kFrustumQueryTolerance`），判定阈值不随被测实现改动。
 */

namespace ID::Bench
{
    struct MathSimdTolerances
    {
        // 精确相等判定的绝对项（判定容差 0）：常量族、整型 / 布尔 / 枚举结果与写死夹具按精确相等判定
        static constexpr double kConstantExact          = 0.0;

        // 精确相等判定的相对项（恒 0）：与 kConstantExact 配对，表示判定不随结果量级放宽
        static constexpr double kExactZeroRel           = 0.0;

        // 角度换算（一次乘法）：相对误差界 1 ulp
        static constexpr float  kAngleConversionRel     = 2.0e-6f;

        // 角度折回（浮点取整 + 一次减法，±2π 修正）：绝对残差
        static constexpr float  kWrapAbs                = 3.0e-6f;

        // 向量点积 / 叉积 / 长度 / 最近点分量：相对
        static constexpr float  kVectorRel              = 5.0e-6f;

        // 单位化分量（长度 + 倒数乘，一次除法 + N 次乘法）：绝对
        static constexpr float  kNormalizeAbs           = 5.0e-6f;

        // acos / atan2 派生角度（radian）：绝对
        static constexpr float  kAngleAbs               = 2.0e-5f;

        // float 矩阵乘 / 行列式 / 旋转构造：相对
        static constexpr float  kMatrixRel              = 2.0e-5f;

        // float 矩阵求逆（含仿射快路径）：相对
        static constexpr float  kMatrixInvertRel        = 5.0e-5f;

        // double 矩阵乘：相对
        static constexpr double kMatrixDoubleRel        = 1.0e-12;

        // double 向量运算：相对（口径登记：当前用例只对 double 矩阵做数值断言，double 向量仅钉布局）
        static constexpr double kVectorDoubleRel        = 1.0e-13;

        // 四元数分量（旋转 / 欧拉 / from_to / twist-swing）：绝对
        static constexpr float  kQuaternionAbs          = 2.0e-5f;

        // slerp 分量（acos / sin 链）：绝对
        static constexpr float  kSlerpAbs               = 5.0e-5f;

        // 图元查询结果（位置 / 距离 / 度量，float 几何）：绝对
        static constexpr float  kGeometryAbs            = 1.0e-4f;

        // 图元查询结果：相对
        static constexpr float  kGeometryRel            = 5.0e-5f;

        // 视锥 / 相交区间参数（t 为参数域无量纲量）：绝对
        static constexpr float  kParameterAbs           = 1.0e-4f;

        // 单步 / 少量算术结果（lerp / smoothstep / inverse_lerp / sqrt / 中点 / 度量求和）：绝对
        static constexpr float  kArithmeticAbs          = 1.0e-6f;

        // Frustum 距离类查询的位移上界（单位：`geometry_tolerance(scale)` 的倍数）：
        // 契约口径下半空间按 tol = geometry_tolerance(scale) 外扩参与顶点 / 棱裁剪
        // （FrustumCalcImpl 的 frustum_vertices / frustum_edges，README §3.7 的区域重叠容差），
        // 两侧各一可各外移 tol → 距离误差上界 2·tol、distance_squared 误差上界 4·tol·d。
        static constexpr float  kFrustumDisplacementFactor = 2.0f;

        // Frustum × Frustum 组合边界（`proximity3d.frustum_frustum.distance_squared`，两立方体视锥分离 1）：
        //  - 几何容差按被测契约的文档化公式 tol = kGeometryRelativeEpsilon · max(1, |scale|) 在表内
        //    用冻结常量复算（不调用被测库函数，取该函数契约口径的冻结副本）：
        //      1e-5 · max(1, 4.0) = 4e-5；
        //  - 两侧见证各可外移 tol → 距离误差上界 kFrustumDistanceDelta = 2 · tol = 8e-5；
        //  - distance_squared = d² 的误差上界 = 2 · d · Δd（参考距离 d = 1）→ kFrustumSquaredDelta = 1.6e-4；
        //  - 判定阈值 = 几何绝对容差 + 上述平方距离误差上界（与基础容差同量级，未放宽）。
        static constexpr float  kFrustumRelativeEpsilon    = 1.0e-5f;
        static constexpr float  kFrustumQueryScale         = 4.0f;
        static constexpr float  kFrustumQueryTolerance     = kFrustumRelativeEpsilon * kFrustumQueryScale;
        static constexpr float  kFrustumDistanceDelta      = kFrustumDisplacementFactor * kFrustumQueryTolerance;
        static constexpr float  kFrustumReferenceDistance  = 1.0f;
        static constexpr float  kFrustumSquaredDelta       = 2.0f * kFrustumReferenceDistance * kFrustumDistanceDelta;
        static constexpr double kFrustumDistanceSquaredBound =
            static_cast<double>(kGeometryAbs) + static_cast<double>(kFrustumSquaredDelta);

        // ---- 派生判定阈值：由上面的基础容差按误差累积倍率在表内推导 ----
        // 累积倍率取 2 / 4 / 8（2 的幂，float 乘不引入舍入），取值与冻结的基础容差一一对应：
        //  - 复合矩阵（TRS 复合、2D 仿射组合、平移 · 旋转 · 缩放相乘的结果对独立参考实现）：
        //    参与比较的双方各自已含一次矩阵乘的舍入 → 绝对项取 2 · kMatrixRel；
        static constexpr float  kMatrixChainAbs          = kMatrixRel * 2.0f;
        //  - 乘积的乘积 / 矩阵自身平方 / 迹（4 项对角求和）：结果再由一次 4 项乘加得到，
        //    输入矩阵自身携带的舍入再放大一份 → 绝对项取 4 · kMatrixRel；
        static constexpr float  kMatrixProductAbs        = kMatrixRel * 4.0f;
        //  - 行列式 / 伴随乘积恒等式 / Laplace 余子式展开：16–24 项乘积求和并带符号相消，
        //    相对误差按项数聚合放大 → 绝对项取 8 · kMatrixRel；
        static constexpr float  kMatrixAggregateAbs      = kMatrixRel * 8.0f;
        //  - 求逆结果逐元素比较与 M·M⁻¹ 恒等式：求逆侧自身带 ±kMatrixInvertRel，
        //    再做一次矩阵乘积 → 绝对项取 4 · kMatrixInvertRel；
        static constexpr float  kMatrixInvertResidualAbs = kMatrixInvertRel * 4.0f;
        //  - 相切处两端参数应重合的比较（`intersect2d.line_circle.tangent_single_point`：
        //    `t_near` 对 `t_far`）：判定的两端各自只保证落在 ±kParameterAbs 的相切容差带内，
        //    两端之差最大可到 2 · kParameterAbs → 绝对项取 2 · kParameterAbs；
        static constexpr float  kParameterPairAbs        = kParameterAbs * 2.0f;

        // ---- API 输入容差：喂给被测接口的容差实参，属于输入数据，不是判定阈值 ----

        // is_close(a, b, rel_tol) / is_close(a, b, abs_tol, rel_tol) 的 rel_tol 实参
        static constexpr float  kInputCloseRel          = 1.0e-5f;

        // is_close 的 abs_tol 实参：亚单位量级的紧绝对项用例
        static constexpr float  kInputCloseAbsTight     = 1.0e-8f;

        // is_close / is_close_zero 的非紧绝对容差实参（该组只判有限性与相等，不看数值精度）
        static constexpr float  kInputCloseAbsWide      = 1.0f;

        // is_close_zero(value, eps) 的 eps 实参
        static constexpr float  kInputCloseZeroEps      = 1.0e-3f;

        // approx_equal(a, b, eps) 的 eps 实参
        static constexpr float  kInputApproxEqualEps    = 1.0e-5f;

        // Mat3::is_orthogonal(eps) 的 eps 实参
        static constexpr float  kInputOrthogonalEps     = 1.0e-4f;

        // side_of(plane / segment, point, eps) 的 eps 实参
        static constexpr float  kInputSideOfEps         = 1.0e-4f;
    };
} // namespace ID::Bench
