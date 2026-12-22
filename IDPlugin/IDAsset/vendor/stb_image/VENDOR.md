# vendor/stb_image —— stb_image 单头图像解码库（固定版本）

- 上游仓库：`https://github.com/nothings/stb`
- 锁定提交：`21866938dc8288aec83f31bb02e655a0d3847cd7`（`git ls-remote https://github.com/nothings/stb.git HEAD` 取得）
- 文件版本：`stb_image.h` 头行 `stb_image - v2.34 - public domain image loader`
- 引入文件与校验（下载后 `sha256sum`）：
  - `stb_image.h`：`dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020`
  - `LICENSE`：`eb36e45c704dd0b59730115523e089b051852625b4db0a6fe76c991900af20e7`（上游 `LICENSE` 原文，公开领域 / MIT 双许可，未删改版权声明）
- 获取方式：2026-12-22 以 `curl` 从 `https://raw.githubusercontent.com/nothings/stb/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_image.h` 与同提交 `LICENSE` 原样下载；文件内容未做任何修改。
- 构建期不联网、不依赖系统库或全局 include 根：只由 `src/Import/Media/StbImageImport.cpp` 一个私有翻译单元以相对路径包含并定义 `STB_IMAGE_IMPLEMENTATION`（同时定义 `STBI_NO_STDIO`、`STBI_MAX_DIMENSIONS=16384`）。
- 传递许可：无（单文件、无外部依赖；`LICENSE` 同时覆盖 public domain 与 MIT 两种选择）。
- 使用范围：PNG / JPEG / Radiance HDR 解码为 RGBA8 / RGBA16F 规范像素；stb_image 的对象（`stbi_uc*` / `float*`）在 `StbImageImport.cpp` 内由 `stbi_image_free` 释放，不跨模块传递。
