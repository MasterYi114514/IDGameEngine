# IDAsset

资产插件（`ID::Asset`）的消费者文档。本插件管理可复用的 CPU 数据及其生命周期：全局唯一 `AssetManager`、64 位分页句柄、不可变修订与只读租约、内存/文件来源、IDAS v1 默认持久容器、内置源格式解析、运行时与静态策略扩展、异步、读批次、资源组、热重载、目录/`catalog.json`、`.idpak` 资源包与分块流送。

- 命名空间：`ID::Asset`
- 插件版本：`0.1.0`（`ID_ASSET_VERSION_MAJOR` = 0、`MINOR` = 1、`PATCH` = 0）
- 接口版本：**`3`**（`ID_ASSET_API_VERSION = 3`，`CodecDesc` 的 ABI 描述版本 `kCodecDescAbiVersion = 3`）
- 链接形态：清单 `requirements` 为空——静态与动态均可，默认 `STATIC`；多 DLL 访问同一 Manager 必须统一链接同一份共享 IDAsset（`IDASSET_BUILD_SHARED=ON`）
- 直接依赖：`IDLog`、`IDJson`（清单 `dependencies`，均 `PRIVATE` 链接；`Common` 经 `IDCommonHeaders` 以 `PUBLIC` 链接）
- 构建入口：本目录自带 `CMakeLists.txt`，按普通 CMake 目标 `IDAsset` 构建，不以先运行 `ID` 或读取清单为前提

> **ABI 3 与重编**：接口 3 相对接口 2 是破坏性变更——`CodecDesc` 头部新增 `abi_version`（偏移 0）与紧随其后的 `struct_size`，并新增 `is_thread_safe`（及静态策略可选 `kIsThreadSafe`）。`register_codec` 在读取其它字段前先校验这两个字段，不匹配直接返回 `UnsupportedVersion`（旧 v2 头构造的描述符不再兼容）。使用旧头编译的消费者、夹具或库必须**重新编译并重新链接**，不能与接口 3 的共享库混用。

性能读数只来自 `Benchmark` 正式报告：本文件不复述具体读数与评级，当前性能区有未评级项；证据入口与验证边界见第 8 节。

## 1. 支持范围：内置类型与格式能力

当前实现了 **9 个内置根类型**（`AssetType` 只定义这些编号，其余编号属于尚未交付的阶段，不提前定义枚举项，也不宣称专项设计 4.2 的 36 类齐全）：

| 类型（TypeKey / TypeCode） | 可直接解析的源格式（FormatKey） | 默认持久格式（读 / 写） | 可导出源格式 | 主要限制 |
| --- | --- | --- | --- | --- |
| `Blob`（`id.blob` / 1） | `raw.v1`（原样字节） | IDAS v1（`idas.v1`） | `raw.v1`（显式，仅默认布局） | 原样保存，不去 BOM、不改换行、不校验编码；不是解析失败后的静默退路 |
| `Text`（`id.text` / 2） | `raw.v1`（原样文本） | IDAS v1（`idas.v1`） | `raw.v1`（显式，仅默认布局） | 严格 UTF-8，去首部恰好一个 BOM，保留换行，可含嵌入 NUL |
| `Document`（`id.document` / 3） | `json.v1` | IDAS v1（`idas.v1`） | `json.v1` | IDJson 按 RFC 8259 校验；不暴露解析树/索引；空文档不是合法 JSON |
| `DataTable`（`id.data_table` / 4） | `csv.v1`、`tsv.v1` | IDAS v1（`idas.v1`） | `csv.v1`、`tsv.v1` | RFC 4180 引号规则；列类型 `String`/`Int64`/`Float64`；无 JSON 源 |
| `Mesh`（`id.mesh` / 6） | `obj.v1`、`obj-merge.v1`、`stl.v1`、`stl-ascii.v1`、`stl-binary.v1`、`gltf.v2`、`glb.v2`、`gltf-merge.v2`、`glb-merge.v2` | `mesh.v1`（IDAS v1 载荷） | 无（不能写回 OBJ/STL/glTF） | 默认仅三角列表；OBJ 默认单对象，多对象须合并格式/策略；STL 默认不焊接；见下文 |
| `Model`（`id.model` / 7） | `obj.v1`、`gltf.v2`、`glb.v2` | `model.v1`（IDAS v1 载荷） | 无 | 几何不内嵌，网格键由装配层映射；无骨架/动画字段 |
| `Texture`（`id.texture` / 8） | `bmp.v1`、`tga.v1`、`png.v1`、`jpg.v1`、`jpeg.v1`、`hdr.v1` | IDAS v1（`idas.v1`） | `bmp.v1`、`tga.v1`（RGBA8） | 仅单层 2D、单 mip；像素格式 `Rgba8`/`Rgba16f`；无 PNG/JPEG/HDR 编码器 |
| `Material`（`id.material` / 9） | `mtl.v1`、`gltf.v2`、`glb.v2` | `material.v1`（IDAS v1 载荷） | 无 | MTL 默认恰好一个材质，多材质用 `variant` 选材质名；纹理只记录路径不读图 |
| `AudioClip`（`id.audio_clip` / 26） | `wav.v1` | IDAS v1（`idas.v1`） | `wav.v1`（32 位 IEEE float） | 仅交错 PCM f32；不解析 `smpl` 循环块；不压缩、不流式编码帧 |

**未实现、不要按已支持引用**：其余内置类型编号（5、10–25、27–36：Curve、Shader、RenderConfig、Sprite、TileMap、VectorShape、Skeleton、AnimationClip、AnimationGraph、Lighting、Effect、GeometryCache、Scene、Terrain、Collision、PhysicsProfile、Navigation、AudioGraph、Font、UILayout、Locale、Video、Timeline、Script、Graph、GameplayData、InferenceModel）；PLY/FBX/DAE；EXR/DDS/KTX2/Basis 与压缩纹理块；Cube/Array/3D/多 mip；压缩音频（FLAC/MP3/Ogg Vorbis/Opus）；DataTable JSON；骨/动画/世界/UI 等类型。

格式能力补充：

- **FormatKey 不是 TypeCode**：格式键是稳定字符串（`[A-Za-z0-9._-]`，1..63 字节），进入缓存键与 IDAS `META.format`；源格式键是显式选择键，`SelectOptions::format_key` / `SaveOptions::format_key` 优先，不会偷偷回退到其它解析器。
- **Mesh 源格式约束**：`obj.v1` 只接受单一有面对象（多对象返回 `InvalidData`），`obj-merge.v1` 合并全部有面对象并以对象边界建子网格；STL 自动识别在 ASCII 与二进制同时成立时返回 `AmbiguousFormat`，可显式 `stl-ascii.v1`/`stl-binary.v1`；OBJ 缺失/混合法线默认按规则拒绝或 `UnsupportedOperation`，`MeshSourceParseOptions::generate_missing_normals` 可按平滑组补齐（内置 `load<Mesh>` 无此选项）；STL 默认不焊接、法线取文件值、退化面 `InvalidData`；OBJ `mtllib` 外链只在文件来源按相对目录有界读取，内存来源返回 `MissingDependency`。
- **glTF/GLB 约束**：只读源格式，无反向导出；`extensionsRequired` 非空（未知必需扩展）返回 `UnsupportedOperation`；非 `TRIANGLES` 图元拒绝；多网格须用 `variant` 选网格名/十进制下标，或用 `gltf-merge.v2`/`glb-merge.v2` 合并；多图元间属性流（法线/切线/UV/颜色）必须一致地存在或缺失；外部 buffer 只在文件来源经挂载根相对路径读取，内存来源返回 `MissingDependency`。
- **Model / PBR 与嵌入纹理约束**：glTF 材质映射 `baseColorFactor`→`base_color`（alpha 同步 `opacity`）、`metallicFactor`→`metallic`、`roughnessFactor`→`roughness`、`emissiveFactor`→`emissive`、`alphaMode`→`Opaque`/`Mask`/`Blend`、`doubleSided`→`double_sided`；纹理槽只映射 `baseColorTexture`→`Diffuse`、`emissiveTexture`→`Emissive`、`normalTexture`→`Normal`，且只接受 `texCoord == 0`（其它 UV 集合返回 `UnsupportedOperation`）。纹理引用取**图像相对文件 URI**（百分号解码并相对源文件目录规范化），不读取、不校验贴图文件；**内嵌图像（data URI 或 bufferView）没有可记录相对路径，不写入引用**，在导入报告里计入跳过项；`occlusionTexture` 与 `metallicRoughnessTexture` 没有对应材质槽，只计数；`alphaCutoff`、ambient、specular、shininess 在 glTF 下写默认值。MTL 无 metallic/roughness/double_sided 对应字段，固定为默认值，不从 Phong 参数臆测；MTL 贴图引用只记录路径，不读图。内存来源的 glTF 材质若引用外部图像路径，返回 `MissingDependency`。
- **Texture/AudioClip**：`png.v1`/`jpg.v1`/`jpeg.v1`/`hdr.v1` 只读解析；`bmp.v1`/`tga.v1` 可解析并导出；`wav.v1` 可解析并导出；`hdr.v1` 解码为 `Rgba16f` 线性；`AudioClip` 的 WAV 解析把整数 PCM 按固定规则归一化为 f32，新建片段循环区间恒为未循环。
- **MTL 选择**：`mtl.v1` 默认要求文件恰好定义一个材质，多材质用 `SelectOptions::variant` 指定材质名（材质名须为合法键字符且长度 1..63；含空格的材质名当前无法经该通道选择）。

## 2. 阶段实现与限制（P0–P4 实况）

| 阶段 | 已实现（公共头可消费） | 真实限制（未实现或降级） |
| --- | --- | --- |
| P0 | `init`/`shutdown`（Draining 可重试、存在外部租约拒绝完成）、全局唯一 `AssetManager`、64 位句柄（12 位 type + 28 位 generation + 24 位 slot，1024 槽/页，代数耗尽永久退役且重启后代数下界单调）、`AssetLease`/`AssetByteLease`、`Blob`/`Text` 内存与文件读取、挂载根与路径策略、预算与失败回滚、`Result`/`AssetError`、`last_error` | 不提供伪造句柄或重置代数计数的后门；`configure` 可在 `start` 前下调容量/代数上限用于可重复验证 |
| P1 | IDAS v1（`.idasset`）读写与原子文件写出、内存往返、`is_full_file=false` 显式拒绝、静态策略路径与运行时注册路径、完整自定义文件、`CodecDesc` ABI 3 校验与 `is_thread_safe` opt-in | 仅覆盖 IDAS 类型载荷的 codec（`is_full_file=false`）返回 `UnsupportedOperation`；未编入 Zstd 压缩块；IDAS `META.dependencies` 只读写/校验，Manager 不做依赖解析 |
| P2 | 9 个内置类型与上表源格式（OBJ/MTL、ASCII/二进制 STL、glTF/GLB、PNG/JPEG/BMP/TGA/HDR、WAV、JSON、CSV/TSV）、`PackedMesh` 构建接缝、持久 ID 导出与散文件目录（`AssetCollection` + `catalog.json`） | 仅上表格式；裁掉/未实现格式返回 `UnknownFormat`；OBJ/STL/glTF 等无源格式导出；不支持载荷内嵌 ID 引用的重写；目录不自动桥接 Manager（按第 6.3 节挂载/读回） |
| P3 | 异步请求/票据/取消/同键合并（组不进合并键，跨组同键共享一次解析与发布句柄）、完成队列 `pump_completions`、帧内只读批次 `begin_read`/`resolve`/`resolve_batch`、资源组（多组成员关系、组配额逻辑计费与按组释放）、同步 `reload`、`trim_to_budget`（按类型/槽号扫描，不做 LRU，不强删有租约数据） | 未实现预留句柄（`handle()` 只在 `Ready` 后有效）、依赖图/硬软依赖等待与环检测、异步内存来源请求；`reload` 只支持运行时注册表可解析的来源（纯静态策略类型返回 `UnknownFormat`）；`OwnerThreadOnly` 自定义 codec 不能用于异步请求 |
| P4 | `AssetCatalog`（`catalog.json`、`open_overlay`、tombstone）、`.idpak` v1 资源包（零压缩、按条目区间读、CRC 校验）、集合打包与闭包读回（`AssetCollectionMount`/`load_collection_closure`）、`AssetStreaming` 分块 pin 与有限预算缓存 | 流送只有分块级 pin（无 mip/LOD/时间块/cell 业务调度、无后台/异步预取/单帧字节限额、无压缩解码、不跨块、不管设备内存）；目录无语言/平台回退；包/补丁只到 overlay + tombstone；其余类型与格式如上未交付 |

## 3. 接口清单（公开头按概念拆分，各自自包含）

| 头 | 内容 |
| --- | --- |
| `IDAssetCore.hpp` | 版本宏与导出宏：`ID_ASSET_VERSION_*`、`ID_ASSET_API_VERSION`、三段式 `ID_ASSET_API` |
| `IDAsset.hpp` | 聚合入口：`init` / `shutdown` / `is_initialized` / `last_error` |
| `Core/AssetType.hpp`、`AssetKeys.hpp`、`AssetHandle.hpp`、`AssetId.hpp`、`AssetError.hpp`、`AssetResult.hpp`、`AssetTraits.hpp`、`AssetPayload.hpp`、`AssetView.hpp` | 类型编号与保留区、键长度/内置键常量、句柄位域与 `type_of`/`slot_of`/`generation_of`、128 位 `AssetId`、错误码与名称、无分配 `Result<T>`、traits 接线、`ByteView`/`PayloadView`/对齐检查、字节视图工厂 |
| `Runtime/AssetManager.hpp`、`AssetLease.hpp`、`AssetByteLease.hpp`、`LoadOptions.hpp`、`SelectOptions.hpp`、`SaveOptions.hpp`、`AssetRequest.hpp`、`AssetReadBatch.hpp`、`AssetGroup.hpp` | 管理器入口与全部操作契约、只移租约、加载/选路/写出选项、异步票据（`AssetRequest<T>`、`RequestOptions`、`AsyncConfig`）、读批次令牌、资源组描述与统计 |
| `Codec/AssetCodec.hpp`、`AssetRegistry.hpp`、`AssetPolicy.hpp`、`AssetMeshBuild.hpp` | 回调类型/上下文/`AssetBuilder`/`AssetWriter`/`CodecDesc`、`TypeDesc`/`LayoutDesc`/容量上限、静态策略 concept 与适配、Mesh 源↔自定义布局构建接缝 |
| `Storage/AssetFormat.hpp`、`AssetSource.hpp`、`AssetCatalog.hpp`、`AssetPackage.hpp`、`AssetCollection.hpp`、`AssetStreaming.hpp` | IDAS v1 常量与 CRC、只读范围源与规范相对路径规则、`catalog.json` 快照与导出、`.idpak` 包、集合导出/闭包/打包、分块流送 |
| `Types/Blob.hpp`、`Text.hpp`、`Document.hpp`、`DataTable.hpp`、`Mesh.hpp`、`Model.hpp`、`Texture.hpp`、`Material.hpp`、`AudioClip.hpp` | 各类型标签、只读视图、规范载荷说明与 `AssetTraits<T>` 特化 |

跨层引用一律写完整包含前缀（如 `#include "IDAsset/Runtime/AssetManager.hpp"`）；包含 `IDAsset.hpp` 不等于拿到全部模块。

### 3.1 生命周期与入口

```cpp
ID_ASSET_API bool init();                     // 幂等；已初始化返回 true；失败停在本线程 last_error()，可重试
ID_ASSET_API bool shutdown() noexcept;        // 幂等；仍有外部租约时返回 false 并进入 Draining
ID_ASSET_API bool is_initialized() noexcept;  // 原子读，可在其它线程查询；Draining 期间仍为 true
ID_ASSET_API const char* last_error() noexcept; // 本线程最近失败文本，初始空串，最多 511 字节，成功不清空
```

- `init()` 顺序：`::ID::Log::init()` → 创建本模块日志器 → 建立空 Manager 状态与内置注册（内置类型与格式见第 1 节）；任一步失败逆序回滚；不隐式创建资源或挂载。`shutdown()` 不调用 `::ID::Log::shutdown()`（IDLog 生命周期属于上层）。
- `AssetManager::instance()` 不隐式初始化；未初始化时业务调用返回 `NotInitialized`，查询类返回 `false`。
- 配置/挂载/注册只在 `start()` 之前允许；`start()` 冻结配置与注册表（自动分配扩展 TypeCode）；未显式调用时首次 `load`/`load_memory`/`load_as`/`load_memory_as` 隐式执行同一冻结步骤（进入加载即冻结，无论成败）。冻结后 `configure`/`mount`/`register_*`/`start` 返回 `Busy`；要换表需完整关闭再 `init()`。
- **Draining**：`shutdown()` 遇到外部租约/未取走结果的票据/活动读批次返回 `false`，`is_initialized()` 保持 `true`；新加载/持有/克隆/配置/注册返回 `Busy`，查询仍可用，`unload`/`clear`/`trim_to_budget`/`save_*` 在无阻塞时可用；释放全部持有后重试 `shutdown()` 才完成关闭。Draining 期间 `init()` 幂等返回 `true` 但不退出 Draining。

### 3.2 主要操作契约（`AssetManager`）

- `configure(ManagerConfig)`（`start` 前，可重复，后一次整体覆盖前一次）：`max_slots_per_type`（0 或 1..16,777,216）、`max_generation`（0 或 1..268,435,455）、`max_source_bytes`（0 = 默认 64 MiB）、`max_resident_bytes`（0 = 默认 256 MiB）。`load_memory`/`load`/`load_as` 的单次上限取 `min(max_source_bytes, 剩余驻留预算, 非零 LoadOptions::max_bytes)`；超限 `OutOfBudget`。
- `mount(root_path)`：只读挂载根，最多 8 个，按调用顺序解析；规则见第 6.1 节。
- `load<T>(relative_path, options/select)`、`load_memory<T>(bytes, ...)`：同步；`T` 的 `AssetTraits<T>` 给出类型/布局/视图版本；文件来源按第 6.2 节选路与缓存；内存来源每次成功都产生独立槽位与修订（不跨调用去重）。`load_as` / `load_memory_as` 按 `TypeKey`/`LayoutKey`/`FormatKey` 加载并返回 `AssetByteLease`。
- `contains` / `is_ready`：只查已发布槽表，不读文件、不隐式加载、不增加持有。
- `acquire<T>(handle)` 判定顺序：`NotInitialized` → `Busy`（Draining）→ 哨兵/保留类型 → `TypeMismatch`（先于存活检查）→ `InvalidHandle`（未分配页、越界、未存活、代数不符）→ `LayoutMismatch`（布局索引或视图版本不符）；不在缺页时发起加载。`acquire_bytes(handle)` 取无类型字节租约。
- `save_size(handle, SaveOptions)` / `save_to_file(handle, absolute_path, SaveOptions)` / `save_to_file<T, Policy>(lease, ...)` / `save_to_memory(handle, out, SaveOptions)`：序列化句柄当前修订；`SaveOptions::format_key` 空 = 默认持久格式；`revision = 0` 非法（`InvalidData`）；`dependencies` 最多 64 项，每项 `id`/`type_key` 1..63 字节；文件目标必须是绝对路径且不得位于任一只读挂载根下（`InvalidData`），原子写出见 3.3。
- `unload(handle)`：解除映射 → 推进代数（达到上限即退役）并回空闲链 → 释放修订并移除对应缓存条目；仍有外部租约返回 `Busy` 且不改状态；重复卸载旧句柄 `InvalidHandle`；Draining 允许。`clear()`：全部槽位按普通卸载语义清空并清缓存；任一外部租约则 `Busy` 且不产生部分清空。
- 异步/读批次/组/热替换/回收：见 3.4。

### 3.3 IDAS v1（`.idasset`）默认容器与文件写出

磁盘字节协议（小端，不是 C++ 结构体布局）：头 64 字节、块表项 48 字节、默认 16 字节块对齐。

```text
头： magic "IDAS" | container_version:u16=1 | header_bytes:u16=64 | flags:u32=0 | schema_version:u32
     asset_id[16] | total_bytes:u64 | chunk_table_offset:u64=64 | chunk_count:u32
     meta_chunk_index:u32 | reserved:u64=0
块表项： kind:u32(FourCC) | flags:u16 | compression:u16 | offset:u64 | stored_bytes:u64 | decoded_bytes:u64
        alignment:u32 | ordinal:u32 | checksum:u32 | reserved:u32
```

- v1 写 3 个必需块：`META(0) → DESC(0) → DATA(0)`；`kind` 为 ASCII FourCC 小端 u32；`flags` 位 0 = 必需，其它位保留（写清零）；`compression = 0` 原样，`1` 为 Zstd 保留值（未编入，读取返回 `UnsupportedOperation`）；`checksum` 为存储字节 CRC-32/ISO-HDLC，仅用于误损检测，不构成可信来源证明；`alignment` 为 1..4096 二次幂。
- `META`（必需、序号 0、不压缩，上限 64 KiB，由 `meta_chunk_index` 定位）是 IDJson 读写的严格字段 UTF-8 JSON，字段顺序 `type`、`format`、`layout`、`variant`、`revision`、`dependencies`；`dependencies` 每项 `{ "id", "type", "strength" }`，`strength` 1=硬 / 0=软，最多 64 项。
- `DESC`（必需、序号 0，上限 16 KiB）字段顺序 `type`、`format`、`layout`、`schema`、`bytes`，须与 META、头 `schema_version` 与 DATA 的 `decoded_bytes` 一致；`schema_version` 当前只支持 1。
- `DATA`（必需、序号 0）就是类型规范载荷或 `Blob` 原样字节 / `Text` canonical UTF-8 字节。
- 读取校验顺序：头/魔数/版本/长度/保留字段 → 块数与块表范围、乘加溢出、块数上限 256 → 对齐/越界/不覆盖头表/块间不重叠/`(kind, ordinal)` 唯一 → 未知必需块拒绝、未知可选块跳过 → compression/decoded 语义/必需位/ordinal → CRC 与长度上限 → META JSON 严格语义 → DESC 与 META/头/DATA 一致 → META 类型/布局/格式与请求一致 → 提取载荷到对齐缓冲并执行类型策略（`Text` 严格 UTF-8 去首部单个 BOM；媒体类型规范校验）→ 提交修订。任何失败不产生可见槽位。
- 文件写出：同目录唯一临时文件（目标名加 `.tmp-<pid>-<序号>`，独占创建）→ 写满并刷新 → 原子替换（Windows `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)`，POSIX `rename`）；任一步失败删除临时文件并保留既有目标文件；目标位于只读挂载根下在写盘前拒绝。相同输入（键、payload、AssetId、revision、依赖、variant）产生逐字节相同输出；`save_size` / `save_to_memory` / `save_to_file` 只构建当前固定修订，写盘期间不追随热更新。

### 3.4 异步、读批次、资源组、热重载与回收

- **异步请求**：`configure_async(AsyncConfig)` 只在 `start` 前（`worker_threads` 0=2、否则 1..8；`max_inflight_jobs` 0=64、否则 1..1024；`max_staging_bytes` 0=64 MiB；越界 `InvalidData`）；工作线程在第一次 `request` 时创建，不依赖静态初始化。`request<T>(relative_path, RequestOptions)` 只提交**文件来源**；成功返回票据（`Pending`），提交不做 I/O；不成功时返回 `NotInitialized`/`Busy`/`InvalidData`/`IoError`（未挂载）/`CapacityExceeded`（在途或组在途上限）/`OutOfBudget`（内存或线程创建失败）；静态策略未声明线程安全时提交即返回 `UnsupportedOperation`。相同 `(相对路径, TypeCode, layout_index, view_version, variant, 请求格式键, 静态策略身份, LoadOptions::max_bytes)` 的未完成请求合并为一个作业（**组不进入合并键**）：同键的跨组请求也只做一次读取/解析，共享同一发布修订与句柄，结果不随提交先后或工作序号变化；各票据独立持有结果。票据 `poll()` 只读状态（`Pending`/`Ready`/`Failed`/`Cancelled`/`Invalid`），不驱动完成、不阻塞；`handle()` 只在 `Ready` 后有效（无预留句柄）；`take()` 取走结果得 `AssetLease<T>`（`Pending` → `NotReady`；`Failed` 返回记录错误；`Cancelled` → `Cancelled`）；`cancel()` 幂等、不影响同作业其它票据与其它组；`reset()`/析构放弃本票。`pump_completions(max_items=0)` 由所有者线程调用，只做非阻塞出队、发布/失败/取消结算与待回收旧修订回收，不等待工作线程、不做 I/O；发布前校验缓存命中、新版本序与组/全局预算，失败/取消/关闭中的结果在所有者线程释放暂存；活动读批次期间返回 `Busy` 且不取走完成。
- **读批次**：`begin_read()` 在 `start` 之后，同一时刻只允许一个活动批次；`AssetReadBatch` 是只移 RAII 令牌（析构或 `end()` 关闭）。批次活动期间 `pump_completions`/`reload`/`unload`/`clear`/`trim_to_budget`/`release_group` 与同步加载入口返回 `Busy`（`assign_group` 只改组归属与记账，批次期间允许）；`resolve<T>(batch, handle)` 与 `resolve_batch<T>(batch, handles, out_views, out_errors)` 只做句柄解码、页/槽查找与就绪/布局校验，不分配、不加锁、不增减引用、不写日志、不做 I/O；逐项错误保持输入顺序；失败项只回紧凑错误码。`resolve_batch` 输出缓冲长度不足属调用方违约，只写落在缓冲范围内的项，不越界。借用寿命 = 批次生命期与所有者调用顺序；跨帧/跨线程长期消费改用 `AssetLease<T>`。
- **资源组**：`create_group(AssetGroupDesc)` 分配 id `1..16`（`kAssetGroupDefault = 0` 是默认组，不复用、不释放；组名合法键 1..63 且唯一）；`max_resident_bytes`/`max_pending_requests` 0 = 不设组级上限。一个修订可同时是多个具名组的成员（成员关系为保存在修订上的有界位集合，不为槽位配容器；仅属默认组的资源不占具名组成员位）。驻留分两层：全局物理驻留按数据只计一次，组驻留按成员组**逻辑各计一次**（同一修订对每个成员组各计一份字节，含待回收旧修订，各组之和可大于物理驻留）。组配额是记账上限而非容量预留：发布与缓存复用都按请求组各自检查并计入组驻留配额，某组额度不足时该组票据以 `OutOfBudget` 失败，不影响达到额度的其它组；`max_pending_requests` 限制该组尚未结算的在途作业数（同键合并的请求共享一个作业）。`assign_group(handle, group)` 是显式迁移：默认组或单一具名组归属的修订可迁到目标组（检查目标组驻留预算，`OutOfBudget` 时归属与记账不变），同时归属多个具名组的修订返回 `Busy` 且不隐式迁移其它组成员关系；不改修订、不影响借用，读批次期间允许。`release_group(group)` 先检查后动手：该组仍有在途作业、成员存在外部有效租约或组内旧修订仍被借用时返回 `Busy` 且不产生部分释放；通过后只撤本组的成员关系并扣减本组记账，修订仍属其它具名组时槽位与数据保留（`contains`/`acquire` 可读），最后一位具名组成员被释放时才卸载槽位并销毁修订；不触碰其它组或仅属默认组的资源。`group_stats` 返回该组逻辑驻留字节与尚未结算的在途作业数。组只影响记账、组配额与按组释放，不是访问控制或容量预留，创建与分配不做预占。
- **热重载**：`reload(handle, relative_path, LoadOptions, SelectOptions)` 同步在所有者线程读文件与解码，热替换同一槽位修订：逻辑句柄与代数不变，旧租约继续持有旧修订，旧修订仍计入驻留与组预算，最后一个引用释放后由所有者安全点回收；失败保留旧修订；替换同时移除并重建该槽缓存条目，新修订工作序号递增以阻止更早但未发布的异步结果覆盖新修订。仅支持运行时注册表可解析的来源；纯静态策略专用类型返回 `UnknownFormat`。
- **回收**：`trim_to_budget(target_resident_bytes)` 由所有者线程按类型编号升序、槽号升序扫描，卸载无外部租约槽位并回收待回收旧修订，直到驻留字节（含待回收旧修订）不超过目标；不记录访问热度、不做 LRU；回收所有可回收项后仍高于目标（剩余有租约）返回 `OutOfBudget`。

### 3.5 错误码与失败行为

| 错误码 | 当前产生场景 |
| --- | --- |
| `None` | 无错误 |
| `NotInitialized` | Manager 未初始化或已完成关闭 |
| `Busy` | Draining 拒绝新加载/持有/配置/注册；已冻结后改配置/注册；存在租约时 `unload`/`clear` 被阻止；活动读批次阻止结构性变化；组释放被租约/旧修订/在途作业阻止；同时归属多个具名组的修订被 `assign_group` 迁移时拒绝 |
| `InvalidHandle` | 哨兵、保留类型、代数为 0、未分配页/越界、未存活、代数不符；租约槽位不再指向该修订；空票据/已取走 |
| `NotReady` | 异步票据仍 `Pending` 时 `take()`；流送未 `ensure_base()` 就取 `base_info()` |
| `TypeMismatch` | `acquire<T>` 期望类型不符；IDAS META 类型与请求不符；目录声明类型与文件内容不符；集合条目元数据与句柄类型不符 |
| `LayoutMismatch` | 布局索引/视图版本不符；IDAS META 布局不符；注册布局索引不存在；集合条目元数据与句柄布局不符 |
| `UnknownFormat` | 无可用格式/codec、格式键未注册、自定义类型未给显式格式键、选路探测无匹配或前缀不足且没有唯一内置默认后缀候选、IDAS META 格式不符、`reload` 来源不可解析 |
| `AmbiguousFormat` | 多个扩展名候选、多个强探测候选或强/弱标识冲突；显式格式或扩展名候选与 IDAS 标识冲突；`stl.v1` 下 ASCII/二进制同时成立 |
| `UnsupportedOperation` | `is_full_file=false`；缺少读写回调方向；非 Blob/Text 的原始读取回退；非零压缩块（含 Zstd）；仅覆盖 IDAS 载荷的 codec；不支持的类型/属性组合/扩展/拓扑；载荷内嵌引用重写 |
| `UnsupportedVersion` | IDAS 容器版本/头 flags/头长度/未知必需块/schema 不为 1；`CodecDesc` 的 `abi_version`/`struct_size` 不匹配；包版本不支持；glTF 版本不支持 |
| `InvalidData` | 路径/键策略拒绝、非法 UTF-8、配置/选项取值非法、IDAS 结构/CRC/JSON 语义错误、写目标位于只读挂载根下、输出缓冲容量/对齐非法、回调返回非法数据 |
| `IoError` | 未挂载、找不到文件、打开/读取失败、非常规文件、重解析点、挂载根/目录不存在、原子写出失败、包/条目缺失 |
| `MissingDependency` | OBJ `mtllib`/glTF 外链缺失或内存来源无基路径；目录硬依赖/根缺失；集合外部硬依赖 |
| `DependencyCycle` | 目录硬依赖闭包成环或集合硬依赖成环（诊断文本给出环路径） |
| `CapacityExceeded` | 每类槽容量/代数上限耗尽、挂载数达 8、注册表/扩展 TypeCode 容量耗尽、组数达 16、异步在途/组在途请求上限、目录/包/导出条目超限、根数超限 |
| `OutOfBudget` | 超过单次来源/驻留/组/暂存/流送预算，或内部内存分配失败；回收后仍高于目标；集合/包大小超限 |
| `Cancelled` | 异步票据已取消后 `take()`（含最后一个订阅者离开或关闭排空） |

- 失败统一回滚：不发布槽位、不记账；`AssetBuilder` 外部 owner 在成功提交或失败回滚时恰好调用一次 `destroy(owner)`；失败返回非 `None` 时所有权不转移；注册/配置校验失败不改变现有状态；`unload`/`clear`/`release_group` 被阻止时不产生部分释放；目录/包/集合发布失败删除本次新写出的文件并保留既有 `catalog.json`/包文件。
- 诊断文本走本线程 `last_error()`（不格式化、不取日志器）；热查询失败只返回紧凑错误码。

## 4. 最小示例（逐字取自公开头，可编译）

### 4.1 生命周期、只读挂载与 IDAS 读写

```cpp
#include <cstddef>
#include <span>
#include <utility>

#include "IDAsset.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"
#include "IDAsset/Types/Text.hpp"

int main()
{
    namespace A = ID::Asset;
    if (!A::init())
    {
        return 1;
    }
    A::AssetManager& assets = A::AssetManager::instance();
    A::ManagerConfig config{};
    config.max_slots_per_type = 16;
    if (!assets.configure(config) || !assets.mount("F:/Assets"))
    {
        (void)A::shutdown();
        return 2;
    }

    auto loaded = assets.load<A::Text>("docs/readme.txt");       // 源 .txt：UTF-8 校验、去首部单个 BOM、保留换行
    if (!loaded)
    {
        (void)A::shutdown();
        return 3;
    }
    A::AssetLease<A::Text> lease = std::move(loaded).value();
    const A::TextView& text = lease.view();                      // 借用：寿命不得超过 lease
    (void)text.text.size();

    A::SaveOptions save{};
    save.revision = 1;
    if (!assets.save_to_file(lease.handle(), "F:/Out/docs/readme.idasset", save))
    {
        lease.reset();
        (void)A::shutdown();
        return 4;
    }
    if (auto replayed = assets.load<A::Text>("docs/readme.idasset")) // 挂载根内已有的 IDAS 文件：魔数自动识别
    {
        A::AssetLease<A::Text> replay_lease = std::move(replayed).value();
        (void)replay_lease.view();
        replay_lease.reset();
    }
    if (auto explicit_idas = assets.load<A::Text>("docs/readme.idasset", A::SelectOptions{ "idas.v1", {} }))
    {
        A::AssetLease<A::Text> packed_lease = std::move(explicit_idas).value();
        (void)packed_lease.view();
        packed_lease.reset();
    }

    (void)A::shutdown();                                         // 仍持有租约：返回 false，进入 Draining
    auto blocked = assets.load_memory<A::Text>(std::span<const std::byte>{}); // Busy
    (void)blocked;
    lease.reset();
    return A::shutdown() ? 0 : 5;
}
```

### 4.2 Mesh 与 PackedMesh：复用内置 OBJ/STL 解析构建自有交错布局

接缝声明在 `IDAsset/Codec/AssetMeshBuild.hpp`：`visit_mesh_source_canonical`（只读访视 canonical `MeshView`）与 `build_mesh_layout_from_source`（回调内用 `AssetBuilder` 恰好提交一次载荷）。格式键必须显式给出本头五个之一（`obj.v1`、`obj-merge.v1`、`stl.v1`、`stl-ascii.v1`、`stl-binary.v1`），空串或未知键返回 `UnknownFormat`；`source_path` 为空（内存输入）时不读外链并返回 `MissingDependency`。

```cpp
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "IDAsset.hpp"
#include "IDAsset/Codec/AssetMeshBuild.hpp"
#include "IDAsset/Codec/AssetPolicy.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Types/Mesh.hpp"

namespace A = ID::Asset;

struct PackedVertex { float position[3] = {}; float texcoord[2] = {}; };
struct PackedMesh {};
struct PackedMeshView { std::span<const PackedVertex> vertices{}; };

A::AssetError build_packed(void*, const A::MeshView& canonical, A::AssetBuilder& builder) noexcept
{
    const std::size_t count = A::mesh_vertex_count(canonical);
    std::vector<PackedVertex> vertices(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        vertices[i].position[0] = canonical.positions[i * 3 + 0];
        vertices[i].position[1] = canonical.positions[i * 3 + 1];
        vertices[i].position[2] = canonical.positions[i * 3 + 2];
        if (canonical.texcoords.size() >= (i + 1) * 2)
        {
            vertices[i].texcoord[0] = canonical.texcoords[i * 2 + 0];
            vertices[i].texcoord[1] = canonical.texcoords[i * 2 + 1];
        }
    }
    return builder.set_payload(vertices.data(), vertices.size() * sizeof(PackedVertex), 0);
}

struct PackedPolicy
{
    static inline constexpr std::string_view    kTypeKey          = "id.mesh";
    static inline constexpr std::string_view    kLayoutKey        = "packed.vertex.v1";
    static inline constexpr std::string_view    kFormatKey        = "pmesh.v1";
    static inline constexpr std::string_view    kCodecId          = "demo.packed.v1";
    static inline constexpr std::string_view    kExtension        = "pmesh";
    static inline constexpr std::uint32_t       kCodecVersion     = 1;
    static inline constexpr std::uint32_t       kSchemaVersion    = 1;
    static inline constexpr std::size_t         kPayloadAlignment = 16;
    static inline constexpr bool                kIsFullFile       = true;

    static A::AssetError serialize(const A::SerializeContext&, A::PayloadView payload,
                                   A::AssetWriter& writer) noexcept
    {
        // 演示格式：5 字节魔数 + 顶点数组（未写 revision/schema；生产格式应自行版本化）
        const A::AssetError error = writer.write("PMSH1", 5);
        return error != A::AssetError::None ? error : writer.write(payload.data, payload.size);
    }

    static A::AssetError deserialize(const A::ImportContext& context, A::AssetBuilder& builder) noexcept
    {
        const std::span<const std::byte> input(context.input.data, context.input.size);
        const bool is_pmesh = input.size() >= 5
            && std::to_integer<unsigned char>(input[0]) == 'P'
            && std::to_integer<unsigned char>(input[1]) == 'M'
            && std::to_integer<unsigned char>(input[2]) == 'S'
            && std::to_integer<unsigned char>(input[3]) == 'H'
            && std::to_integer<unsigned char>(input[4]) == '1';
        if (is_pmesh)
        {
            const std::size_t body = input.size() - 5;
            if (body == 0 || (body % sizeof(PackedVertex)) != 0)
            {
                return A::AssetError::InvalidData;
            }
            return builder.set_payload(input.data() + 5, body, 0);
        }
        // 源字节：复用内置 OBJ 解析，把 canonical MeshView 交给 build 回调
        const A::MeshSourceParseOptions options = A::make_mesh_source_options(context, A::kMeshSourceFormatObjV1);
        return A::build_mesh_layout_from_source(
            A::ByteView{ context.input.data, context.input.size }, options, &build_packed, nullptr, builder);
    }
};

namespace ID::Asset
{
    template <>
    struct AssetTraits<PackedMesh>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = AssetType::Mesh;   // 与默认 Mesh 同为 TypeCode 6
        static inline constexpr std::uint16_t  kLayoutIndex = 1;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = PackedMeshView;

        static View make_view(const void* data, std::size_t size) noexcept
        {
            if (data == nullptr || size == 0 || (size % sizeof(PackedVertex)) != 0)
            {
                return View{};
            }
            return View{ std::span<const PackedVertex>(static_cast<const PackedVertex*>(data),
                                                       size / sizeof(PackedVertex)) };
        }
    };

    static_assert(IsAssetType<PackedMesh>, "AssetTraits<PackedMesh> 接线不完整");
} // namespace ID::Asset

int main()
{
    namespace A = ID::Asset;
    if (!A::init())
    {
        return 1;
    }
    A::AssetManager& assets = A::AssetManager::instance();
    // 把同一 LayoutKey 登记为 id.mesh 的第 2 个布局（索引 1），与 traits 的 kLayoutIndex 对应
    // （静态策略本身只读策略常量；运行时键路径 load_as 使用同一登记）
    if (!assets.register_layout(A::LayoutDesc{ .type_key = "id.mesh", .layout_key = "packed.vertex.v1",
                                               .view_version = 1, .alignment = 16 }))
    {
        (void)A::shutdown();
        return 2;
    }

    const char obj[] = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    const std::span<const std::byte> source(reinterpret_cast<const std::byte*>(obj), sizeof(obj) - 1);
    auto loaded = assets.load_memory<PackedMesh, PackedPolicy>(source);
    if (!loaded)
    {
        (void)A::shutdown();
        return 3;
    }
    A::AssetLease<PackedMesh> lease = std::move(loaded).value();
    const A::AssetHandle handle = lease.handle();
    (void)lease.view().vertices.size();

    auto wrong_layout = assets.acquire<A::Mesh>(handle);         // LayoutMismatch：同为 TypeCode 6，布局不同
    (void)wrong_layout;

    A::SaveOptions save{};
    save.revision = 1;
    auto size = assets.save_size<PackedMesh, PackedPolicy>(lease, save);
    std::byte buffer[256] = {};
    auto written = assets.save_to_memory<PackedMesh, PackedPolicy>(
        lease, std::span<std::byte>(buffer, sizeof(buffer)), save);
    if (!size || !written)
    {
        lease.reset();
        (void)A::shutdown();
        return 4;
    }
    auto replayed = assets.load_memory<PackedMesh, PackedPolicy>(
        std::span<const std::byte>(buffer, written.value()));   // 移走源 OBJ 后仍可经自有 deserialize 恢复
    bool replay_ok = false;
    if (replayed)
    {
        A::AssetLease<PackedMesh> replay_lease = std::move(replayed).value();
        replay_ok = replay_lease.view().vertices.size() == 3;
        replay_lease.reset();
    }

    lease.reset();
    (void)assets.unload(handle);
    const bool closed = A::shutdown();
    return (replay_ok && closed) ? 0 : 5;
}
```

- 静态策略同时提供 `parse` 与 `deserialize` 时按“优先 `deserialize`，其次 `parse`”选择；需要同时支持源格式与自有文件时，在 `deserialize` 内按输入魔数分派（如例所示）。
- 回调内 `const MeshView&` 只在调用期间有效，不得保存其 span/string_view，不得抛异常，不得递归调用 Manager 入口；`build` 回调返回非 `None` 时库不发布结果，已交给 `AssetBuilder` 的载荷按契约释放。
- 运行时注册布局的等价路径：`register_layout` 注册 `packed.vertex.v1`，`register_codec` 以 `parse` 调 `build_mesh_layout_from_source`，再用 `load_memory_as(..., "id.mesh", "packed.vertex.v1", SelectOptions{ "obj.v1", {} })` 取 `AssetByteLease`，可 `acquire<PackedMesh>` 交叉校验。
- 本接缝的正式覆盖：`build_mesh_layout_from_source` 在本次归档的正式运行报告中由 `idasset.collection.packed.build_seam_*` 消费者用例经公开接口覆盖（含源 OBJ 解析派生交错布局、交叉 `LayoutMismatch`、`.pmesh` 写出与源文件移走后读回）；证据入口见第 8 节。该覆盖只限这些用例场景，不代表 `visit_mesh_source_canonical`、全部布局或全部并发/平台组合都有正式覆盖。

### 4.3 `game.weapon` 运行时注册扩展（无需改 IDAsset、无需重新编译插件）

```cpp
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>

#include "IDAsset.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Codec/AssetRegistry.hpp"
#include "IDAsset/Runtime/AssetByteLease.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"

namespace A = ID::Asset;

A::AssetError weapon_parse(void*, const A::ImportContext& context, A::AssetBuilder& builder) noexcept
{
    // 示例：整段文本作为自有载荷；真实实现应按 .weapon 语法解析、校验并调用一次 set_payload/adopt_payload
    return builder.set_payload(context.input.data, context.input.size, 8);
}

A::AssetError weapon_serialize(void*, const A::SerializeContext&, A::PayloadView payload,
                               A::AssetWriter& writer) noexcept
{
    return writer.write(payload.data, payload.size);
}

int main()
{
    if (!A::init())
    {
        return 1;
    }
    A::AssetManager& assets = A::AssetManager::instance();

    A::TypeDesc type{};
    type.type_key = "game.weapon";
    type.default_layout_key = "default";            // type_code = 0：冻结时在扩展区 0x800..0xFFE 自动分配
    if (!assets.register_type(type))
    {
        (void)A::shutdown();
        return 2;
    }

    A::LayoutDesc layout{};
    layout.type_key = "game.weapon";
    layout.layout_key = "default";
    layout.view_version = 1;
    layout.alignment = 8;                           // 1..4096 的二次幂
    if (!assets.register_layout(layout))
    {
        (void)A::shutdown();
        return 3;
    }

    A::CodecDesc codec{};                           // abi_version/struct_size 用默认值，不要手改
    codec.type_key = "game.weapon";
    codec.layout_key = "default";
    codec.format_key = "weapon.text.v1";            // 不是 TypeCode；不能用保留的 idas.v1/raw.v1
    codec.codec_id = "game.weapon.text";            // 不能占用内置保留身份
    codec.extension = "weapon";
    codec.codec_version = 1;
    codec.schema_version = 1;
    codec.alignment = 8;
    codec.is_full_file = true;                      // true=完整自定义文件；false 当前返回 UnsupportedOperation
    codec.parse = &weapon_parse;
    codec.serialize = &weapon_serialize;
    // is_thread_safe 默认 false（OwnerThreadOnly）：同步 load/load_memory 可用；异步 request 命中会拒绝
    if (!assets.register_codec(codec))
    {
        (void)A::shutdown();
        return 4;
    }

    const char text[] = "weapon: sword\n";
    auto loaded = assets.load_memory_as(
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(text), sizeof(text) - 1),
        "game.weapon", "default", A::SelectOptions{ "weapon.text.v1", {} });
    if (!loaded)
    {
        (void)A::shutdown();
        return 5;
    }
    A::AssetByteLease lease = std::move(loaded).value();
    (void)lease.view();

    A::SaveOptions save{};
    save.format_key = "weapon.text.v1";
    save.revision = 1;
    std::byte out[256] = {};
    auto written = assets.save_to_memory(lease.handle(), std::span<std::byte>(out, sizeof(out)), save);
    const A::AssetHandle handle = lease.handle();
    lease.reset();
    (void)assets.unload(handle);
    const bool closed = A::shutdown();
    return (written && closed) ? 0 : 6;
}
```

- 文件路径等价用法：`mount("F:/Assets")` 后 `load_as("x.weapon", "game.weapon", "default", SelectOptions{ "weapon.text.v1", {} })`；不显式给 `format_key` 时按扩展名 `.weapon` 与有界探测选路。`save_to_file` 目标不得位于只读挂载根下。
- 需要编译期 `AssetLease<Weapon>` 视图时，在消费者命名空间特化 `AssetTraits<Weapon>`（`kType` 取已注册的扩展编号如 `0x800`、`kLayoutIndex` 与 `register_layout` 分配索引一致、`kViewVersion`、`View`、`make_view`），并可用静态策略 `<Weapon, WeaponPolicy>` 走 `load<T, Policy>`/`save_*<T, Policy>`；静态策略要求 `kIsFullFile = true`，其余必需字段与可选回调见第 6.2 节。
- 回调 `user`、函数指针与字符串在注册表有效期内（含遗留修订销毁前）必须保持有效；注册冻结后要换表只能完整 `shutdown` 再 `init`。

## 5. 线程归属、预算、阻塞与借用寿命

### 5.1 线程归属

- `init()` / `shutdown()` 必须由产品侧**串行调用**；二者幂等。首次初始化线程是所有者线程。
- **所有者线程单线程模型**：`configure` / `configure_async` / `mount` / `register_*` / `start` / `load` / `load_memory` / `load_as` / `load_memory_as` / `contains` / `is_ready` / `acquire` / `acquire_bytes` / `save_*` / `unload` / `clear` / `request` / `pump_completions` / `begin_read` / `resolve` / `resolve_batch` / `reload` / `trim_to_budget` / `create_group` / `assign_group` / `release_group` / `group_stats`，以及租约 `clone()`、`AssetRequest` 除析构外成员、`export_collection`、`write_collection_package`、`load_collection_closure`、`AssetCollectionClosure::acquire`/`soft_dependencies`，全部限所有者线程串行调用；实现不加内部锁，并发调用是数据竞争（未定义行为）。
- 例外：`AssetLease` / `AssetByteLease` 的析构与 `reset()` 可在任意线程（单次原子递减）；`AssetRequest` 析构可在任意线程（原子递减/退订/结果引用释放，不触碰管理器）；`AssetChunkLease` 析构与 `reset()` 可在任意线程；`AssetCollectionClosure::acquire` 返回的新租约可跨线程析构；`is_initialized()` 是原子读，可在其它线程查询；`AssetCatalog`/`AssetPackage`/`AssetCollectionMount` 打开后只读快照的 `entries`/`find`/`open_source`/`read_at`/`verify`/`catalog`（及目录的 `hard_closure`/`find_hard_cycle`）可多线程并发（`close`/移动/析构须串行）；`AssetStreaming` 打开后 `chunks()`/`find_chunk()` 可并发，其余缓存/计数入口须所有者线程串行；`AssetSource::read_at` 可并发（`close()` 串行）；只读成员/目录视图在所属对象 `close()` 或析构后失效。
- 异步工作线程：只做挂载根有界读文件、选路探测、库内置格式或显式 `is_thread_safe` codec 的 `probe`/`parse`/`deserialize`/`validate` 与私有暂存；不触碰全局槽表、缓存、预算计数与结构变更；发布/失败/取消结算与暂存回收只在所有者线程 `pump_completions`。`OwnerThreadOnly`（默认）自定义 codec 的异步请求：静态策略在 `request` 返回 `UnsupportedOperation`，运行时注册 codec 的票据在 `pump_completions` 后以 `UnsupportedOperation` 失败；`adopt_payload` 的 `destroy` 只有 `is_thread_safe = true` 才允许在 IDAsset 线程执行，否则只在所有者线程执行（不得依赖实现细节，按公开契约线程安全）。
- 回调线程例外：异步请求的 `probe`/`parse`/`deserialize`/`validate` 在 IDAsset 工作线程执行（必须线程安全且不得重入 Manager）；同步加载与写出回调仍在所有者线程执行；`AssetMeshBuild.hpp` 的访视/build 回调在调用线程同步执行。所有回调不得把异常抛出模块边界、不得直接发布槽位、不得递归调用 Manager 入口、不得长期保存上下文指针。
- IDLog 生命周期必须覆盖本模块日志使用期：`init()` 先调 `::ID::Log::init()` 再创建 `IDAsset` 日志器；`shutdown()` 只销毁本模块日志器，不调用 `::ID::Log::shutdown()`；`::ID::Log::shutdown()` 之后不得再调本模块入口。日志器未就绪时日志静默丢弃，不影响返回值与 `last_error()`。消费者拿不到本模块日志器。

### 5.2 预算

- 全局：`ManagerConfig::max_source_bytes`（默认 64 MiB，同时是 `AssetWriter` 单次输出上限）、`max_resident_bytes`（默认 256 MiB，按对外数据字节记账，含待回收旧修订）；`LoadOptions::max_bytes` 与全局取较小值；保存前校验，失败 `OutOfBudget`。
- 异步：`AsyncConfig::max_staging_bytes`（默认 64 MiB）限制解码后暂存合计；组可设 `max_resident_bytes`/`max_pending_requests`；`trim_to_budget` 只回收无外部租约的槽位与待回收旧修订。
- 包/目录/集合/流送：`AssetCatalog` 单文件默认上限 4 MiB、4096 条目；`AssetPackage` 打开受 `max_package_bytes` 与索引上限 8 MiB、65536 条目约束；`export_collection` 单条目上限 128 MiB、256 条目/1024 引用/64 根；`AssetStreaming` 驻留块预算默认 8 MiB（上限 256 MiB）、容器上限 256 MiB、单块上限 256 MiB。超限按各头返回 `OutOfBudget`/`CapacityExceeded`。

### 5.3 阻塞与非阻塞

- **同步阻塞**（所有者线程）：`load`/`load_memory`/`load_as`/`load_memory_as`（`load_memory` 复制/接管载荷；文件来源读文件与解码）；`save_*`（构建完整目标字节；`save_to_file` 写临时文件、刷新、原子替换）；`reload`（所有者线程读文件与解码）；`export_collection`、`write_package_file`、`write_collection_package`（顺序写文件/包）；`AssetCatalog::open_file`/`open_overlay`、`AssetPackage::open_file`、`AssetSource::open_file`（读文件）；`AssetStreaming::ensure_base`/`pin_chunk`/`pin_range`/`read_range`/`update`（读所需块并校验 CRC）。
- **非阻塞**：`request<T>` 只做校验、入队与在途合并，不做 I/O；`AssetRequest::poll` 不驱动完成、不阻塞；`pump_completions` 只出队结算，不等待工作线程、不做 I/O；`begin_read`/`resolve`/`resolve_batch`/`contains`/`is_ready`/`acquire` 等查询/借用路径不做 I/O、不等待；`configure`/`mount`/`register_*` 为冷路径（路径转换与属性查询、定长复制）；`unload`/`clear` 释放槽位与修订。
- `shutdown()` 会取消全部在途作业、等待工作线程结束并丢弃未发布暂存；未取走结果的票据保持 `Ready` 继续使关闭返回 `false`；活动读批次结束前关闭不完成。

### 5.4 借用寿命

- `AssetLease<T>::view()` / `AssetByteLease::view()` 只允许从左值取得，借用寿命不得超过租约寿命；右值取视图被删除（`view() const && = delete`）。租约固定一个不可变修订：不因槽位后续变化、`reload` 或新请求而换修订；销毁/`reset()` 后借用立即失效。
- `AssetReadBatch` 内 `resolve<T>` / `resolve_batch<T>` 返回的视图借用寿命 = 批次生命期与所有者调用顺序；批次期间禁止结构性变化；跨帧/跨线程长期消费必须改用 `AssetLease<T>`。
- `AssetChunkLease::bytes()` 借用不得超过租约寿命（右值取视图删除）；租约存活期间缓存不会回收该块，快照关闭也不使其失效。
- 各类型视图（`TextView`、`MeshView`、`TextureView` 等的 span/string_view）都借用修订数据，寿命同租约/批次；导入回调里的 `canonical` `MeshView` 只在回调执行期间有效。
- `ImportContext` / `SerializeContext` / `ByteView` / `PayloadView` 只在回调期间有效；`AssetBuilder` / `AssetWriter` 只能在回调期间使用。

## 6. 文件挂载、只读根、内存与扩展契约

### 6.1 挂载根、路径策略与只读语义

- **挂载根（只读盘符根）一律只读**：`mount(root_path)` 接受 UTF-8 绝对路径（Windows 盘符绝对或 UNC 前缀，其它平台 `/` 开头），长度含 NUL < 1024 字节，不含 NUL/控制字符，必须是已存在的目录；上限 8 个；按挂载顺序取第一个存在该文件的根；任一根下存在路径但违反策略（重解析点等）立即失败，不再尝试后续根。挂载根自身是产品提供的可信锚点，不检查自身是否重解析点。
- 相对路径（`load`/`load_as`/`request`/`reload`）：非空、UTF-8、不以分隔符开头，`/` 分隔（`\` 也视为分隔符并归一），总长不超过 4096 字节、单组件不超过 255 字节；组件非空、不得为 `.`/`..`、不得含 `:` 与 `< > " | ? *` 及控制字符；组件不得以 `.`/空格结尾，不得为 Windows 保留设备名。
- 写出路径：UTF-8 绝对路径、长度含 NUL < 1024、不含 NUL/控制/保留字符、无 `.`/`..` 组件与尾部分隔符、Windows 下拒绝尾部点/空格与保留设备名；**目标位于任一已挂载根下（规范化分隔符前缀比较，Windows ASCII 大小写不敏感）时在写盘前返回 `InvalidData`**。
- 重解析点与文件类型：挂载根之下逐段检查，任一段带 `FILE_ATTRIBUTE_REPARSE_POINT`（Windows 符号链接/联接点/云占位等）或 POSIX 符号链接一律拒绝；末段必须是常规文件；Windows 打开用 `FILE_FLAG_OPEN_REPARSE_POINT` 并在句柄上复核；POSIX 末段 `O_NOFOLLOW` + `fstat` 复核。已知残留：逐段检查与打开之间存在 TOCTOU 窗口；Windows `\\?\` 长路径前缀与超 260 字符路径未验证；POSIX 中间组件只做 `lstat`，未做 `openat` 逐段句柄遍历。
- 文件/内存来源：`load` 从挂载根读文件并缓存；`load_memory` / `load_memory_as` 复制或接管输入字节，不保留调用方缓冲，**不跨调用去重**（每次成功产生独立槽位与修订）。内存输入没有稳定来源与基路径：OBJ `mtllib`、glTF 外部 buffer、材质外部图像路径等外链在内存来源返回 `MissingDependency`（除非调用 `AssetMeshBuild.hpp` 时显式提供 `external` 读取器；`source_path` 为空时该接缝不调用外链回调）。

### 6.2 选路、缓存与扩展

- **读选路顺序**：① 显式 `SelectOptions::format_key`（找不到 `UnknownFormat`，缺读写回调 `UnsupportedOperation`，与输入 IDAS 标识冲突 `AmbiguousFormat`）；② `IDAS` 魔数：内置 Mesh/Model/Material 默认布局走 `mesh.v1`/`model.v1`/`material.v1` 载荷 codec（非默认布局 `LayoutMismatch`），Blob/Text/媒体类型默认布局走通用 IDAS v1（`META` 类型/布局/格式不符分别 `TypeMismatch`/`LayoutMismatch`/`UnknownFormat`），扩展名候选命中自定义 codec 时与 IDAS 标识冲突返回 `AmbiguousFormat`；显式 `idas.v1` 要求输入带 IDAS 魔数（否则 `InvalidData`）；③ 扩展名候选（按 `(TypeKey, LayoutKey)` 与末段扩展名匹配，大小写归一）+ 最多 512 字节有界前缀 `probe`（内置 OBJ/STL 判定同时取得真实输入总长度）：唯一强匹配才选中，零匹配 `UnknownFormat`，多个强匹配或强/弱标识冲突 `AmbiguousFormat`。内置二进制 STL 的结构证据要求声明三角数非零、含二进制字节且受检精确满足 `84 + 50 × N == 总字节数`，只让位于 GLB（`glTF`）与 IDAS 强标识，不用 PNG/JPEG/RIFF 等无关签名作黑名单；ASCII STL 与 OBJ 只认完整行关键字证据，前缀截断的残行不作证据，文本格式遇二进制字节判反证。无后缀输入中内置 OBJ/STL 仅凭前缀与总长判定，前缀没有证据时不猜格式（`UnknownFormat`）；带 `.obj`/`.stl` 且唯一内置默认候选时前缀不足交给完整解析器判定（解析失败按解析器错误返回），出现反证或多候选时不回退；显式 `format_key` 始终优先且不经过 `probe`；④ 仅 Blob/Text 默认布局在既非 IDAS 也无 codec 匹配时回退原样读取；⑤ 内置 codec 身份 `idasset.idas.v1`、`idasset.raw.v1` 及各格式内置身份保留，用户注册同名返回 `InvalidData`。
- **写选路**：`SaveOptions::format_key` 空或 `idas.v1` 时，Blob/Text/媒体类型默认布局走通用 IDAS v1 封装（写前做 Text UTF-8 或媒体规范载荷严格校验），Mesh/Model/Material 默认布局走各自内置载荷 codec（`mesh.v1`/`model.v1`/`material.v1`）；显式 `raw.v1` 只覆盖 Blob/Text 默认布局；自定义类型必须显式给出已注册/策略提供的格式键，缺失返回 `UnknownFormat`，格式无 `serialize` 返回 `UnsupportedOperation`。
- **缓存**（仅文件来源）：键 = 规范化绝对路径 + 输入 FNV-1a 64 指纹与长度 + `TypeKey`/`LayoutKey`/`FormatKey` + `variant` + `TypeCode`/`layout_index`/`view_version` + 完整 `LoadOptions` + codec 身份与版本；命中且槽位仍存活、代数/布局/视图版本一致时返回指向同一不可变修订的租约（同一句柄，不重复解析、不占新槽位）。不同 codec/选项/布局不串缓存；内容变化产生新条目，旧条目在 `unload`/`clear`/命中复核时清理；指纹只加速缓存判定，不是安全哈希。缓存写失败不使加载失败；内存来源不去重。
- **自定义 CPU 负载**：回调通过 `AssetBuilder` 二选一提交——`set_payload(data, size, alignment=0)` 由库受检对齐复制（`alignment=0` 用本次默认对齐 = 布局 alignment 与 codec alignment 较大者；非 0 必须是 1..4096 二次幂且不低于默认对齐）；`adopt_payload(owner, data, size, alignment, destroy)` 接管外部存储（`owner`/`destroy` 必须非空；库在成功提交或失败回滚时恰好调用一次 `destroy(owner)`；返回非 `None` 时所有权不转移）。提交前可选 `validate`；提交时仍按类型策略处理文本/BOM。`AssetWriter::write` 按调用顺序追加，上限 `ManagerConfig::max_source_bytes`，超限/溢出/分配失败返回 `OutOfBudget` 并进入粘性失败状态。
- **静态策略路径**（`load<T, Policy>` / `load_memory<T, Policy>` / `save_size<T, Policy>` / `save_to_file<T, Policy>` / `save_to_memory<T, Policy>`）：策略类型在消费者模块满足 `IsAssetPolicy` 即可，无需先注册；结果仍由同一 Manager 发布并进入同一缓存键（身份取策略字符串，不取函数地址）。必需 `static inline constexpr`：`kTypeKey`、`kLayoutKey`、`kFormatKey`、`kCodecId`（合法键；格式键不得为 `idas.v1`/`raw.v1`，codec 身份不得占用内置保留身份）、`kCodecVersion`、`kSchemaVersion`（非 0）、`kPayloadAlignment`（1..4096 二次幂）、`kIsFullFile`（必须 `true`，`false` 返回 `UnsupportedOperation`）；可选 `kExtension`（小写、不带点）、`kIsThreadSafe`（默认 false = OwnerThreadOnly），可选静态函数 `parse` / `deserialize` / `serialize` / `probe` / `validate`（缺方向返回 `UnsupportedOperation`；同时提供 `parse` 与 `deserialize` 时优先 `deserialize`）。策略可见性只在消费者模块，跨 DLL 仍按同一工具链/运行库 ABI 约定传 POD、不传 STL/异常/RTTI。
- **运行时注册路径**：`register_type(TypeDesc)`（`type_code = 0` 冻结时在扩展区 `0x800..0xFFE` 按注册顺序分配；显式编号必须在扩展区且不冲突；内置键不可重定义；最多 128 类型）、`register_layout(LayoutDesc)`（类型已注册；每类型布局索引按注册顺序从 0 分配；`view_version >= 1`；最多 8 布局/类型）、`register_codec(CodecDesc)`（类型/布局已注册；`format_key`/`codec_id` 不得为保留值；`extension` 为空或小写合法；版本非 0；对齐合法；至少一个回调非空；同一 `(TypeKey, LayoutKey, FormatKey)` 唯一；`is_full_file = false` → `UnsupportedOperation`；最多 128 codec；`is_thread_safe` 默认 false）。`abi_version`/`struct_size` 保持默认值，手改会导致 `UnsupportedVersion`。

### 6.3 目录（`catalog.json`）、资源包（`.idpak`）与集合

- **`AssetCatalog`（散文件目录）**：打开一个目录内的 `catalog.json`（v1，根只允许 `catalog_version` 与 `entries` 两个键；文件默认上限 4 MiB、最多 4096 条目；由 IDJson 严格读写）。每个条目必须给出九个字段：`id`（32 位小写十六进制）、`type`、`format`、`layout`、`variant`、`path`（规范相对路径，整串 ≤ 255 字节，`/` 分隔）、`revision`、`deleted`、`dependencies`（`strength` 1=硬 / 0=软）；重复 ID/依赖、未知或缺失字段、非法键/路径/修订一律 `InvalidData`。`serialize_catalog` / `write_catalog_file` 确定性写出（条目按 ID 字节升序、依赖硬在前软在后并按 ID 升序去重、硬覆盖同目标软依赖、无时间戳），`write_catalog_file` 把 `catalog.json` 作为最后一步原子发布（各条目文件由调用方先写好）。`open_overlay` 按层合并（低优先级在前、高优先级整体覆盖同 ID 条目；`deleted=true` 的 tombstone 显式保留，用 `is_tombstone` 区分“已删除”与“不存在”）。`hard_closure(roots, out)` 给出含各根自身的硬依赖闭包（根顺序、依赖 ID 升序深度优先；缺失或 tombstone → `MissingDependency`；成环 → `DependencyCycle`）；`find_hard_cycle(out)` 只查硬依赖环并报告环路径。**限制**：`variant` 只是字段/查询，不做语言/平台多候选自动挑选；没有自动热更新；**目录与 Manager 之间没有新增桥接 API**——消费方在 `AssetCatalog` 查到 `relative_path` 后自行 `mount(<目录>)` 再 `load<T>(relative_path)`，或直接使用 `AssetCollectionMount`/`load_collection_closure` 读回闭包。目录快照不可变，`entries()`/`find()` 视图在 `close()` 后失效。
- **`AssetPackage`（`.idpak` v1）**：磁盘协议小端，头 48 字节、条目表项 64 字节 + 字符串表，`magic = "IDPK"`、`index_version = 1`、数据区 16 字节对齐；打开时一次校验头/索引区 CRC/条目路径（规范相对路径且严格按字节升序，重复或未排序拒绝）/区间不越界不重叠/对齐/`decoded_bytes == stored_bytes`/长度上限（包上限由调用方给，索引上限 8 MiB、条目上限 65536）。v1 零压缩体：`compression = 1`（Zstd 保留值）未编入，打开或读取返回 `UnsupportedOperation`。`open_source(path)` / `read_at(path, offset, out)` 只读该条目区间、不读其它条目、不整包解压；`verify(path)` 顺序读完整条目核对 CRC（离线完整性检查，不走快速路径）；范围源持有一份包快照引用，包 `close()` 后已有范围仍可读完。`write_package_file` 确定性写出并临时文件+刷新+原子替换。`.idpak` 不写句柄，不持有 `AssetHandle`。
- **`AssetCollection`（导出、打包与闭包读回）**：`export_collection(directory, items, references, root_temp_keys, out_entries)` 按显式条目/引用/根导出：未指定 `stable_id` 时按内容确定性派生 128 位 ID、按稳定 ID 去重，经 `save_size`/`save_to_memory` 写出条目文件（路径 `<稳定 ID 的 32 位小写十六进制>.idasset`），最后以 `catalog.json` 原子发布；只导出从根经硬引用可达的闭包，软引用只写目录；既有快照文件不覆盖/不删除，冲突失败并回滚本次新写文件。`write_collection_package(directory, abs_package_path)` 把目录打成 `.idpak`（包内 `catalog.json` 与目录文件字节一致）。`AssetCollectionMount::open_directory` / `open_package` 打开后，`load_collection_closure(mount, root_ids, CollectionClosureOptions)` 按根 ID 求硬依赖闭包，逐项经 `load_memory_as` 加载为独立修订并由 `AssetCollectionClosure` 强持有全部 `AssetByteLease`（软依赖不加载、只列 ID）；缺失硬依赖/成环/类型不符分别 `MissingDependency`/`DependencyCycle`/`TypeMismatch`；闭包只移，`close()` 释放租约但不卸载 Manager 槽位；成员/目录视图在 `close()` 或析构后失效。**限制**：载荷内嵌 ID 引用（如写在业务载荷字节里的引用）不支持重写——条目 `has_embedded_references = true` 或引用 `CollectionReferenceKind::Embedded` 返回 `UnsupportedOperation`；不负责运行期热更新、补丁优先级、语言/平台回退。
- **`AssetSource`**：散文件与包内区间共用的只读有界随机读取（`open_file(abs_path, max_bytes)`、`size()`、`read_at(offset, out)`、`close()`）；`read_at` 不截断、不部分读取（越界整段 `InvalidData`），每次独立定位读可多线程并发，`close()` 必须串行；它是存储层能力，不等同业务流送。

### 6.4 分块流送（`AssetStreaming`）与局限

- `AssetStreaming` 只解析 **IDAS v1 容器**（散文件、包条目或移交的 `AssetSource`）：打开时只读头与块表（不读块体），`ensure_base()` 只 pin 并校验 `META` 块及 META JSON，成功后 `is_base_ready()` 为真；`is_fully_resident()` 表示全部块当前驻留且已校验。
- `pin_chunk(index)` / `pin_chunk(kind, ordinal)` / `pin_range(index, offset, size)` 按需读取该块区间并核对 CRC-32（已驻留命中），返回 `AssetChunkLease`（持有块引用，租约内存活期间不回收）；`read_range` 是 pin→校验→复制→释放；`update(max_chunks)` 由上层显式驱动，在预算内按 `META → DESC → 其余已知必需块 → 未知可选块`（同组按块序号）预取，预算不够的块计入 `skipped_for_budget` 不失败；`stats()` 给出驻留块数/字节、命中/未命中、回收数、校验失败计数；预算不足回收无租约块（最近使用顺序），全部有租约且预算不足返回 `OutOfBudget`。
- **尚未实现的业务级流送**：不做纹理 mip/页、网格 LOD、音频/视频时间块、场景 cell 的业务选择与优先级调度；无后台线程、异步预取队列、单帧发布字节限额；不做 Zstd 等压缩解码（压缩块返回 `UnsupportedOperation`）；不支持跨块 `pin_range`/`read_range`；不管理 GPU/音频设备内存（由消费插件另行管理）。

## 7. 配置、制品与构建信息

| 清单字段 | 取值 |
| --- | --- |
| `name` | `IDAsset` |
| `dependencies` | `["IDLog", "IDJson"]`（必选上游；`PRIVATE` 链接，不传播 include 路径） |
| `requirements` | `[]`（静态/动态皆可，默认 `STATIC`） |
| `header_dirs` | `["include"]` |
| `common_headers` | `["Core/Core.hpp", "IDHandle.hpp", "Singleton.hpp"]` |
| `source_dirs` | `["src"]` |
| `vendor_dirs` | `["vendor/stb_image"]` |
| `shared_vendors` / `options` | 均为空数组 |
| `files` | `["vendor/stb_image/LICENSE", "vendor/stb_image/VENDOR.md"]` |

- **硬依赖**：`IDLog`、`IDJson`（清单 `dependencies` 为必选上游；均 `PRIVATE` 链接，不传播 include 路径）。`IDLog` 提供日志器生命周期与底层日志；`IDJson` 提供 JSON 解析/写出语义（IDAS META/DESC、目录 `catalog.json` 与 JSON 文档校验都经它，不在本插件复制第二套 JSON API）。`Common` 是隐含上游，经 `IDCommonHeaders` 以 `PUBLIC` 链接，不在清单 `dependencies` 中。消费方需自行保证这两个上游可链接并在需要处包含其公开头。
- **三方资产**：`vendor/stb_image` 为单头图像解码库 `stb_image.h` v2.34（锁定上游提交与校验见 `vendor/stb_image/VENDOR.md`），许可为 public domain / MIT 双许可，`LICENSE` 与 `VENDOR.md` 随交付保留；仅由私有源 `src/Import/Media/StbImageImport.cpp` 以相对路径包含并定义 `STB_IMAGE_IMPLEMENTATION`，不进入公开头，不新增 include 根，不联网、不依赖系统库与全局编译开关。消费方不需要也不应引用该 vendor。
- 构建形态开关在 `CMakeLists.txt`：`option(IDASSET_BUILD_SHARED "Build IDAsset as a shared library" OFF)`；静态分支对目标 `PUBLIC ID_ASSET_STATIC`，共享分支 `PRIVATE ID_ASSET_EXPORTS`；`ID_ON_DEBUG` 为真时 `PRIVATE IDASSET_DEBUG`。消费者不要自行定义这些形态宏。目标 `PUBLIC include/`、`PRIVATE src/`，`PUBLIC IDCommonHeaders`，`PRIVATE IDLog IDJson`。本插件不读配置文件与环境变量；日志配置经 `IDLog` 公开接口由上层调整。
- 清单 `plugin_config.json` 当前没有版本字段（属清单模型缺口）；插件版本与接口版本以 `include/IDAssetCore.hpp` 为准。清单 `options` 为空，本插件没有插件级编译功能开关；裁剪构建不在当前清单模型中表达。

## 8. 验证状态与版本

**证据入口与口径（本次归档；路径相对工程根，结论取自归档命令的真实退出码与报告，不以静态阅读推断判定或性能）**：

- **正式运行（本次归档）**：`out/verify/T265/run/final/`。`run-log.txt` 与 `analysis-1.txt` 记录串行四格 `Benchmark.exe --idasset-only` 与默认全量运行；各格原始报告、退出码、运行身份与子进程捕获见 `debug-shared/`、`debug-static/`、`release-shared/`、`release-static/`、`full-release-static/`，运行前后二进制哈希见 `pre-run-baseline.txt` 与 `post-run-runtime-check.txt`。
- **构建（本次归档）**：`out/verify/T265/build/final/`。四个变体（Debug/Release × STATIC/SHARED）的 configure/build 日志、退出码、产物清单、哈希与运行快照见各变体目录及 `postcheck.txt`；四格 configure/build 退出码均为 0，但构建成功不等于运行通过。
- **四格 IDAsset 范围（本次归档）**：四格 `--idasset-only` 的 IDAsset 正确性 0 失败；静态两格各有 1 项按构建形态 `Skip`（跨 DLL 共享拓扑只在 SHARED 构建取证）；性能区有未评级/`[UNCOVERED]` 项，进程退出码 2 来自 ungraded 位，不是正确性失败。逐项计数、未评级项与警告以归档报告为准。
- **默认全量（本次归档）**：Release STATIC 默认全量的 IDAsset 域 0 失败；全域唯一失败为 `id.project.g9.derived_options`（ID 域，不在本插件范围），进程退出码 3。该失败不归因于 IDAsset，也不能据此宣称全量全绿。
- **PackedMesh 构建接缝（本次归档）**：`build_mesh_layout_from_source` 由正式报告中的 `idasset.collection.packed.build_seam_*` 消费者用例经公开接口覆盖（含 OBJ 派生交错布局、交叉 `LayoutMismatch`、`.pmesh` 写出与源文件移走后读回）；`visit_mesh_source_canonical` 与所有布局组合不在本次归档的覆盖声明内。
- **性能（本次归档）**：四格与全量已有性能指标但含未评级项；本文件不转抄读数、比值或评级，也不作"性能达标"结论。
- **本次归档之外**：当前还会在单独目录增加两项测试；它们不在本次归档证据内，不写成已通过，也不据此宣称覆盖全部并发时序、性能或平台。
- **未验证平台/配置**：MSVC、Linux、非 Windows 路径分支、LTO、`ID_ON_DEBUG=OFF` 对照等本次归档无证据；不要用其它插件或开发期结果代填。

**版本与接口版本**：

- 插件版本 `0.1.0`（`ID_ASSET_VERSION_MAJOR` = 0、`MINOR` = 1、`PATCH` = 0）。
- 接口版本 `3`（`ID_ASSET_API_VERSION = 3`，`CodecDesc` ABI 3：`kCodecDescAbiVersion = 3`）：`CodecDesc` 偏移 0 的 `abi_version`/`struct_size` 与 `is_thread_safe` 相对接口 2 为破坏性布局变更，必须重新编译消费者；破坏性变更必须递增接口版本并同步公开头与本文件。
- 公开命名空间：`ID::Asset`。
