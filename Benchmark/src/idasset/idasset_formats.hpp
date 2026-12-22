#pragma once

/**
 *  IDAsset 源格式与内置类型正确性用例（OBJ/MTL、STL、glTF/GLB、Mesh/Model/Material、IDAS 往返、
 *  纹理、WAV、CSV/TSV/JSON、默认全部内置类型往返）的入口声明。
 *
 *  被测对象：`IDPlugin/IDAsset` 的公开面（`ID_ASSET_API_VERSION = 3`：`Types` 子目录、`Storage` 子目录、
 *  `Runtime/SelectOptions.hpp`、`Runtime/SaveOptions.hpp`、`Runtime/AssetManager.hpp`），只经公开接口断言，
 *  不读私有状态、不引用 `src/` 私有头；测试夹具全部在运行时生成到构建注入的临时目录，不写用户数据。
 *
 *  入口由 `src/idasset/idasset_correctness.cpp` 的域入口顺序调用，声明同时登记在
 *  `Benchmark/include/benchmark_idasset.hpp`。
 */

namespace ID::Bench
{
    /**
     *  @brief IDAsset 格式域正确性入口：OBJ/MTL/STL/glTF/GLB/Mesh/Model/Material、默认全部内置类型往返、
     *         IDAS 往返、PNG/JPEG/BMP/TGA/HDR、WAV 非固定 44 字节头、CSV/TSV/JSON 实值与反例
     *  @note 每个用例自包含：先建立干净会话再挂载夹具根，结束时静默 shutdown；失败由 `Check` 收集，不终止进程
     *  @note OBJ/STL 探测按有界前缀与已知总长区分：有后缀长注释/长 solid 名/首行 vp 交解析器，扩展名正确但
     *        损坏交解析器报 InvalidData，真正歧义仍报 AmbiguousFormat，显式格式键优先且错数据不兜底
     *  @note 未落地能力（FBX/PLY、HDR 写出、压缩音频等）不设用例、不记 Skip/Uncovered，只在报告说明行列出
     */
    void IdAssetFormatsCorrectnessTest() noexcept;
} // namespace ID::Bench
