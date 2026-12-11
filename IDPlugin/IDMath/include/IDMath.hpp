#pragma once

/**
 *  IDMath 的聚合入口头。
 *
 *  当前只做两件事：包含版本/导出宏头 `IDMathCore.hpp`，并声明插件命名空间 `ID::Math`。
 *  公开接口尚未冻结，由插件作者后续补齐：本头当前不定义任何类型、函数或常量。
 *
 */

#include "IDMathCore.hpp"

#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/Matrix.hpp"

#include "IDMath/Container/WrappedContainer/Wrapper.hpp"
#include "IDMath/Container/WrappedContainer/Color.hpp"
#include "IDMath/Container/WrappedContainer/Position.hpp"

namespace ID::Math
{
    // 公开接口尚未冻结，由插件作者后续补齐。
} // namespace ID::Math
