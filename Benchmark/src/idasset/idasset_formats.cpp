#include "idasset/idasset_formats.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "IDAsset.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"
#include "IDAsset/Types/AudioClip.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "IDAsset/Types/DataTable.hpp"
#include "IDAsset/Types/Document.hpp"
#include "IDAsset/Types/Material.hpp"
#include "IDAsset/Types/Mesh.hpp"
#include "IDAsset/Types/Model.hpp"
#include "IDAsset/Types/Text.hpp"
#include "IDAsset/Types/Texture.hpp"
#include "benchmark_support.hpp"
#include "idasset/idasset_test_support.hpp"

/**
 *  IDAsset 源格式与内置类型正确性用例（P2 已落地的公开能力）。
 *
 *  契约来源：`IDPlugin/IDAsset/include` 下的公开头（`Types` 子目录、`Runtime/SelectOptions.hpp`、
 *  `Runtime/SaveOptions.hpp`、`Storage/AssetFormat.hpp`）与 `docs/IDAsset.md`。
 *
 *  覆盖：
 *  - OBJ/MTL：独立索引、负索引以外的基本索引形式、缺 UV/缺法线、多对象默认拒绝与 `obj-merge.v1` 合并、
 *    多对象 `load<Model>` 保留节点、MTL 单/多材质（variant 选择）、`mtllib` 外链相对目录解析、材质槽名、
 *    缺外链 `MissingDependency`、越界索引与非有限值 `InvalidData`、部分角点缺 UV 的 `UnsupportedOperation`；
 *  - STL/OBJ 内存无扩展名：有界 probe 按内容与前缀/已知总长度自动选路（ASCII STL、solid 头二进制 STL、
 *    代表性 OBJ），未知数据与长度不符的无关二进制 `UnknownFormat`，只有两个真实 probe 同时匹配才报
 *    `AmbiguousFormat`；显式格式键优先且错数据不兜底；有后缀合法长注释/首行 vp 等 OBJ 与跨 512 字节长
 *    solid 名 ASCII STL 仍交解析器；扩展名正确但内容损坏交解析器报 `InvalidData`；
 *    84 字节边界按实际解析语义（count=0 为空网格成功、count=1 长度不符 InvalidData）；
 *    另有 ASCII、首字节为 `solid` 或 `{` 头（总长 > 512 且 84+50×count 正确）的二进制、
 *    `84 + 50 × N` 长度不符、非有限坐标、显式 `stl-ascii.v1` / `stl-binary.v1`；
 *    Mesh 视图的顶点/索引/法线/包围盒/子网格实值；
 *  - glTF/GLB：内嵌 data URI、GLB BIN chunk、稀疏 accessor 覆盖与非索引图元生成索引、多网格 variant 选择与
 *    `gltf-merge.v2` 合并、Model 节点实例/层次/变换与材质绑定、挂载根内相对外链 buffer、内存来源外链
 *    `MissingDependency`、必需扩展/非三角拓扑/版本/截断长度/非法 JSON 反例；
 *  - 默认全部内置类型往返：Blob/Text/Document/DataTable/Texture/AudioClip 默认格式键走 IDAS v1 容器；
 *    Mesh/Model/Material 默认格式键走各自 IDAS 载荷 codec；按容器魔数读回并比较核心字段与内容；
 *  - IDAS 往返：Mesh / Model / Material 以 `mesh.v1` / `model.v1` / `material.v1` 写出（确定性、revision 差异、
 *    revision=0 拒绝、缓冲不足 `OutOfBudget`），用独立 CRC-32 与公开头字段核对容器布局，读回比较几何/节点/材质实值；
 *    类型错配 `TypeMismatch`、数据块 CRC 损坏、META 校验和损坏、截短均 `InvalidData`；文件写出经挂载目录读回；
 *    只读挂载根下写出被拒绝；
 *  - 纹理：PNG / JPEG / BMP / TGA / HDR 的尺寸、像素格式、色彩空间与像素实值（HDR 为 Rgba16f 线性、按半精度容差比较），
 *    TGA 内存来源无格式键 `UnknownFormat`、显式格式键错配、`srgb` 变体用于 HDR 拒绝、BMP/TGA 写出再读回一致、
 *    PNG/JPEG/HDR 无编码器 `UnsupportedOperation`；
 *  - 音频：WAV 非固定 44 字节头（18 字节 `fmt ` 块、`LIST` 未知块、奇数 `data` 块补位）、8 位与 16 位立体声实值、
 *    截断/不支持编码/`block_align` 不符反例，写出 IEEE float WAV 再读回一致；
 *  - 文档与表格：JSON 文档去单个 BOM、语法错误/尾随内容/非法 UTF-8/空输入拒绝、写出原样文本；
 *    CSV/TSV 列类型推断（String / Int64 / Float64）、空值与空串区分、引号规则、导出再导入一致与反例。
 *
 *  纪律：
 *  - 测试样本全部在本 TU 运行时生成并写入构建注入的临时目录（`TempPath`）；不写工作台资料目录、不写用户工程；
 *  - 每个用例自包含：先建立干净会话、挂载本用例夹具根，结束时释放租约并静默 shutdown；
 *  - 未落地的能力（FBX/PLY、压缩纹理、HDR 写出、压缩音频等）不设用例、不记 Skip/Uncovered，只在报告说明行列出。
 */

namespace
{
    namespace IdAssetTest = ID::Bench::IdAssetTest;

    using ID::Asset::AssetError;
    using ID::Asset::AssetHandle;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::AudioClip;
    using ID::Asset::Blob;
    using ID::Asset::DataTable;
    using ID::Asset::Document;
    using ID::Asset::Material;
    using ID::Asset::Mesh;
    using ID::Asset::Model;
    using ID::Asset::SaveOptions;
    using ID::Asset::SelectOptions;
    using ID::Asset::Text;
    using ID::Asset::Texture;
    using ID::Bench::Check;
    using ID::Bench::ReportLine;
    using ID::Bench::Skip;
    using ID::Bench::TempPath;

    constexpr const char* kRedirectUnavailable =
        "环境不适用：StdoutRedirect 无法建立（非 Windows 平台未实现），生命周期入口的 IDLog 终端日志无法与报告输出分离";

    // ---- 会话与文件辅助 ----

    bool begin_or_skip(const char* skip_name) noexcept
    {
        bool redirected = false;
        if (IdAssetTest::begin_session(redirected))
        {
            return true;
        }
        if (!redirected)
        {
            Skip(skip_name, kRedirectUnavailable);
        }
        else
        {
            Check(false, std::string(skip_name) + ".init",
                  IdAssetTest::with_last_error("前置：干净会话 init() 应返回 true，未建立可运行会话"));
        }
        return false;
    }

    bool end_session_checked(const char* check_name) noexcept
    {
        bool redirected = false;
        const bool ok = IdAssetTest::end_session(redirected);
        if (!redirected)
        {
            Skip(check_name, kRedirectUnavailable);
        }
        else
        {
            Check(ok, check_name, "收尾：静默 shutdown() 应完成关闭（无残留外部租约）");
        }
        return ok;
    }

    bool ensure_directory(const std::string& path) noexcept
    {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        error.clear();
        return std::filesystem::is_directory(path, error);
    }

    bool write_binary_file(const std::string& path, const void* data, std::size_t size) noexcept
    {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream.is_open())
        {
            return false;
        }
        if (size != 0)
        {
            stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        }
        stream.close();
        return !stream.fail();
    }

    bool write_text_file(const std::string& path, const std::string& text) noexcept
    {
        return write_binary_file(path, text.data(), text.size());
    }

    std::span<const std::byte> as_bytes(const void* data, std::size_t size) noexcept
    {
        if (size == 0)
        {
            return std::span<const std::byte>();
        }
        return std::span<const std::byte>(static_cast<const std::byte*>(data), size);
    }

    template <typename T>
    void CheckErrorOf(const ID::Asset::Result<T>& result, AssetError expected,
                      const char* name, const char* detail) noexcept
    {
        Check(!result && result.error() == expected, name,
              std::string(detail) + "；期望 " + ID::Asset::asset_error_name(expected) + "，实际 "
                  + ID::Asset::asset_error_name(result.error()));
    }

    // ---- 字节序与校验辅助（测试侧独立实现，不复用被测库） ----

    void append_bytes(std::string& out, std::initializer_list<int> values)
    {
        for (const int value : values)
        {
            out.push_back(static_cast<char>(static_cast<unsigned int>(value) & 0xFFu));
        }
    }

    void append_u16_le(std::string& out, std::uint16_t value)
    {
        append_bytes(out, { value & 0xFF, (value >> 8) & 0xFF });
    }

    void append_u32_le(std::string& out, std::uint32_t value)
    {
        append_bytes(out, { static_cast<int>(value & 0xFFu), static_cast<int>((value >> 8) & 0xFFu),
                            static_cast<int>((value >> 16) & 0xFFu), static_cast<int>((value >> 24) & 0xFFu) });
    }

    void append_u32_be(std::string& out, std::uint32_t value)
    {
        append_bytes(out, { static_cast<int>((value >> 24) & 0xFFu), static_cast<int>((value >> 16) & 0xFFu),
                            static_cast<int>((value >> 8) & 0xFFu), static_cast<int>(value & 0xFFu) });
    }

    void append_f32_le(std::string& out, float value)
    {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        append_u32_le(out, bits);
    }

    void append_text(std::string& out, const char* text)
    {
        out.append(text);
    }

    std::uint16_t read_u16_le(const std::byte* data) noexcept
    {
        return static_cast<std::uint16_t>(static_cast<unsigned>(data[0])
            | (static_cast<unsigned>(data[1]) << 8));
    }

    std::uint32_t read_u32_le(const std::byte* data) noexcept
    {
        return static_cast<std::uint32_t>(static_cast<unsigned>(data[0]))
            | (static_cast<std::uint32_t>(static_cast<unsigned>(data[1])) << 8)
            | (static_cast<std::uint32_t>(static_cast<unsigned>(data[2])) << 16)
            | (static_cast<std::uint32_t>(static_cast<unsigned>(data[3])) << 24);
    }

    std::uint64_t read_u64_le(const std::byte* data) noexcept
    {
        return static_cast<std::uint64_t>(read_u32_le(data))
            | (static_cast<std::uint64_t>(read_u32_le(data + 4)) << 32);
    }

    std::uint32_t crc32_ieee(const void* data, std::size_t size) noexcept
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        std::uint32_t crc = 0xFFFFFFFFu;
        for (std::size_t index = 0; index < size; ++index)
        {
            crc ^= bytes[index];
            for (int bit = 0; bit < 8; ++bit)
            {
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
            }
        }
        return crc ^ 0xFFFFFFFFu;
    }

    std::uint32_t adler32(const void* data, std::size_t size) noexcept
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        std::uint32_t low = 1;
        std::uint32_t high = 0;
        for (std::size_t index = 0; index < size; ++index)
        {
            low = (low + bytes[index]) % 65521u;
            high = (high + low) % 65521u;
        }
        return (high << 16) | low;
    }

    float float_from_bits(std::uint32_t bits) noexcept
    {
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    // IEEE 754 binary16 → binary32（测试侧独立换算，用于核对 HDR 的 Rgba16f 像素）
    float half_to_float(std::uint16_t bits) noexcept
    {
        const std::uint32_t sign = static_cast<std::uint32_t>(bits >> 15) << 31;
        const std::uint32_t exponent = (bits >> 10) & 0x1Fu;
        const std::uint32_t mantissa = bits & 0x3FFu;
        std::uint32_t result = 0;
        if (exponent == 0)
        {
            if (mantissa == 0)
            {
                result = sign;
            }
            else
            {
                std::uint32_t normalized = mantissa;
                std::uint32_t shift = 0;
                while ((normalized & 0x400u) == 0 && shift < 24)
                {
                    normalized <<= 1;
                    ++shift;
                }
                result = sign | ((113u - shift) << 23) | ((normalized & 0x3FFu) << 13);
            }
        }
        else if (exponent == 0x1Fu)
        {
            result = sign | 0x7F800000u | (mantissa << 13);
        }
        else
        {
            result = sign | ((exponent + 112u) << 23) | (mantissa << 13);
        }
        return float_from_bits(result);
    }

    bool near_enough(float actual, float expected, float epsilon) noexcept
    {
        const float difference = actual - expected;
        return difference >= -epsilon && difference <= epsilon;
    }

    bool floats_equal(std::span<const float> actual, std::initializer_list<float> expected, float epsilon) noexcept
    {
        if (actual.size() != expected.size())
        {
            return false;
        }
        std::size_t index = 0;
        for (const float value : expected)
        {
            if (!near_enough(actual[index], value, epsilon))
            {
                return false;
            }
            ++index;
        }
        return true;
    }

    bool bytes_equal(std::span<const std::byte> actual, std::initializer_list<int> expected) noexcept
    {
        if (actual.size() != expected.size())
        {
            return false;
        }
        std::size_t index = 0;
        for (const int value : expected)
        {
            if (std::to_integer<unsigned>(actual[index]) != (static_cast<unsigned int>(value) & 0xFFu))
            {
                return false;
            }
            ++index;
        }
        return true;
    }

    struct SavedBytes
    {
        bool            ok      = false;
        AssetError      error   = AssetError::None;
        std::string     bytes{};
    };

    bool save_to_memory_checked(AssetManager& assets, AssetHandle handle, const SaveOptions& options,
                                SavedBytes& out) noexcept
    {
        out = SavedBytes{};
        const auto size = assets.save_size(handle, options);
        if (!size)
        {
            out.error = size.error();
            return false;
        }
        std::vector<std::byte> buffer(size.value());
        const auto written = assets.save_to_memory(handle,
            std::span<std::byte>(buffer.data(), buffer.size()), options);
        if (!written)
        {
            out.error = written.error();
            return false;
        }
        out.bytes.assign(reinterpret_cast<const char*>(buffer.data()), buffer.size());
        out.ok = true;
        return true;
    }

    // ---- 运行时生成的测试样本 ----

    void append_png_chunk(std::string& out, const char* type, const std::string& payload)
    {
        append_u32_be(out, static_cast<std::uint32_t>(payload.size()));
        const std::size_t type_offset = out.size();
        out.append(type, 4);
        out.append(payload);
        const std::uint32_t crc = crc32_ieee(out.data() + type_offset, 4 + payload.size());
        append_u32_be(out, crc);
    }

    // 2x2 RGBA8 PNG：像素按行主序为 (255,0,0,255) (0,255,0,255) / (0,0,255,255) (10,20,30,40)；deflate 用存储块
    std::string build_png_rgba2x2()
    {
        std::string out;
        append_bytes(out, { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A });

        std::string ihdr;
        append_u32_be(ihdr, 2);
        append_u32_be(ihdr, 2);
        append_bytes(ihdr, { 8, 6, 0, 0, 0 });
        append_png_chunk(out, "IHDR", ihdr);

        std::string raw;
        append_bytes(raw, { 0x00, 255, 0, 0, 255, 0, 255, 0, 255 });
        append_bytes(raw, { 0x00, 0, 0, 255, 255, 10, 20, 30, 40 });

        std::string zlib;
        append_bytes(zlib, { 0x78, 0x01, 0x01 });
        append_u16_le(zlib, static_cast<std::uint16_t>(raw.size()));
        append_u16_le(zlib, static_cast<std::uint16_t>(~static_cast<std::uint16_t>(raw.size())));
        zlib.append(raw);
        append_u32_be(zlib, adler32(raw.data(), raw.size()));
        append_png_chunk(out, "IDAT", zlib);

        append_png_chunk(out, "IEND", std::string());
        return out;
    }

    // 8x8 灰度基线 JPEG：全零系数块（DC 差分为 0、AC 为 EOB），自定义但合法的单符号 Huffman 表；
    // 解码结果应为 RGBA (128,128,128,255)
    std::string build_jpeg_gray8x8()
    {
        std::string out;
        append_bytes(out, { 0xFF, 0xD8 });

        // DQT：8 位精度、表 0、64 个量化值全部为 1
        append_bytes(out, { 0xFF, 0xDB, 0x00, 0x43, 0x00 });
        for (int index = 0; index < 64; ++index)
        {
            append_bytes(out, { 0x01 });
        }

        // SOF0：8 位、8x8、1 个分量（id=1、采样 1x1、量化表 0）
        append_bytes(out, { 0xFF, 0xC0, 0x00, 0x0B, 0x08, 0x00, 0x08, 0x00, 0x08, 0x01, 0x01, 0x11, 0x00 });

        // DHT：DC 表 0 与 AC 表 0 各只有 1 位码长的符号 0x00（DC 类别 0 / AC EOB）
        append_bytes(out, { 0xFF, 0xC4, 0x00, 0x26 });
        append_bytes(out, { 0x00, 0x01 });
        for (int index = 0; index < 15; ++index)
        {
            append_bytes(out, { 0x00 });
        }
        append_bytes(out, { 0x00 });
        append_bytes(out, { 0x10, 0x01 });
        for (int index = 0; index < 15; ++index)
        {
            append_bytes(out, { 0x00 });
        }
        append_bytes(out, { 0x00 });

        // SOS：1 个分量、使用 DC/AC 表 0、光谱选择 0..63、逐次逼近 0
        append_bytes(out, { 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00 });

        // 熵编码数据：一个块的两个码字（DC 0 / EOB）共 2 位 "00"，其余补 1 得 0x3F
        append_bytes(out, { 0x3F });

        append_bytes(out, { 0xFF, 0xD9 });
        return out;
    }

    // 2x2 24 位 BMP（BI_RGB、自底向上、行按 4 字节对齐）：可见像素与 PNG 样本一致，alpha 恒为 255
    std::string build_bmp_24()
    {
        std::string out;
        append_bytes(out, { 'B', 'M' });
        append_u32_le(out, 70u);
        append_u32_le(out, 0u);
        append_u32_le(out, 54u);
        append_u32_le(out, 40u);
        append_u32_le(out, 2u);
        append_u32_le(out, 2u);
        append_u16_le(out, 1u);
        append_u16_le(out, 24u);
        append_u32_le(out, 0u);
        append_u32_le(out, 16u);
        append_u32_le(out, 0u);
        append_u32_le(out, 0u);
        append_u32_le(out, 0u);
        append_u32_le(out, 0u);
        // 文件内第一行是底行：蓝 (0,0,255)、灰蓝 (10,20,30)
        append_bytes(out, { 255, 0, 0, 30, 20, 10, 0, 0 });
        // 第二行是顶行：红、绿
        append_bytes(out, { 0, 0, 255, 0, 255, 0, 0, 0 });
        return out;
    }

    // 2x2 24 位未压缩 TGA（类型 2、原点左上）：像素与 PNG 样本一致，alpha 恒为 255
    std::string build_tga_24()
    {
        std::string out;
        append_bytes(out, { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0 });
        append_u16_le(out, 2u);
        append_u16_le(out, 2u);
        append_bytes(out, { 24, 0x20 });
        append_bytes(out, { 0, 0, 255, 0, 255, 0 });
        append_bytes(out, { 255, 0, 0, 30, 20, 10 });
        return out;
    }

    // 2x2 Radiance HDR：平面 RGBE，四个像素分别为纯红/纯绿/纯蓝/全零（指数 0）
    std::string build_hdr_2x2()
    {
        std::string out;
        append_text(out, "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 2\n");
        append_bytes(out, { 128, 0, 0, 129, 0, 128, 0, 129 });
        append_bytes(out, { 0, 0, 128, 129, 0, 0, 0, 0 });
        return out;
    }

    void append_riff_chunk(std::string& body, const char* id, const std::string& payload)
    {
        body.append(id, 4);
        append_u32_le(body, static_cast<std::uint32_t>(payload.size()));
        body.append(payload);
        if ((payload.size() & 1u) != 0)
        {
            append_bytes(body, { 0x00 });
        }
    }

    void append_riff_pcm_format(std::string& body, std::uint32_t format_tag, std::uint16_t channels,
                                std::uint32_t sample_rate, std::uint16_t block_align, std::uint16_t bits,
                                bool extended_header)
    {
        std::string format;
        append_u16_le(format, static_cast<std::uint16_t>(format_tag));
        append_u16_le(format, channels);
        append_u32_le(format, sample_rate);
        append_u32_le(format, sample_rate * static_cast<std::uint32_t>(block_align));
        append_u16_le(format, block_align);
        append_u16_le(format, bits);
        if (extended_header)
        {
            append_u16_le(format, 0u);
        }
        append_riff_chunk(body, "fmt ", format);
    }

    std::string wrap_riff(std::string& body)
    {
        std::string out;
        append_text(out, "RIFF");
        append_u32_le(out, static_cast<std::uint32_t>(4u + body.size()));
        append_text(out, "WAVE");
        out.append(body);
        return out;
    }

    // 非固定 44 字节头的 8 位单声道 WAV：18 字节 fmt 块（含 cbSize）、LIST 块插在 data 之前、奇数 data 长度补 1 字节
    std::string build_wav_pcm8_chunked()
    {
        std::string body;
        append_riff_pcm_format(body, 1u, 1u, 8000u, 1u, 8u, true);
        append_riff_chunk(body, "LIST", "INFO");
        std::string data;
        append_bytes(data, { 0x00, 0x80, 0xFF });
        append_riff_chunk(body, "data", data);
        return wrap_riff(body);
    }

    // 16 位立体声 PCM WAV：一个帧（-32768、+16384）
    std::string build_wav_pcm16_stereo()
    {
        std::string body;
        append_riff_pcm_format(body, 1u, 2u, 44100u, 4u, 16u, false);
        std::string data;
        append_bytes(data, { 0x00, 0x80, 0x00, 0x40 });
        append_riff_chunk(body, "data", data);
        return wrap_riff(body);
    }

    struct StlTriangleSample
    {
        float   normal[3]       = { 0.0f, 0.0f, 0.0f };
        float   vertices[3][3]  = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };
    };

    void append_stl_triangle(std::string& out, const StlTriangleSample& triangle)
    {
        for (const float value : triangle.normal)
        {
            append_f32_le(out, value);
        }
        for (const auto& vertex : triangle.vertices)
        {
            for (const float value : vertex)
            {
                append_f32_le(out, value);
            }
        }
        append_u16_le(out, 0u);
    }

    // 二进制 STL：80 字节头为 header_text 加零填充；declared_count 与 trailing_bytes 可分别构造长度不符反例
    std::string build_stl_binary(const char* header_text, std::uint32_t declared_count,
                                 const StlTriangleSample& triangle, std::size_t trailing_bytes)
    {
        std::string out;
        append_text(out, header_text);
        while (out.size() < 80)
        {
            out.push_back('\0');
        }
        append_u32_le(out, declared_count);
        append_stl_triangle(out, triangle);
        for (std::size_t index = 0; index < trailing_bytes; ++index)
        {
            append_bytes(out, { 0x00 });
        }
        return out;
    }

    // ---- OBJ / MTL 夹具文本 ----

    std::string obj_mesh_text()
    {
        return
            "mtllib mat.mtl\n"
            "o body\n"
            "v 0 0 0\n"
            "v 1 0 0\n"
            "v 0 1 0\n"
            "v 1 1 0\n"
            "vt 0 0\n"
            "vt 1 0\n"
            "vt 0 1\n"
            "vt 1 1\n"
            "vn 0 0 1\n"
            "usemtl red\n"
            "f 1/1/1 2/2/1 3/3/1\n"
            "f 2/2/1 4/4/1 3/3/1\n";
    }

    std::string mtl_single_text()
    {
        return
            "newmtl red\n"
            "Ka 0.1 0.2 0.3\n"
            "Kd 0.5 0.25 0.125\n"
            "Ks 0.9 0.8 0.7\n"
            "Ke 0.05 0.1 0.15\n"
            "Ns 32.5\n"
            "d 0.5\n"
            "illum 4\n"
            "map_Kd textures/diffuse.png\n"
            "bump -bm 2.5 -o 0.1 0.2 -clamp on textures/n.png\n";
    }

    std::string obj_multi_object_text()
    {
        return
            "o left\n"
            "v 0 0 0\n"
            "v 1 0 0\n"
            "v 0 1 0\n"
            "f 1 2 3\n"
            "o right\n"
            "v 2 0 0\n"
            "v 3 0 0\n"
            "v 2 1 0\n"
            "f 4 5 6\n";
    }

    std::string stl_ascii_text()
    {
        return
            "solid bench\n"
            "  facet normal 0 0 1\n"
            "    outer loop\n"
            "      vertex 0 0 0\n"
            "      vertex 1 0 0\n"
            "      vertex 0 1 0\n"
            "    endloop\n"
            "  endfacet\n"
            "endsolid bench\n";
    }

    ID::Asset::ProbeResult ambiguity_probe(void* user, ID::Asset::ByteView prefix) noexcept
    {
        (void)user;
        if (prefix.data == nullptr || prefix.size < 4)
        {
            return ID::Asset::ProbeResult::NoMatch;
        }
        const bool match = prefix.data[0] == std::byte{ 'A' } && prefix.data[1] == std::byte{ 'M' }
            && prefix.data[2] == std::byte{ 'B' } && prefix.data[3] == std::byte{ 'G' };
        return match ? ID::Asset::ProbeResult::Match : ID::Asset::ProbeResult::NoMatch;
    }

    AssetError ambiguity_parse(void* user, const ID::Asset::ImportContext& context,
                               ID::Asset::AssetBuilder& builder) noexcept
    {
        (void)user;
        (void)context;
        (void)builder;
        return AssetError::InvalidData;     // 仅用于谓词歧义取证：两个 probe 都匹配时不应选中任何 codec 解析
    }

    // ---- 用例：OBJ / MTL / Mesh / Model / Material ----

    void CaseObjAndMtl() noexcept
    {
        const std::string root = TempPath("idasset/formats/obj");
        const bool dirs_ok = ensure_directory(root + "/models");
        const bool fixtures_ok =
            write_text_file(root + "/models/mesh.obj", obj_mesh_text())
            && write_text_file(root + "/models/mat.mtl", mtl_single_text())
            && write_text_file(root + "/models/multi.mtl", "newmtl red\nKd 1 0 0\nnewmtl blue\nKd 0 0 1\n")
            && write_text_file(root + "/models/empty.mtl", "# 没有材质定义\n")
            && write_text_file(root + "/models/bad.mtl", "newmtl x\nunknown_statement 1 2 3\n")
            && write_text_file(root + "/missing_mtllib.obj",
                   "mtllib nope.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
            && write_text_file(root + "/missing_usemtl.obj",
                   "v 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl ghost\nf 1 2 3\n")
            && write_text_file(root + "/bad_index.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 9\n")
            && write_text_file(root + "/nan_vertex.obj", "v nan 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
            && write_text_file(root + "/partial_uv.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nf 1/1 2 3\n")
            && write_text_file(root + "/no_uv.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n")
            && write_text_file(root + "/noext_obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
            && write_text_file(root + "/long_comment.obj",
                   "#" + std::string(600, 'c') + "\n"
                   "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
            && write_text_file(root + "/vp_first.obj",
                   "vp 0 0 0\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
            && write_text_file(root + "/broken_statement.obj", "NOTANOBJ 1 2 3\n");
        Check(dirs_ok && fixtures_ok, "idasset.formats.obj.fixtures_written",
              "前置：写入 OBJ/MTL 夹具到临时目录（含外链 mtllib 与反例文件）");

        if (!begin_or_skip("idasset.formats.obj.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.obj.mount_ok", "挂载 OBJ/MTL 夹具根成功");

        // Mesh：独立索引、材质槽、子网格、包围盒与属性流
        auto loaded_mesh = assets.load<Mesh>("models/mesh.obj");
        Check(static_cast<bool>(loaded_mesh), "idasset.formats.obj.mesh.load_ok",
              "load<Mesh>(\"models/mesh.obj\") 经 mtllib 外链与 usemtl 成功");
        if (loaded_mesh)
        {
            AssetLease<Mesh> lease = std::move(loaded_mesh).value();
            const ID::Asset::MeshView& view = lease.view();
            Check(ID::Asset::mesh_vertex_count(view) == 4 && ID::Asset::mesh_index_count(view) == 6,
                  "idasset.formats.obj.mesh.counts",
                  "按完整属性组合重建顶点：4 顶点、6 索引（两三角共享 v2/v3）");
            Check(floats_equal(view.positions,
                      { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f }, 0.0f),
                  "idasset.formats.obj.mesh.positions", "positions 为按首次使用顺序的 4 个 f32x3 顶点");
            Check(floats_equal(view.texcoords, { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f }, 0.0f),
                  "idasset.formats.obj.mesh.texcoords", "texcoords 为 4 个 f32x2 顶点 UV");
            Check(floats_equal(view.normals,
                      { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f }, 0.0f),
                  "idasset.formats.obj.mesh.normals", "normals 为 4 个 f32x3 顶点法线");
            Check(view.tangents.empty() && view.colors.empty(), "idasset.formats.obj.mesh.no_tangent_color",
                  "源文件无切线/顶点色：对应属性流为空（整体缺失）");
            Check(view.indices16.size() == 6 && view.indices32.empty() && view.indices16[0] == 0
                      && view.indices16[1] == 1 && view.indices16[2] == 2 && view.indices16[3] == 1
                      && view.indices16[4] == 3 && view.indices16[5] == 2,
                  "idasset.formats.obj.mesh.indices", "索引按 u16 编码且值为 [0,1,2, 1,3,2]");
            Check(view.bounds.min[0] == 0.0f && view.bounds.min[1] == 0.0f && view.bounds.min[2] == 0.0f
                      && view.bounds.max[0] == 1.0f && view.bounds.max[1] == 1.0f && view.bounds.max[2] == 0.0f,
                  "idasset.formats.obj.mesh.bounds", "AABB 为 (0,0,0)..(1,1,0)");
            Check(view.submeshes.size() == 1 && view.submeshes[0].first_index == 0
                      && view.submeshes[0].index_count == 6 && view.submeshes[0].material_slot == 0,
                  "idasset.formats.obj.mesh.submesh", "同对象同材质的两三角归并为一个子网格并绑定材质槽 0");
            Check(view.material_slots.size() == 1 && view.material_slots[0].name_length == 3
                      && view.material_name_pool.substr(view.material_slots[0].name_offset, 3) == "red",
                  "idasset.formats.obj.mesh.material_slot_name", "材质槽名为 usemtl 的 \"red\"");
            const AssetHandle handle = lease.handle();
            lease.reset();
            Check(static_cast<bool>(assets.unload(handle)), "idasset.formats.obj.mesh.unload", "卸载 Mesh 槽位成功");
        }
        else
        {
            Check(false, "idasset.formats.obj.mesh.error", ID::Asset::asset_error_name(loaded_mesh.error()));
        }

        // Mesh：缺 UV 与缺法线的混合属性流
        auto loaded_nouv = assets.load<Mesh>("no_uv.obj");
        Check(static_cast<bool>(loaded_nouv), "idasset.formats.obj.nouv.load_ok",
              "只带法线不带 UV 的 OBJ 成功加载");
        if (loaded_nouv)
        {
            AssetLease<Mesh> lease = std::move(loaded_nouv).value();
            Check(lease.view().texcoords.empty() && lease.view().normals.size() == 9,
                  "idasset.formats.obj.nouv.streams", "全部角点缺 UV：texcoords 为空；法线流保留 3 个 f32x3");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // 无后缀代表性 OBJ：文件与内存来源都经有界 probe 自动选路（不依赖扩展名）
        {
            auto loaded_noext = assets.load<Mesh>("noext_obj");
            bool noext_ok = false;
            if (loaded_noext)
            {
                AssetLease<Mesh> lease = std::move(loaded_noext).value();
                const ID::Asset::MeshView& view = lease.view();
                noext_ok = ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3
                    && floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f);
                const AssetHandle handle = lease.handle();
                lease.reset();
                (void)assets.unload(handle);
            }
            Check(noext_ok, "idasset.formats.obj.no_extension_file_probe_ok",
                  "无扩展名文件（noext_obj）经有界 probe 识别为 OBJ 并读出 3 顶点/3 索引实值");
            const std::string memory_obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
            auto memory_noext = assets.load_memory<Mesh>(as_bytes(memory_obj.data(), memory_obj.size()));
            bool memory_ok = false;
            if (memory_noext)
            {
                const ID::Asset::MeshView& view = memory_noext.value().view();
                memory_ok = ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3
                    && floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f);
                memory_noext.value().reset();
            }
            Check(memory_ok, "idasset.formats.obj.memory_probe_ok",
                  "内存来源无格式键的代表性 OBJ 经有界 probe 自动加载并读出 3 顶点/3 索引实值");
        }

        // 带后缀的合法 OBJ：长注释跨 512 字节前缀、首行 vp 等合法语句都必须交解析器并成功加载
        {
            auto loaded_long_comment = assets.load<Mesh>("long_comment.obj");
            bool long_comment_ok = false;
            if (loaded_long_comment)
            {
                const ID::Asset::MeshView& view = loaded_long_comment.value().view();
                long_comment_ok = ID::Asset::mesh_vertex_count(view) == 3
                    && ID::Asset::mesh_index_count(view) == 3
                    && floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f);
                const AssetHandle handle = loaded_long_comment.value().handle();
                loaded_long_comment.value().reset();
                (void)assets.unload(handle);
            }
            Check(long_comment_ok, "idasset.formats.obj.extension_long_comment_load_ok",
                  "有 .obj 后缀且首行注释跨 512 字节前缀的合法 OBJ 交解析器并读出 3 顶点/3 索引");

            auto loaded_vp_first = assets.load<Mesh>("vp_first.obj");
            bool vp_first_ok = false;
            if (loaded_vp_first)
            {
                const ID::Asset::MeshView& view = loaded_vp_first.value().view();
                vp_first_ok = ID::Asset::mesh_vertex_count(view) == 3
                    && ID::Asset::mesh_index_count(view) == 3
                    && floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f);
                const AssetHandle handle = loaded_vp_first.value().handle();
                loaded_vp_first.value().reset();
                (void)assets.unload(handle);
            }
            Check(vp_first_ok, "idasset.formats.obj.extension_first_statement_vp_load_ok",
                  "有 .obj 后缀且首个非注释语句为 vp 的合法 OBJ 交解析器并读出 3 顶点/3 索引");

            CheckErrorOf(assets.load<Mesh>("broken_statement.obj"), AssetError::InvalidData,
                         "idasset.formats.obj.extension_correct_corrupt_parser_error",
                         "扩展名 .obj 正确但内容含未知语句 → 交解析器报 InvalidData（不是 UnknownFormat）");
        }

        // Mesh 反例
        CheckErrorOf(assets.load<Mesh>("bad_index.obj"), AssetError::InvalidData,
                     "idasset.formats.obj.mesh.index_out_of_range", "面索引 9 超出 3 个顶点 → InvalidData");
        CheckErrorOf(assets.load<Mesh>("nan_vertex.obj"), AssetError::InvalidData,
                     "idasset.formats.obj.mesh.non_finite_vertex", "顶点坐标 nan → InvalidData（非有限值拒绝）");
        CheckErrorOf(assets.load<Mesh>("partial_uv.obj"), AssetError::UnsupportedOperation,
                     "idasset.formats.obj.mesh.partial_uv", "同一网格部分角点有 UV → UnsupportedOperation");
        CheckErrorOf(assets.load<Mesh>("missing_mtllib.obj"), AssetError::MissingDependency,
                     "idasset.formats.obj.mesh.missing_mtllib", "mtllib 外链缺失 → MissingDependency");
        CheckErrorOf(assets.load<Mesh>("missing_usemtl.obj"), AssetError::MissingDependency,
                     "idasset.formats.obj.mesh.missing_usemtl", "usemtl 无定义材质 → MissingDependency");

        // Material：MTL 单材质实值
        auto loaded_material = assets.load<Material>("models/mat.mtl");
        Check(static_cast<bool>(loaded_material), "idasset.formats.mtl.load_ok",
              "load<Material>(\"models/mat.mtl\") 单材质成功");
        if (loaded_material)
        {
            AssetLease<Material> lease = std::move(loaded_material).value();
            const ID::Asset::MaterialView& view = lease.view();
            Check(view.name == "red", "idasset.formats.mtl.name", "材质名为 newmtl 的 \"red\"");
            Check(near_enough(view.base_color[0], 0.5f, 0.0f) && near_enough(view.base_color[1], 0.25f, 0.0f)
                      && near_enough(view.base_color[2], 0.125f, 0.0f)
                      && near_enough(view.base_color[3], 0.5f, 0.0f),
                  "idasset.formats.mtl.base_color", "Kd 写入 RGB 且基色 alpha 等于 d = 0.5");
            Check(near_enough(view.emissive[0], 0.05f, 1e-6f) && near_enough(view.emissive[1], 0.1f, 1e-6f)
                      && near_enough(view.emissive[2], 0.15f, 1e-6f),
                  "idasset.formats.mtl.emissive", "Ke 写入 emissive");
            Check(near_enough(view.ambient[1], 0.2f, 1e-6f) && near_enough(view.specular[2], 0.7f, 1e-6f)
                      && near_enough(view.shininess, 32.5f, 0.0f),
                  "idasset.formats.mtl.ambient_specular_shininess", "Ka / Ks / Ns 写入对应字段");
            Check(view.illum == 4u && view.opacity == 0.5f
                      && view.alpha_mode == ID::Asset::MaterialAlphaMode::Blend
                      && !view.double_sided && view.metallic == 0.0f && view.roughness == 1.0f,
                  "idasset.formats.mtl.opacity_and_defaults",
                  "d=0.5 → opacity 0.5 / Blend；MTL 无对应字段的 metallic/roughness/double_sided 取固定默认");
            Check(view.textures.size() == 2, "idasset.formats.mtl.texture_count", "两条贴图引用（map_Kd 与 bump）");
            if (view.textures.size() == 2)
            {
                const ID::Asset::MaterialTextureRef& diffuse = view.textures[0];
                Check(diffuse.slot == ID::Asset::MaterialTextureSlot::Diffuse
                          && view.string_pool.substr(diffuse.path_offset, diffuse.path_length)
                                 == "models/textures/diffuse.png",
                      "idasset.formats.mtl.diffuse_path",
                      "map_Kd 相对 MTL 所在目录规范为 models/textures/diffuse.png，槽位 Diffuse");
                const ID::Asset::MaterialTextureRef& normal = view.textures[1];
                Check(normal.slot == ID::Asset::MaterialTextureSlot::Normal
                          && view.string_pool.substr(normal.path_offset, normal.path_length)
                                 == "models/textures/n.png"
                          && near_enough(normal.bump_multiplier, 2.5f, 0.0f)
                          && near_enough(normal.offset[0], 0.1f, 1e-6f)
                          && near_enough(normal.offset[1], 0.2f, 1e-6f)
                          && near_enough(normal.offset[2], 0.0f, 0.0f)
                          && normal.is_clamped && near_enough(normal.scale[2], 1.0f, 0.0f),
                      "idasset.formats.mtl.bump_options",
                      "bump 的 -bm / -o / -clamp on 写入视图，未给出的 scale 保持默认 (1,1,1)");
            }
            const AssetHandle handle = lease.handle();
            lease.reset();
            Check(static_cast<bool>(assets.unload(handle)), "idasset.formats.mtl.unload", "卸载 Material 槽位成功");
        }
        else
        {
            Check(false, "idasset.formats.mtl.error", ID::Asset::asset_error_name(loaded_material.error()));
        }

        // Material 反例：多材质需 variant、未知 variant、空 MTL、未知语句
        CheckErrorOf(assets.load<Material>("models/multi.mtl"), AssetError::InvalidData,
                     "idasset.formats.mtl.multi_requires_variant",
                     "多材质 MTL 未指定 variant → InvalidData（不默认取第一个材质）");
        auto loaded_blue = assets.load<Material>("models/multi.mtl", SelectOptions{ .variant = "blue" });
        Check(static_cast<bool>(loaded_blue) && loaded_blue.value().view().name == "blue"
                  && near_enough(loaded_blue.value().view().base_color[2], 1.0f, 0.0f),
              "idasset.formats.mtl.variant_selects_material",
              "SelectOptions::variant=\"blue\" 选中第二个材质且 Kd 为 (0,0,1)");
        if (loaded_blue)
        {
            loaded_blue.value().reset();
        }
        CheckErrorOf(assets.load<Material>("models/multi.mtl", SelectOptions{ .variant = "green" }),
                     AssetError::InvalidData,
                     "idasset.formats.mtl.variant_missing", "variant 未匹配任何材质名 → InvalidData");
        CheckErrorOf(assets.load<Material>("models/empty.mtl"), AssetError::InvalidData,
                     "idasset.formats.mtl.empty", "没有 newmtl 的 MTL → InvalidData");
        CheckErrorOf(assets.load<Material>("models/bad.mtl"), AssetError::InvalidData,
                     "idasset.formats.mtl.unknown_statement", "未知 MTL 语句 → InvalidData");

        end_session_checked("idasset.formats.obj.session_end");
    }

    void CaseModelAndMultiObject() noexcept
    {
        const std::string root = TempPath("idasset/formats/model");
        const bool dirs_ok = ensure_directory(root + "/models");
        const bool fixtures_ok =
            write_text_file(root + "/multi.obj", obj_multi_object_text())
            && write_text_file(root + "/dup_object.obj",
                   "o same\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"
                   "o same\nv 2 0 0\nv 3 0 0\nv 2 1 0\nf 4 5 6\n")
            && write_text_file(root + "/models/mesh.obj", obj_mesh_text())
            && write_text_file(root + "/models/mat.mtl", mtl_single_text());
        Check(dirs_ok && fixtures_ok, "idasset.formats.model.fixtures_written", "前置：写入多对象 OBJ 夹具");

        if (!begin_or_skip("idasset.formats.model.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.model.mount_ok", "挂载多对象夹具根成功");

        // load<Mesh> 多对象默认拒绝，merge 策略合并并保留对象边界为子网格
        CheckErrorOf(assets.load<Mesh>("multi.obj"), AssetError::InvalidData,
                     "idasset.formats.mesh.multi_object_rejected",
                     "默认 RequireSingle：多对象 OBJ 的 load<Mesh> → InvalidData（不静默丢弃对象）");
        auto merged = assets.load<Mesh>("multi.obj", SelectOptions{ .format_key = "obj-merge.v1" });
        Check(static_cast<bool>(merged), "idasset.formats.mesh.merge_load_ok",
              "显式 obj-merge.v1 合并全部有面对象");
        if (merged)
        {
            AssetLease<Mesh> lease = std::move(merged).value();
            const ID::Asset::MeshView& view = lease.view();
            Check(ID::Asset::mesh_vertex_count(view) == 6 && ID::Asset::mesh_index_count(view) == 6,
                  "idasset.formats.mesh.merge_counts", "合并结果 6 顶点、6 索引");
            Check(view.submeshes.size() == 2 && view.submeshes[0].index_count == 3
                      && view.submeshes[1].index_count == 3
                      && view.submeshes[0].material_slot == ID::Asset::kMeshNoMaterialSlot
                      && view.submeshes[1].first_index == 3,
                  "idasset.formats.mesh.merge_submeshes",
                  "对象边界处开启新子网格，两个子网格各 3 索引且无材质槽");
            Check(view.bounds.min[0] == 0.0f && view.bounds.max[0] == 3.0f && view.bounds.max[1] == 1.0f,
                  "idasset.formats.mesh.merge_bounds", "合并后 AABB 覆盖两个对象 (0,0,0)..(3,1,0)");
            Check(view.material_slots.empty(), "idasset.formats.mesh.merge_no_material", "无 usemtl 时材质槽表为空");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // load<Model> 保留全部对象为节点
        auto loaded_model = assets.load<Model>("multi.obj");
        Check(static_cast<bool>(loaded_model), "idasset.formats.model.multi_load_ok",
              "load<Model>(\"multi.obj\") 成功（不丢弃任何有面对象）");
        if (loaded_model)
        {
            AssetLease<Model> lease = std::move(loaded_model).value();
            const ID::Asset::ModelView& view = lease.view();
            Check(view.nodes.size() == 2, "idasset.formats.model.node_count", "两个有面对象对应两个节点");
            if (view.nodes.size() == 2)
            {
                const ID::Asset::ModelNode& first = view.nodes[0];
                const ID::Asset::ModelNode& second = view.nodes[1];
                Check(first.parent == ID::Asset::kModelRootParent && second.parent == ID::Asset::kModelRootParent,
                      "idasset.formats.model.parents", "OBJ 节点父索引均为根哨兵 kModelRootParent");
                Check(view.string_pool.substr(first.name_offset, first.name_length) == "left"
                          && view.string_pool.substr(second.name_offset, second.name_length) == "right",
                      "idasset.formats.model.node_names", "节点名为 o 语句的对象键 left / right");
                Check(view.string_pool.substr(first.mesh_key_offset, first.mesh_key_length) == "left"
                          && view.string_pool.substr(second.mesh_key_offset, second.mesh_key_length) == "right",
                      "idasset.formats.model.mesh_keys", "网格子项键与节点名同为对象键，供模型装配层映射 Mesh");
                Check(first.local_matrix[0] == 1.0f && first.local_matrix[5] == 1.0f
                          && first.local_matrix[10] == 1.0f && first.local_matrix[15] == 1.0f
                          && first.local_matrix[1] == 0.0f && first.local_matrix[4] == 0.0f,
                      "idasset.formats.model.identity_matrix", "OBJ 无节点变换：局部矩阵为单位矩阵");
                Check(first.material_binding_count == 0 && second.material_binding_count == 0,
                      "idasset.formats.model.no_material_bindings", "无 usemtl 的节点没有材质绑定");
            }
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        auto material_model = assets.load<Model>("models/mesh.obj");
        Check(static_cast<bool>(material_model), "idasset.formats.model.single_load_ok",
              "单对象带材质的 OBJ 作为 Model 加载成功");
        if (material_model)
        {
            AssetLease<Model> lease = std::move(material_model).value();
            const ID::Asset::ModelView& view = lease.view();
            bool bindings_ok = view.nodes.size() == 1 && view.material_bindings.size() == 1;
            if (bindings_ok)
            {
                const ID::Asset::ModelNode& node = view.nodes[0];
                const ID::Asset::ModelMaterialBinding& binding = view.material_bindings[0];
                bindings_ok = view.string_pool.substr(node.name_offset, node.name_length) == "body"
                    && node.material_binding_first == 0 && node.material_binding_count == 1
                    && view.string_pool.substr(binding.name_offset, binding.name_length) == "red";
            }
            Check(bindings_ok, "idasset.formats.model.material_binding",
                  "节点 body 绑定材质名 red（绑定项按节点分段且去重）");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        CheckErrorOf(assets.load<Model>("dup_object.obj"), AssetError::InvalidData,
                     "idasset.formats.model.duplicate_object_key",
                     "有面对象键重复 → InvalidData（无法形成唯一稳定子项键）");

        end_session_checked("idasset.formats.model.session_end");
    }

    // ---- 用例：STL ----

    void CaseStl() noexcept
    {
        const std::string root = TempPath("idasset/formats/stl");
        StlTriangleSample up{};
        up.normal[2] = 1.0f;
        up.vertices[0][0] = 0.0f;
        up.vertices[0][1] = 0.0f;
        up.vertices[0][2] = 0.0f;
        up.vertices[1][0] = 1.0f;
        up.vertices[1][1] = 0.0f;
        up.vertices[1][2] = 0.0f;
        up.vertices[2][0] = 0.0f;
        up.vertices[2][1] = 1.0f;
        up.vertices[2][2] = 0.0f;

        StlTriangleSample flipped = up;
        flipped.normal[2] = -1.0f;
        flipped.vertices[1][0] = 0.0f;
        flipped.vertices[1][1] = 1.0f;
        flipped.vertices[1][2] = 0.0f;
        flipped.vertices[2][0] = 1.0f;
        flipped.vertices[2][1] = 0.0f;
        flipped.vertices[2][2] = 0.0f;

        StlTriangleSample infinite = up;
        infinite.vertices[1][0] = float_from_bits(0x7F800000u);     // +inf

        const std::string ascii = stl_ascii_text();
        const std::string binary_solid = build_stl_binary("solid binary payload header", 1u, flipped, 0);
        const std::string binary_short = build_stl_binary("solid binary payload header", 1u, flipped, 1);
        const std::string binary_count = build_stl_binary("solid binary payload header", 2u, flipped, 0);
        const std::string binary_infinite = build_stl_binary("binary inf", 1u, infinite, 0);

        const std::string long_solid_name(600, 's');
        const std::string long_solid_ascii =
            "solid " + long_solid_name + "\n  facet normal 0 0 1\n    outer loop\n"
            "      vertex 0 0 0\n      vertex 1 0 0\n      vertex 0 1 0\n"
            "    endloop\n  endfacet\nendsolid " + long_solid_name + "\n";
        const std::string corrupt_stl_ascii = "solid corrupt\nunexpected_token\nendsolid corrupt\n";

        // 首部以 '{' 开头、总长 > 512 字节且 84 + 50 × 10 正确的二进制 STL
        std::string brace_binary;
        append_text(brace_binary, "{ \"note\": \"binary stl header\" }");
        while (brace_binary.size() < 80)
        {
            brace_binary.push_back('\0');
        }
        append_u32_le(brace_binary, 10u);
        for (int triangle_index = 0; triangle_index < 10; ++triangle_index)
        {
            append_stl_triangle(brace_binary, flipped);
        }

        // 无关二进制：长度 260 >= 134、偏移 80 的 count=3 非零，但总长 != 84 + 50 × 3 = 234
        std::string unrelated_binary(260, '\0');
        unrelated_binary[0] = 'J';
        unrelated_binary[1] = 'U';
        unrelated_binary[2] = 'N';
        unrelated_binary[3] = 'K';
        for (int byte_index = 0; byte_index < 4; ++byte_index)
        {
            unrelated_binary[80 + byte_index] = static_cast<char>((3u >> (8 * byte_index)) & 0xFFu);
        }

        // 84 字节边界：仅 84 字节头，count=0（84+0=84）与 count=1（84+50=134 不等于 84）
        std::string boundary84_zero;
        append_text(boundary84_zero, "bench 84 boundary");
        while (boundary84_zero.size() < 80)
        {
            boundary84_zero.push_back('\0');
        }
        append_u32_le(boundary84_zero, 0u);
        std::string boundary84_one;
        append_text(boundary84_one, "bench 84 boundary");
        while (boundary84_one.size() < 80)
        {
            boundary84_one.push_back('\0');
        }
        append_u32_le(boundary84_one, 1u);

        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok =
            write_text_file(root + "/tri_ascii.stl", ascii)
            && write_binary_file(root + "/solid_bin.stl", binary_solid.data(), binary_solid.size())
            && write_text_file(root + "/noext_ascii", ascii)
            && write_binary_file(root + "/noext_solid_bin", binary_solid.data(), binary_solid.size())
            && write_binary_file(root + "/short.stl", binary_short.data(), binary_short.size())
            && write_binary_file(root + "/bad_count.stl", binary_count.data(), binary_count.size())
            && write_binary_file(root + "/infinite.stl", binary_infinite.data(), binary_infinite.size())
            && write_text_file(root + "/long_solid_name.stl", long_solid_ascii)
            && write_text_file(root + "/corrupt_syntax.stl", corrupt_stl_ascii)
            && write_binary_file(root + "/brace_header_long.stl", brace_binary.data(), brace_binary.size())
            && write_binary_file(root + "/unrelated_binary.stl", unrelated_binary.data(), unrelated_binary.size())
            && write_binary_file(root + "/boundary84_count0.stl", boundary84_zero.data(), boundary84_zero.size())
            && write_binary_file(root + "/boundary84_count1.stl", boundary84_one.data(), boundary84_one.size())
            && write_text_file(root + "/inf_ascii.stl",
                   "solid inf\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex inf 0 0\n"
                   "vertex 0 1 0\nendloop\nendfacet\nendsolid inf\n");
        Check(dirs_ok && fixtures_ok, "idasset.formats.stl.fixtures_written", "前置：写入 STL 夹具与反例");

        if (!begin_or_skip("idasset.formats.stl.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.stl.mount_ok", "挂载 STL 夹具根成功");

        // ASCII STL
        auto loaded_ascii = assets.load<Mesh>("tri_ascii.stl");
        Check(static_cast<bool>(loaded_ascii), "idasset.formats.stl.ascii_load_ok",
              "ASCII STL（.stl 经 stl.v1 自动识别）加载成功");
        if (loaded_ascii)
        {
            AssetLease<Mesh> lease = std::move(loaded_ascii).value();
            const ID::Asset::MeshView& view = lease.view();
            Check(ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3,
                  "idasset.formats.stl.ascii_counts", "单个三角：3 顶点、3 索引（默认不焊接）");
            Check(floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f),
                  "idasset.formats.stl.ascii_positions", "positions 为文件中的三个顶点坐标");
            Check(floats_equal(view.normals,
                      { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f }, 0.0f),
                  "idasset.formats.stl.ascii_normals", "法线取文件 facet normal 并复制到三个角点");
            Check(view.texcoords.empty() && view.tangents.empty() && view.material_slots.empty(),
                  "idasset.formats.stl.no_uv_material", "STL 无 UV 与材质：对应流为空，不凭空推断");
            Check(view.bounds.max[0] == 1.0f && view.bounds.max[1] == 1.0f && view.bounds.max[2] == 0.0f
                      && view.bounds.min[2] == 0.0f,
                  "idasset.formats.stl.ascii_bounds", "AABB 为 (0,0,0)..(1,1,0)");
            Check(view.submeshes.size() == 1 && view.submeshes[0].index_count == 3
                      && view.submeshes[0].material_slot == ID::Asset::kMeshNoMaterialSlot,
                  "idasset.formats.stl.submesh", "单个三角子网格、无材质槽");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // 首字节为 solid 的二进制 STL：不能只按 solid 判定格式
        auto loaded_binary = assets.load<Mesh>("solid_bin.stl");
        Check(static_cast<bool>(loaded_binary), "idasset.formats.stl.solid_prefixed_binary_ok",
              "80 字节头以 \"solid\" 开头的二进制 STL 按 84+50×N 结构识别为二进制并成功加载");
        if (loaded_binary)
        {
            AssetLease<Mesh> lease = std::move(loaded_binary).value();
            const ID::Asset::MeshView& view = lease.view();
            Check(ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3,
                  "idasset.formats.stl.binary_counts", "二进制单三角：3 顶点、3 索引");
            Check(floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f }, 0.0f),
                  "idasset.formats.stl.binary_positions", "二进制顶点按记录顺序读出");
            Check(floats_equal(view.normals,
                      { 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, -1.0f }, 0.0f),
                  "idasset.formats.stl.binary_normals", "法线取二进制记录中的 (0,0,-1)");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // 反例：长度不符、非有限、显式格式错配
        CheckErrorOf(assets.load<Mesh>("short.stl"), AssetError::InvalidData,
                     "idasset.formats.stl.length_mismatch_extra_byte",
                     "84 + 50 × 1 与文件长度（多 1 字节）不符 → InvalidData");
        CheckErrorOf(assets.load<Mesh>("bad_count.stl"), AssetError::InvalidData,
                     "idasset.formats.stl.length_mismatch_count",
                     "声明 2 个三角但文件只有 1 个 50 字节记录 → InvalidData");
        CheckErrorOf(assets.load<Mesh>("infinite.stl"), AssetError::InvalidData,
                     "idasset.formats.stl.binary_non_finite", "二进制顶点含 +inf → InvalidData");
        CheckErrorOf(assets.load<Mesh>("inf_ascii.stl"), AssetError::InvalidData,
                     "idasset.formats.stl.ascii_non_finite", "ASCII vertex 含 inf → InvalidData");
        CheckErrorOf(assets.load<Mesh>("solid_bin.stl", SelectOptions{ .format_key = "stl-ascii.v1" }),
                     AssetError::InvalidData,
                     "idasset.formats.stl.explicit_ascii_rejects_binary", "显式 stl-ascii.v1 读二进制 → InvalidData");
        CheckErrorOf(assets.load<Mesh>("tri_ascii.stl", SelectOptions{ .format_key = "stl-binary.v1" }),
                     AssetError::InvalidData,
                     "idasset.formats.stl.explicit_binary_rejects_ascii", "显式 stl-binary.v1 读 ASCII → InvalidData");

        // 有后缀的合法长 solid 名（跨 512 字节前缀）：仍交解析器成功加载；扩展名正确但损坏交解析器报错
        {
            auto loaded_long_solid = assets.load<Mesh>("long_solid_name.stl");
            bool long_solid_ok = false;
            if (loaded_long_solid)
            {
                AssetLease<Mesh> lease = std::move(loaded_long_solid).value();
                const ID::Asset::MeshView& view = lease.view();
                long_solid_ok = ID::Asset::mesh_vertex_count(view) == 3
                    && ID::Asset::mesh_index_count(view) == 3
                    && floats_equal(view.normals,
                        { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f }, 0.0f);
                const AssetHandle handle = lease.handle();
                lease.reset();
                (void)assets.unload(handle);
            }
            Check(long_solid_ok, "idasset.formats.stl.extension_long_solid_name_load_ok",
                  "有 .stl 后缀且 solid 名跨 512 字节前缀的合法 ASCII STL 交解析器并读出 3 顶点/3 索引");
            CheckErrorOf(assets.load<Mesh>("corrupt_syntax.stl"), AssetError::InvalidData,
                         "idasset.formats.stl.extension_correct_corrupt_parser_error",
                         "扩展名 .stl 正确但 solid 块内出现非法语句 → 交解析器报 InvalidData（不是 UnknownFormat）");
        }

        // 首部以 '{' 开头、总长 > 512 字节且总长正确的有效二进制 STL：按总长而非前缀识别
        {
            auto memory_brace = assets.load_memory<Mesh>(as_bytes(brace_binary.data(), brace_binary.size()));
            bool brace_memory_ok = false;
            if (memory_brace)
            {
                const ID::Asset::MeshView& view = memory_brace.value().view();
                brace_memory_ok = ID::Asset::mesh_vertex_count(view) == 30
                    && ID::Asset::mesh_index_count(view) == 30
                    && view.bounds.max[0] == 1.0f && view.bounds.max[1] == 1.0f
                    && view.bounds.max[2] == 0.0f;
                memory_brace.value().reset();
            }
            Check(brace_memory_ok, "idasset.formats.stl.brace_header_long_binary_autodetect_ok",
                  "内存无格式键、'{' 头且总长 584 字节（84+50×10）的有效二进制 STL 经总长校验自动识别并读出 30 顶点/30 索引");
            auto file_brace = assets.load<Mesh>("brace_header_long.stl");
            bool brace_file_ok = false;
            if (file_brace)
            {
                AssetLease<Mesh> lease = std::move(file_brace).value();
                const ID::Asset::MeshView& view = lease.view();
                brace_file_ok = ID::Asset::mesh_vertex_count(view) == 30
                    && ID::Asset::mesh_index_count(view) == 30;
                const AssetHandle handle = lease.handle();
                lease.reset();
                (void)assets.unload(handle);
            }
            Check(brace_file_ok, "idasset.formats.stl.brace_header_long_binary_file_load_ok",
                  "带 .stl 后缀的 '{' 头长二进制 STL 加载成功并读出 30 顶点/30 索引");
        }

        // 长度 >=134、count 非零但总长不符的无关二进制：不得被猜作二进制 STL
        {
            auto unrelated_memory =
                assets.load_memory<Mesh>(as_bytes(unrelated_binary.data(), unrelated_binary.size()));
            CheckErrorOf(unrelated_memory, AssetError::UnknownFormat,
                         "idasset.formats.stl.unrelated_binary_length_mismatch_unknown_format",
                         "长度 >=134、count 非零但总长 != 84+50×count 的无关二进制 → UnknownFormat（不猜作 STL）");
            CheckErrorOf(assets.load<Mesh>("unrelated_binary.stl"), AssetError::InvalidData,
                         "idasset.formats.stl.unrelated_binary_extension_parser_error",
                         "同一数据带 .stl 后缀 → 扩展名正确交解析器报 InvalidData（不是 UnknownFormat）");
            CheckErrorOf(assets.load_memory<Mesh>(as_bytes(unrelated_binary.data(), unrelated_binary.size()),
                             SelectOptions{ .format_key = "stl-binary.v1" }),
                         AssetError::InvalidData,
                         "idasset.formats.stl.unrelated_binary_explicit_binary_invalid_data",
                         "显式 stl-binary.v1 读总长不符数据 → InvalidData（不兜底到其它解析器）");
        }

        // 84 字节边界：count=0 按实际解析语义得到空网格；count=1 长度不符 InvalidData；无后缀内存不猜
        {
            auto boundary_empty = assets.load<Mesh>("boundary84_count0.stl");
            bool boundary_empty_ok = false;
            if (boundary_empty)
            {
                AssetLease<Mesh> lease = std::move(boundary_empty).value();
                const ID::Asset::MeshView& view = lease.view();
                boundary_empty_ok = ID::Asset::mesh_vertex_count(view) == 0
                    && ID::Asset::mesh_index_count(view) == 0;
                const AssetHandle handle = lease.handle();
                lease.reset();
                (void)assets.unload(handle);
            }
            Check(boundary_empty_ok, "idasset.formats.stl.boundary84_count0_empty_mesh_ok",
                  "84 字节头且 count=0（84+0×50==84）按解析器实际语义得到空网格成功");
            CheckErrorOf(assets.load<Mesh>("boundary84_count1.stl"), AssetError::InvalidData,
                         "idasset.formats.stl.boundary84_count1_length_mismatch_invalid",
                         "84 字节头声明 count=1（需 134 字节）→ InvalidData");
            auto explicit_empty = assets.load_memory<Mesh>(
                as_bytes(boundary84_zero.data(), boundary84_zero.size()),
                SelectOptions{ .format_key = "stl-binary.v1" });
            bool explicit_empty_ok = false;
            if (explicit_empty)
            {
                const ID::Asset::MeshView& view = explicit_empty.value().view();
                explicit_empty_ok = ID::Asset::mesh_vertex_count(view) == 0
                    && ID::Asset::mesh_index_count(view) == 0;
                explicit_empty.value().reset();
            }
            Check(explicit_empty_ok, "idasset.formats.stl.boundary84_explicit_binary_empty_ok",
                  "显式 stl-binary.v1 读 84 字节 count=0 头 → 空网格成功（实际解析语义）");
            CheckErrorOf(assets.load_memory<Mesh>(
                             as_bytes(boundary84_one.data(), boundary84_one.size())),
                         AssetError::UnknownFormat,
                         "idasset.formats.stl.boundary84_count1_memory_unknown_format",
                         "无后缀内存 84 字节且 count=1（总长不符、无完整记录证据）→ UnknownFormat");
        }

        // 内存与无扩展名文件来源：合法内容经有界 probe 自动选路并核对数值；未知数据 UnknownFormat；
        // 显式格式键优先，错数据不兜底
        {
            auto memory_ascii = assets.load_memory<Mesh>(as_bytes(ascii.data(), ascii.size()));
            bool ascii_auto_ok = false;
            if (memory_ascii)
            {
                const ID::Asset::MeshView& view = memory_ascii.value().view();
                ascii_auto_ok = ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3
                    && floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f)
                    && floats_equal(view.normals, { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f }, 0.0f)
                    && view.bounds.max[0] == 1.0f && view.bounds.max[1] == 1.0f;
                memory_ascii.value().reset();
            }
            Check(ascii_auto_ok, "idasset.formats.stl.memory_ascii_autodetect_ok",
                  "内存来源无格式键的合法 ASCII STL 经有界 probe 自动选中 stl.v1 并读出顶点/法线/AABB 实值");

            auto memory_binary = assets.load_memory<Mesh>(as_bytes(binary_solid.data(), binary_solid.size()));
            bool binary_auto_ok = false;
            if (memory_binary)
            {
                const ID::Asset::MeshView& view = memory_binary.value().view();
                binary_auto_ok = ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3
                    && floats_equal(view.positions, { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f }, 0.0f)
                    && floats_equal(view.normals, { 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, -1.0f }, 0.0f);
                memory_binary.value().reset();
            }
            Check(binary_auto_ok, "idasset.formats.stl.memory_solid_binary_autodetect_ok",
                  "内存来源无格式键、80 字节头以 solid 开头的合法二进制 STL 经有界 probe 自动选中二进制并读出实值");

            auto file_ascii = assets.load<Mesh>("noext_ascii");
            Check(static_cast<bool>(file_ascii)
                      && ID::Asset::mesh_vertex_count(file_ascii.value().view()) == 3
                      && ID::Asset::mesh_index_count(file_ascii.value().view()) == 3
                      && floats_equal(file_ascii.value().view().positions,
                          { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f),
                  "idasset.formats.stl.no_extension_ascii_file_probe_ok",
                  "无扩展名文件（noext_ascii）经有界 probe 自动识别 ASCII STL 并核对数值");
            if (file_ascii)
            {
                const AssetHandle handle = file_ascii.value().handle();
                file_ascii.value().reset();
                (void)assets.unload(handle);
            }
            auto file_binary = assets.load<Mesh>("noext_solid_bin");
            Check(static_cast<bool>(file_binary)
                      && ID::Asset::mesh_vertex_count(file_binary.value().view()) == 3
                      && ID::Asset::mesh_index_count(file_binary.value().view()) == 3
                      && floats_equal(file_binary.value().view().positions,
                          { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f }, 0.0f)
                      && floats_equal(file_binary.value().view().normals,
                          { 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, -1.0f }, 0.0f),
                  "idasset.formats.stl.no_extension_solid_binary_file_probe_ok",
                  "无扩展名文件（noext_solid_bin）经有界 probe 自动识别 solid 头二进制 STL 并核对位置/法线实值");
            if (file_binary)
            {
                const AssetHandle handle = file_binary.value().handle();
                file_binary.value().reset();
                (void)assets.unload(handle);
            }

            const std::string unknown_mesh = "NOT-A-MESH: no readable codec probe matches this payload";
            CheckErrorOf(assets.load_memory<Mesh>(as_bytes(unknown_mesh.data(), unknown_mesh.size())),
                         AssetError::UnknownFormat,
                         "idasset.formats.stl.memory_unknown_data_unknown_format",
                         "无格式键且没有 Mesh probe 匹配的未知数据 → UnknownFormat（不猜格式、不误报歧义）");

            auto memory_explicit = assets.load_memory<Mesh>(as_bytes(ascii.data(), ascii.size()),
                SelectOptions{ .format_key = "stl-ascii.v1" });
            Check(static_cast<bool>(memory_explicit)
                      && ID::Asset::mesh_vertex_count(memory_explicit.value().view()) == 3,
                  "idasset.formats.stl.memory_explicit_ascii_format_ok",
                  "显式 stl-ascii.v1 优先于 probe 自动选路加载 ASCII STL 成功");
            if (memory_explicit)
            {
                memory_explicit.value().reset();
            }
            auto memory_explicit_generic = assets.load_memory<Mesh>(as_bytes(ascii.data(), ascii.size()),
                SelectOptions{ .format_key = "stl.v1" });
            Check(static_cast<bool>(memory_explicit_generic)
                      && ID::Asset::mesh_vertex_count(memory_explicit_generic.value().view()) == 3,
                  "idasset.formats.stl.memory_explicit_format_ok",
                  "内存来源显式 stl.v1 加载 ASCII STL 成功");
            if (memory_explicit_generic)
            {
                memory_explicit_generic.value().reset();
            }
            CheckErrorOf(assets.load_memory<Mesh>(as_bytes(ascii.data(), ascii.size()),
                             SelectOptions{ .format_key = "stl-binary.v1" }),
                         AssetError::InvalidData,
                         "idasset.formats.stl.memory_explicit_binary_rejects_ascii",
                         "显式 stl-binary.v1 读 ASCII STL 数据 → InvalidData（错数据不兜底改用其它解析器）");
            CheckErrorOf(assets.load_memory<Mesh>(as_bytes(binary_solid.data(), binary_solid.size()),
                             SelectOptions{ .format_key = "stl-ascii.v1" }),
                         AssetError::InvalidData,
                         "idasset.formats.stl.memory_explicit_ascii_rejects_binary",
                         "显式 stl-ascii.v1 读 solid 头二进制 STL 数据 → InvalidData（错数据不兜底）");
            CheckErrorOf(assets.load_memory<Mesh>(as_bytes(ascii.data(), ascii.size()),
                             SelectOptions{ .format_key = "stl-unknown.v1" }),
                         AssetError::UnknownFormat,
                         "idasset.formats.stl.memory_explicit_unknown_format",
                         "显式未注册格式键 → UnknownFormat（不回退到 probe）");
        }

        end_session_checked("idasset.formats.stl.session_end");

        // 真正歧义：只有两个真实 probe 都匹配时才报 AmbiguousFormat（干净会话首次加载前注册两个 probe codec）
        if (begin_or_skip("idasset.formats.stl.ambiguity.session"))
        {
            AssetManager& ambiguity_assets = AssetManager::instance();
            ID::Asset::CodecDesc first{};
            first.type_key = "id.mesh";
            first.layout_key = "default";
            first.format_key = "ambig.a.v1";
            first.codec_id = "bench.mesh.ambig.a";
            first.codec_version = 1;
            first.schema_version = 1;
            first.alignment = 16;
            first.is_full_file = true;
            first.probe = &ambiguity_probe;
            first.parse = &ambiguity_parse;
            ID::Asset::CodecDesc second = first;
            second.format_key = "ambig.b.v1";
            second.codec_id = "bench.mesh.ambig.b";
            const bool registered = static_cast<bool>(ambiguity_assets.register_codec(first))
                && static_cast<bool>(ambiguity_assets.register_codec(second));
            Check(registered, "idasset.formats.stl.ambiguity_register_ok",
                  "在干净会话首次加载前为 id.mesh/default 注册两个带真实 probe 的额外 codec");
            const std::string ambiguous_input = "AMBG-payload";
            CheckErrorOf(ambiguity_assets.load_memory<Mesh>(
                             as_bytes(ambiguous_input.data(), ambiguous_input.size())),
                         AssetError::AmbiguousFormat,
                         "idasset.formats.stl.memory_true_ambiguity",
                         "两个真实 probe（ambig.a.v1 与 ambig.b.v1）同时匹配同一数据 → AmbiguousFormat");
            const std::string unmatched_input = "NOPE-payload";
            CheckErrorOf(ambiguity_assets.load_memory<Mesh>(
                             as_bytes(unmatched_input.data(), unmatched_input.size())),
                         AssetError::UnknownFormat,
                         "idasset.formats.stl.memory_multiple_codecs_unmatched_unknown",
                         "存在多个可读 codec 但没有任何 probe 匹配 → UnknownFormat（不因数量误报歧义）");
            end_session_checked("idasset.formats.stl.ambiguity.session_end");
        }
    }

    // ---- 用例：IDAS 往返（Mesh / Model / Material） ----

    void CaseIdasRoundTrip() noexcept
    {
        const std::string root = TempPath("idasset/formats/idas/src");
        const std::string publish = TempPath("idasset/formats/idas/publish");
        const bool dirs_ok = ensure_directory(root + "/models") && ensure_directory(publish);
        const bool fixtures_ok =
            write_text_file(root + "/models/mesh.obj", obj_mesh_text())
            && write_text_file(root + "/models/mat.mtl", mtl_single_text())
            && write_text_file(root + "/multi.obj", obj_multi_object_text());
        Check(dirs_ok && fixtures_ok, "idasset.formats.idas.fixtures_written", "前置：写入 IDAS 往返夹具");

        // 期望值在会话之间保存（跨进程/跨会话不依赖库内缓存）
        std::vector<float> expected_positions;
        std::vector<float> expected_normals;
        std::vector<float> expected_texcoords;
        std::vector<std::uint32_t> expected_indices;
        std::string expected_mesh_idas;

        if (begin_or_skip("idasset.formats.idas.session_mesh"))
        {
            AssetManager& assets = AssetManager::instance();
            Check(static_cast<bool>(assets.mount(root)), "idasset.formats.idas.mount_ok", "挂载 IDAS 夹具根成功");

            auto loaded = assets.load<Mesh>("models/mesh.obj");
            Check(static_cast<bool>(loaded), "idasset.formats.idas.mesh_source_ok", "前置：加载源 OBJ 成功");
            if (loaded)
            {
                AssetLease<Mesh> lease = std::move(loaded).value();
                const ID::Asset::MeshView& view = lease.view();
                expected_positions.assign(view.positions.begin(), view.positions.end());
                expected_normals.assign(view.normals.begin(), view.normals.end());
                expected_texcoords.assign(view.texcoords.begin(), view.texcoords.end());
                for (const std::uint32_t index : view.indices16)
                {
                    expected_indices.push_back(index);
                }

                const AssetHandle handle = lease.handle();
                SaveOptions options{};
                options.format_key = "mesh.v1";
                options.revision = 1;

                SavedBytes first{};
                const bool first_ok = save_to_memory_checked(assets, handle, options, first);
                const std::string save_detail = first_ok
                    ? std::string("Mesh 以 mesh.v1 写出为 IDAS 容器字节")
                    : std::string("Mesh 写出失败：")
                        + ID::Asset::asset_error_name(assets.save_size(handle, options).error());
                Check(first_ok, "idasset.formats.idas.mesh_save_ok", save_detail);
                if (first_ok)
                {
                    expected_mesh_idas = first.bytes;
                    Check(first.bytes.size() > 64 && first.bytes.compare(0, 4, "IDAS") == 0,
                          "idasset.formats.idas.mesh_header_magic",
                          "写出字节以 IDAS 魔数开头且长度大于 64 字节头");

                    SavedBytes second{};
                    const bool second_ok = save_to_memory_checked(assets, handle, options, second);
                    Check(second_ok && second.bytes == first.bytes, "idasset.formats.idas.mesh_deterministic",
                          "同一修订与选项两次写出逐字节相同（无时间戳/随机量）");

                    SaveOptions revision_two = options;
                    revision_two.revision = 2;
                    SavedBytes third{};
                    const bool third_ok = save_to_memory_checked(assets, handle, revision_two, third);
                    Check(third_ok && third.bytes != first.bytes, "idasset.formats.idas.mesh_revision_changes_meta",
                          "revision=2 的写出字节与 revision=1 不同（修订号写入 META）");

                    SaveOptions revision_zero = options;
                    revision_zero.revision = 0;
                    CheckErrorOf(assets.save_size(handle, revision_zero), AssetError::InvalidData,
                                 "idasset.formats.idas.revision_zero_rejected", "revision=0 → InvalidData");
                    CheckErrorOf(assets.save_size(handle, SaveOptions{ .format_key = "nope.v1" }),
                                 AssetError::UnknownFormat,
                                 "idasset.formats.idas.unknown_save_format", "未注册写出格式键 → UnknownFormat");

                    // 独立核对 IDAS 公开头/块表字段与 CRC-32
                    const auto* raw = reinterpret_cast<const std::byte*>(first.bytes.data());
                    const std::uint16_t version = read_u16_le(raw + 4);
                    const std::uint16_t header_bytes = read_u16_le(raw + 6);
                    const std::uint64_t total_bytes = read_u64_le(raw + 32);
                    const std::uint64_t table_offset = read_u64_le(raw + 40);
                    const std::uint32_t chunk_count = read_u32_le(raw + 48);
                    Check(version == 1 && header_bytes == 64 && total_bytes == first.bytes.size()
                              && table_offset == 64 && chunk_count == 3,
                          "idasset.formats.idas.mesh_header_fields",
                          "IDAS v1 头：version=1、header=64、total_bytes 等于实际长度、块表在 64、3 个块");
                    if (chunk_count == 3)
                    {
                        const std::byte* data_entry = raw + 64 + 2 * 48;
                        const std::uint64_t data_offset = read_u64_le(data_entry + 8);
                        const std::uint64_t stored = read_u64_le(data_entry + 16);
                        const std::uint64_t decoded = read_u64_le(data_entry + 24);
                        const std::uint32_t alignment = read_u32_le(data_entry + 32);
                        const std::uint32_t checksum = read_u32_le(data_entry + 40);
                        Check(data_offset % 16 == 0 && stored == decoded && stored > 0
                                  && data_offset + stored == total_bytes && alignment == 16
                                  && checksum == crc32_ieee(raw + data_offset, static_cast<std::size_t>(stored)),
                              "idasset.formats.idas.mesh_data_chunk_layout",
                              "DATA 块 16 字节对齐、stored==decoded、位于文件尾部，checksum 与独立 CRC-32/ISO-HDLC 一致");
                    }

                    // 缓冲不足
                    std::vector<std::byte> tiny(first.bytes.size() - 1);
                    CheckErrorOf(assets.save_to_memory(handle,
                                     std::span<std::byte>(tiny.data(), tiny.size()), options),
                                 AssetError::OutOfBudget,
                                 "idasset.formats.idas.save_buffer_too_small", "输出缓冲少 1 字节 → OutOfBudget");

                    // 只读挂载根下写出被拒绝
                    CheckErrorOf(assets.save_to_file(handle, root + "/forbidden.idasset", options),
                                 AssetError::InvalidData,
                                 "idasset.formats.idas.save_under_mount_rejected", "目标位于只读挂载根下 → InvalidData");
                    CheckErrorOf(assets.save_to_file(handle, TempPath("idasset/formats/idas/no_such_dir/x.idasset"),
                                     options),
                                 AssetError::IoError,
                                 "idasset.formats.idas.save_missing_dir", "目标目录不存在 → IoError");
                    Check(static_cast<bool>(assets.save_to_file(handle, publish + "/mesh.idasset", options)),
                          "idasset.formats.idas.save_to_file_ok", "写出 IDAS 文件到独立发布目录成功");
                }
                lease.reset();
                Check(static_cast<bool>(assets.unload(handle)), "idasset.formats.idas.mesh_unload", "卸载 Mesh 槽位成功");
            }
            end_session_checked("idasset.formats.idas.session_mesh_end");
        }

        // 内存读回与损坏反例
        if (!expected_mesh_idas.empty() && begin_or_skip("idasset.formats.idas.session_readback"))
        {
            AssetManager& assets = AssetManager::instance();
            const std::span<const std::byte> bytes = as_bytes(expected_mesh_idas.data(), expected_mesh_idas.size());

            auto reloaded = assets.load_memory<Mesh>(bytes);
            Check(static_cast<bool>(reloaded), "idasset.formats.idas.mesh_reload_ok",
                  "同一 IDAS 字节经 load_memory<Mesh> 读回成功");
            if (reloaded)
            {
                AssetLease<Mesh> lease = std::move(reloaded).value();
                const ID::Asset::MeshView& view = lease.view();
                const bool streams_ok =
                    view.positions.size() == expected_positions.size()
                    && view.normals.size() == expected_normals.size()
                    && view.texcoords.size() == expected_texcoords.size()
                    && std::equal(view.positions.begin(), view.positions.end(), expected_positions.begin())
                    && std::equal(view.normals.begin(), view.normals.end(), expected_normals.begin())
                    && std::equal(view.texcoords.begin(), view.texcoords.end(), expected_texcoords.begin())
                    && ID::Asset::mesh_index_count(view) == expected_indices.size();
                bool indices_ok = streams_ok;
                for (std::size_t index = 0; index < expected_indices.size() && indices_ok; ++index)
                {
                    indices_ok = ID::Asset::mesh_index_at(view, index) == expected_indices[index];
                }
                Check(indices_ok, "idasset.formats.idas.mesh_roundtrip_geometry",
                      "IDAS 读回的 positions / normals / texcoords / 索引与源 OBJ 逐元素一致");
                Check(view.material_slots.size() == 1 && view.submeshes.size() == 1
                          && view.bounds.max[0] == 1.0f && view.bounds.max[1] == 1.0f,
                      "idasset.formats.idas.mesh_roundtrip_layout",
                      "IDAS 读回保留材质槽、子网格与 AABB");
                lease.reset();
            }

            CheckErrorOf(assets.load_memory<Model>(bytes), AssetError::TypeMismatch,
                         "idasset.formats.idas.type_mismatch_model",
                         "Mesh 的 IDAS 文件按 Model 请求 → TypeMismatch（不按载荷蒙混）");

            // 数据块 CRC 损坏
            std::string corrupted = expected_mesh_idas;
            const auto* raw = reinterpret_cast<const std::byte*>(corrupted.data());
            const std::uint32_t chunk_count = read_u32_le(raw + 48);
            if (chunk_count == 3)
            {
                const std::uint64_t data_offset = read_u64_le(raw + 64 + 2 * 48 + 8);
                if (data_offset + 16 < corrupted.size())
                {
                    corrupted[static_cast<std::size_t>(data_offset) + 4]
                        = static_cast<char>(corrupted[static_cast<std::size_t>(data_offset) + 4] ^ 0x5A);
                    CheckErrorOf(assets.load_memory<Mesh>(
                                     as_bytes(corrupted.data(), corrupted.size())),
                                 AssetError::InvalidData,
                                 "idasset.formats.idas.mesh_data_crc_corrupt",
                                 "翻转 DATA 块内一个字节 → 读取校验 CRC 失败 InvalidData");
                }
            }

            // META 块校验和损坏
            std::string meta_bad = expected_mesh_idas;
            if (meta_bad.size() > 104)
            {
                meta_bad[64 + 40] = static_cast<char>(meta_bad[64 + 40] ^ 0x01);
                CheckErrorOf(assets.load_memory<Mesh>(as_bytes(meta_bad.data(), meta_bad.size())),
                             AssetError::InvalidData,
                             "idasset.formats.idas.meta_checksum_corrupt",
                             "改写 META 块表项的 checksum 字段 → InvalidData");
            }

            // 截短
            CheckErrorOf(assets.load_memory<Mesh>(
                             as_bytes(expected_mesh_idas.data(), expected_mesh_idas.size() - 1)),
                         AssetError::InvalidData,
                         "idasset.formats.idas.mesh_truncated", "截去最后一个字节 → InvalidData");
            end_session_checked("idasset.formats.idas.session_readback_end");
        }

        // 文件读回：新会话只挂载发布目录
        if (!expected_mesh_idas.empty() && begin_or_skip("idasset.formats.idas.session_file"))
        {
            AssetManager& assets = AssetManager::instance();
            Check(static_cast<bool>(assets.mount(publish)), "idasset.formats.idas.file_mount_ok",
                  "挂载 IDAS 发布目录成功");
            auto loaded = assets.load<Mesh>("mesh.idasset");
            Check(static_cast<bool>(loaded), "idasset.formats.idas.file_reload_ok",
                  "新会话按文件路径读回 IDAS Mesh（IDAS 魔数优先于扩展名）");
            if (loaded)
            {
                AssetLease<Mesh> lease = std::move(loaded).value();
                Check(lease.view().positions.size() == expected_positions.size()
                          && std::equal(lease.view().positions.begin(), lease.view().positions.end(),
                              expected_positions.begin()),
                      "idasset.formats.idas.file_roundtrip_geometry", "文件读回的 positions 与源 OBJ 一致");
                lease.reset();
            }
            end_session_checked("idasset.formats.idas.session_file_end");
        }

        // Model 与 Material 的 IDAS 往返
        if (begin_or_skip("idasset.formats.idas.session_others"))
        {
            AssetManager& assets = AssetManager::instance();
            Check(static_cast<bool>(assets.mount(root)), "idasset.formats.idas.others_mount_ok", "挂载夹具根成功");

            auto loaded_model = assets.load<Model>("multi.obj");
            Check(static_cast<bool>(loaded_model), "idasset.formats.idas.model_source_ok", "前置：加载多对象 Model");
            if (loaded_model)
            {
                AssetLease<Model> lease = std::move(loaded_model).value();
                SaveOptions options{};
                options.format_key = "model.v1";
                SavedBytes saved{};
                const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
                Check(saved_ok, "idasset.formats.idas.model_save_ok", "Model 以 model.v1 写出成功");
                CheckErrorOf(assets.save_size(lease.handle(), SaveOptions{ .format_key = "mesh.v1" }),
                             AssetError::UnknownFormat,
                             "idasset.formats.idas.model_wrong_format_key", "Model 使用 mesh.v1 格式键 → UnknownFormat");
                if (saved_ok)
                {
                    Check(saved.bytes.size() > 64 && saved.bytes.compare(0, 4, "IDAS") == 0,
                          "idasset.formats.idas.model_header_magic", "Model 的 IDAS 写出以魔数开头");
                    auto reloaded = assets.load_memory<Model>(
                        as_bytes(saved.bytes.data(), saved.bytes.size()));
                    Check(static_cast<bool>(reloaded), "idasset.formats.idas.model_reload_ok",
                          "Model 的 IDAS 字节 load_memory<Model> 读回成功");
                    if (reloaded)
                    {
                        AssetLease<Model> back = std::move(reloaded).value();
                        const ID::Asset::ModelView& view = back.view();
                        const bool nodes_ok = view.nodes.size() == 2
                            && view.string_pool.substr(view.nodes[0].name_offset, view.nodes[0].name_length) == "left"
                            && view.string_pool.substr(view.nodes[1].name_offset, view.nodes[1].name_length) == "right"
                            && view.nodes[0].parent == ID::Asset::kModelRootParent;
                        Check(nodes_ok, "idasset.formats.idas.model_roundtrip_nodes",
                              "Model IDAS 读回保留 2 个节点名与根父索引");
                        CheckErrorOf(assets.acquire<Mesh>(back.handle()), AssetError::TypeMismatch,
                                     "idasset.formats.idas.model_handle_type_mismatch",
                                     "Model 句柄按 Mesh acquire → TypeMismatch");
                        back.reset();
                    }
                }
                lease.reset();
            }

            auto loaded_material = assets.load<Material>("models/mat.mtl");
            Check(static_cast<bool>(loaded_material), "idasset.formats.idas.material_source_ok",
                  "前置：加载 Material");
            if (loaded_material)
            {
                AssetLease<Material> lease = std::move(loaded_material).value();
                SaveOptions options{};
                options.format_key = "material.v1";
                options.asset_id = ID::Asset::AssetId{};
                SavedBytes saved{};
                const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
                Check(saved_ok, "idasset.formats.idas.material_save_ok", "Material 以 material.v1 写出成功");
                if (saved_ok)
                {
                    auto reloaded = assets.load_memory<Material>(
                        as_bytes(saved.bytes.data(), saved.bytes.size()));
                    Check(static_cast<bool>(reloaded), "idasset.formats.idas.material_reload_ok",
                          "Material 的 IDAS 字节 load_memory<Material> 读回成功");
                    if (reloaded)
                    {
                        AssetLease<Material> back = std::move(reloaded).value();
                        const ID::Asset::MaterialView& view = back.view();
                        Check(view.name == "red" && near_enough(view.base_color[0], 0.5f, 0.0f)
                                  && near_enough(view.opacity, 0.5f, 0.0f)
                                  && view.alpha_mode == ID::Asset::MaterialAlphaMode::Blend
                                  && view.textures.size() == 2,
                              "idasset.formats.idas.material_roundtrip_values",
                              "Material IDAS 读回保留名称、基色、透明度与两条贴图引用");
                        if (view.textures.size() == 2)
                        {
                            const ID::Asset::MaterialTextureRef& diffuse = view.textures[0];
                            Check(view.string_pool.substr(diffuse.path_offset, diffuse.path_length)
                                      == "models/textures/diffuse.png",
                                  "idasset.formats.idas.material_roundtrip_path",
                                  "贴图相对路径在 IDAS 往返后保持规范相对路径");
                        }
                        back.reset();
                    }
                }
                lease.reset();
            }
            end_session_checked("idasset.formats.idas.session_others_end");
        }
    }

    // ---- 用例：纹理格式 ----

    void CaseTextureFormats() noexcept
    {
        const std::string root = TempPath("idasset/formats/tex");
        const std::string png = build_png_rgba2x2();
        const std::string jpeg = build_jpeg_gray8x8();
        const std::string bmp = build_bmp_24();
        const std::string tga = build_tga_24();
        const std::string hdr = build_hdr_2x2();
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok =
            write_binary_file(root + "/img.png", png.data(), png.size())
            && write_binary_file(root + "/trunc.png", png.data(), 40)
            && write_binary_file(root + "/img.jpg", jpeg.data(), jpeg.size())
            && write_binary_file(root + "/bad.jpg", "\xFF\xD8\xFF\xFF\xFF", 5)
            && write_binary_file(root + "/img.bmp", bmp.data(), bmp.size())
            && write_binary_file(root + "/img.tga", tga.data(), tga.size())
            && write_binary_file(root + "/img.hdr", hdr.data(), hdr.size());
        Check(dirs_ok && fixtures_ok, "idasset.formats.tex.fixtures_written",
              "前置：运行时生成 PNG/JPEG/BMP/TGA/HDR 样本与截断反例");

        if (!begin_or_skip("idasset.formats.tex.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.tex.mount_ok", "挂载纹理夹具根成功");

        // PNG
        auto loaded_png = assets.load<Texture>("img.png");
        Check(static_cast<bool>(loaded_png), "idasset.formats.png.load_ok", "PNG 按扩展名加载成功");
        if (loaded_png)
        {
            AssetLease<Texture> lease = std::move(loaded_png).value();
            const ID::Asset::TextureView& view = lease.view();
            Check(view.width == 2 && view.height == 2
                      && view.pixel_format == ID::Asset::TexturePixelFormat::Rgba8
                      && view.color_space == ID::Asset::TextureColorSpace::Srgb,
                  "idasset.formats.png.header", "2x2、Rgba8、默认 sRGB");
            Check(bytes_equal(view.texels, { 255, 0, 0, 255, 0, 255, 0, 255,
                                             0, 0, 255, 255, 10, 20, 30, 40 }),
                  "idasset.formats.png.pixels", "解码像素行主序与源样本逐字节一致（含 alpha）");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }
        CheckErrorOf(assets.load<Texture>("trunc.png"), AssetError::InvalidData,
                     "idasset.formats.png.truncated", "PNG 截断到 40 字节（IHDR 完整但无 IDAT）→ InvalidData");
        CheckErrorOf(assets.load<Texture>("img.png", SelectOptions{ .format_key = "bmp.v1" }),
                     AssetError::InvalidData,
                     "idasset.formats.png.wrong_explicit_format", "PNG 字节以显式 bmp.v1 解析 → InvalidData");
        CheckErrorOf(assets.load<Texture>("img.png", SelectOptions{ .variant = "bogus" }),
                     AssetError::InvalidData,
                     "idasset.formats.png.invalid_variant", "未知 variant 键 → InvalidData");

        auto loaded_linear = assets.load<Texture>("img.png", SelectOptions{ .variant = "linear" });
        Check(static_cast<bool>(loaded_linear)
                  && loaded_linear.value().view().color_space == ID::Asset::TextureColorSpace::Linear
                  && bytes_equal(loaded_linear.value().view().texels,
                      { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 10, 20, 30, 40 }),
              "idasset.formats.png.linear_variant",
              "variant=linear 标记数据图：色彩空间 Linear 且像素不变（不重复翻转）");
        if (loaded_linear)
        {
            loaded_linear.value().reset();
        }

        // JPEG
        auto loaded_jpg = assets.load<Texture>("img.jpg");
        Check(static_cast<bool>(loaded_jpg), "idasset.formats.jpeg.load_ok", "JPEG（基线灰度 8x8）加载成功");
        if (loaded_jpg)
        {
            AssetLease<Texture> lease = std::move(loaded_jpg).value();
            const ID::Asset::TextureView& view = lease.view();
            bool pixels_ok = view.width == 8 && view.height == 8
                && view.pixel_format == ID::Asset::TexturePixelFormat::Rgba8
                && view.texels.size() == 8u * 8u * 4u;
            for (std::size_t index = 0; index < 64 && pixels_ok; ++index)
            {
                const std::size_t base = index * 4;
                pixels_ok = static_cast<unsigned>(view.texels[base + 0]) == 128u
                    && static_cast<unsigned>(view.texels[base + 1]) == 128u
                    && static_cast<unsigned>(view.texels[base + 2]) == 128u
                    && static_cast<unsigned>(view.texels[base + 3]) == 255u;
            }
            Check(pixels_ok, "idasset.formats.jpeg.pixels",
                  "8x8 零系数块解码为中灰：全部像素 (128,128,128,255)");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }
        CheckErrorOf(assets.load<Texture>("bad.jpg"), AssetError::InvalidData,
                     "idasset.formats.jpeg.malformed", "无 SOF 段的畸形 JPEG → InvalidData");

        // BMP：自动探测 + 写出再读回
        auto loaded_bmp = assets.load<Texture>("img.bmp");
        Check(static_cast<bool>(loaded_bmp), "idasset.formats.bmp.load_ok", "24 位 BMP 加载成功");
        if (loaded_bmp)
        {
            AssetLease<Texture> lease = std::move(loaded_bmp).value();
            const ID::Asset::TextureView& view = lease.view();
            Check(view.width == 2 && view.height == 2
                      && view.pixel_format == ID::Asset::TexturePixelFormat::Rgba8
                      && bytes_equal(view.texels, { 255, 0, 0, 255, 0, 255, 0, 255,
                                                    0, 0, 255, 255, 10, 20, 30, 255 }),
                  "idasset.formats.bmp.pixels",
                  "自底向上 24 位 BMP 解码为自上而下 RGBA8，BGR 转换正确、alpha 为 255");
            SaveOptions export_options{};
            export_options.format_key = "bmp.v1";
            SavedBytes exported{};
            const bool exported_ok = save_to_memory_checked(assets, lease.handle(), export_options, exported);
            Check(exported_ok, "idasset.formats.bmp.export_ok", "Texture 以 bmp.v1 导出成功");
            if (exported_ok)
            {
                auto back = assets.load_memory<Texture>(as_bytes(exported.bytes.data(), exported.bytes.size()),
                    SelectOptions{ .format_key = "bmp.v1" });
                Check(static_cast<bool>(back)
                          && bytes_equal(back.value().view().texels,
                              { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 10, 20, 30, 255 }),
                      "idasset.formats.bmp.roundtrip_pixels", "BMP 导出再读回的像素与原像素一致");
                if (back)
                {
                    back.value().reset();
                }
            }
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // TGA：扩展名加载、内存来源无格式键 UnknownFormat、显式格式键可用、写出再读回
        auto loaded_tga = assets.load<Texture>("img.tga");
        Check(static_cast<bool>(loaded_tga), "idasset.formats.tga.load_ok", "24 位未压缩 TGA 按扩展名加载成功");
        if (loaded_tga)
        {
            AssetLease<Texture> lease = std::move(loaded_tga).value();
            const ID::Asset::TextureView& view = lease.view();
            Check(view.width == 2 && view.height == 2
                      && bytes_equal(view.texels, { 255, 0, 0, 255, 0, 255, 0, 255,
                                                    0, 0, 255, 255, 10, 20, 30, 255 }),
                  "idasset.formats.tga.pixels", "原点左上的 24 位 TGA 解码为 RGBA8 且 BGR→RGB 正确");
            SaveOptions export_options{};
            export_options.format_key = "tga.v1";
            SavedBytes exported{};
            const bool exported_ok = save_to_memory_checked(assets, lease.handle(), export_options, exported);
            Check(exported_ok, "idasset.formats.tga.export_ok", "Texture 以 tga.v1 导出成功");
            if (exported_ok)
            {
                auto back = assets.load_memory<Texture>(as_bytes(exported.bytes.data(), exported.bytes.size()),
                    SelectOptions{ .format_key = "tga.v1" });
                Check(static_cast<bool>(back)
                          && bytes_equal(back.value().view().texels,
                              { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 10, 20, 30, 255 }),
                      "idasset.formats.tga.roundtrip_pixels", "TGA 导出再读回的像素与原像素一致");
                if (back)
                {
                    back.value().reset();
                }
            }
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }
        CheckErrorOf(assets.load_memory<Texture>(as_bytes(tga.data(), tga.size())), AssetError::UnknownFormat,
                     "idasset.formats.tga.memory_without_format_key",
                     "TGA 无稳定签名：内存来源无格式键时探测不命中 → UnknownFormat（不按扩展名/顺序猜测）");
        auto tga_memory = assets.load_memory<Texture>(as_bytes(tga.data(), tga.size()),
            SelectOptions{ .format_key = "tga.v1" });
        Check(static_cast<bool>(tga_memory) && tga_memory.value().view().width == 2,
              "idasset.formats.tga.memory_explicit_format_ok", "内存来源显式 tga.v1 加载成功");
        if (tga_memory)
        {
            tga_memory.value().reset();
        }
        // BMP 有魔数探测：内存来源无格式键也可识别
        auto bmp_memory = assets.load_memory<Texture>(as_bytes(bmp.data(), bmp.size()));
        Check(static_cast<bool>(bmp_memory) && bmp_memory.value().view().width == 2
                  && bytes_equal(bmp_memory.value().view().texels,
                      { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 10, 20, 30, 255 }),
              "idasset.formats.bmp.memory_probe_ok", "内存来源 BMP 经有界前缀探测识别并解码");
        if (bmp_memory)
        {
            bmp_memory.value().reset();
        }

        // HDR：Rgba16f 线性、半精度实值按容差
        auto loaded_hdr = assets.load<Texture>("img.hdr");
        Check(static_cast<bool>(loaded_hdr), "idasset.formats.hdr.load_ok", "Radiance HDR 加载成功");
        if (loaded_hdr)
        {
            AssetLease<Texture> lease = std::move(loaded_hdr).value();
            const ID::Asset::TextureView& view = lease.view();
            Check(view.width == 2 && view.height == 2
                      && view.pixel_format == ID::Asset::TexturePixelFormat::Rgba16f
                      && view.color_space == ID::Asset::TextureColorSpace::Linear
                      && view.texels.size() == 2u * 2u * 8u,
                  "idasset.formats.hdr.format", "HDR 恒为 Rgba16f + Linear，2x2 共 32 字节像素区");
            bool channels_ok = view.texels.size() == 32;
            for (std::size_t pixel = 0; pixel < 4 && channels_ok; ++pixel)
            {
                const auto* base = view.texels.data() + pixel * 8;
                const std::uint16_t raw_channels[4] = { read_u16_le(base + 0), read_u16_le(base + 2),
                                                        read_u16_le(base + 4), read_u16_le(base + 6) };
                float values[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                for (int channel = 0; channel < 4; ++channel)
                {
                    values[channel] = half_to_float(raw_channels[channel]);
                }
                const bool alpha_ok = near_enough(values[3], 1.0f, 1e-3f);
                if (pixel < 3)
                {
                    const int dominant = static_cast<int>(pixel);
                    channels_ok = alpha_ok && values[dominant] > 0.95f && values[dominant] < 1.1f
                        && near_enough(values[(dominant + 1) % 3], 0.0f, 0.02f)
                        && near_enough(values[(dominant + 2) % 3], 0.0f, 0.02f);
                }
                else
                {
                    channels_ok = alpha_ok && near_enough(values[0], 0.0f, 0.0f)
                        && near_enough(values[1], 0.0f, 0.0f) && near_enough(values[2], 0.0f, 0.0f);
                }
            }
            Check(channels_ok, "idasset.formats.hdr.pixels",
                  "纯红/纯绿/纯蓝/全零四个 RGBE 像素解码为对应通道占优的有限半精度值，alpha 为 1");
            const AssetHandle handle = lease.handle();
            SaveOptions export_options{};
            export_options.format_key = "hdr.v1";
            CheckErrorOf(assets.save_size(handle, export_options), AssetError::UnsupportedOperation,
                         "idasset.formats.hdr.no_encoder", "HDR 没有编码器：写出返回 UnsupportedOperation");
            lease.reset();
            (void)assets.unload(handle);
        }
        CheckErrorOf(assets.load<Texture>("img.hdr", SelectOptions{ .variant = "srgb" }),
                     AssetError::InvalidData,
                     "idasset.formats.hdr.srgb_variant_rejected", "HDR 请求 srgb 变体 → InvalidData（恒为线性色）");

        // PNG / JPEG 也没有编码器（只读）
        auto png_lease = assets.load<Texture>("img.png");
        if (png_lease)
        {
            AssetLease<Texture> lease = std::move(png_lease).value();
            CheckErrorOf(assets.save_size(lease.handle(), SaveOptions{ .format_key = "png.v1" }),
                         AssetError::UnsupportedOperation,
                         "idasset.formats.png.no_encoder", "PNG 只读：写出返回 UnsupportedOperation");
            lease.reset();
        }

        end_session_checked("idasset.formats.tex.session_end");
    }

    // ---- 用例：音频（WAV 非固定 44 字节头） ----

    void CaseAudioWav() noexcept
    {
        const std::string root = TempPath("idasset/formats/wav");
        const std::string pcm8 = build_wav_pcm8_chunked();
        const std::string stereo = build_wav_pcm16_stereo();

        std::string truncated = pcm8;
        truncated.resize(truncated.size() - 2);
        std::string bad_tag;
        {
            std::string body;
            append_riff_pcm_format(body, 2u, 1u, 8000u, 1u, 8u, false);
            append_riff_chunk(body, "data", std::string(2, '\0'));
            bad_tag = wrap_riff(body);
        }
        std::string bad_align;
        {
            std::string body;
            append_riff_pcm_format(body, 1u, 2u, 8000u, 2u, 16u, false);
            append_riff_chunk(body, "data", std::string(4, '\0'));
            bad_align = wrap_riff(body);
        }
        std::string bad_data_size;
        {
            std::string body;
            append_riff_pcm_format(body, 1u, 1u, 8000u, 1u, 8u, false);
            body.append("data", 4);
            append_u32_le(body, 100u);
            append_bytes(body, { 0x00, 0x01 });
            bad_data_size = wrap_riff(body);
        }

        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok =
            write_binary_file(root + "/pcm8.wav", pcm8.data(), pcm8.size())
            && write_binary_file(root + "/stereo.wav", stereo.data(), stereo.size())
            && write_binary_file(root + "/trunc.wav", truncated.data(), truncated.size())
            && write_binary_file(root + "/bad_tag.wav", bad_tag.data(), bad_tag.size())
            && write_binary_file(root + "/bad_align.wav", bad_align.data(), bad_align.size())
            && write_binary_file(root + "/bad_data_size.wav", bad_data_size.data(), bad_data_size.size());
        Check(dirs_ok && fixtures_ok, "idasset.formats.wav.fixtures_written",
              "前置：写入 WAV 夹具（18 字节 fmt、LIST 未知块、奇数 data 补位）与反例");
        Check(pcm8.size() != 44, "idasset.formats.wav.fixture_header_not_44",
              "样本确实不是固定 44 字节头（含 cbSize 与 LIST 块）");

        if (!begin_or_skip("idasset.formats.wav.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.wav.mount_ok", "挂载 WAV 夹具根成功");

        auto loaded8 = assets.load<AudioClip>("pcm8.wav");
        Check(static_cast<bool>(loaded8), "idasset.formats.wav.pcm8_load_ok",
              "8 位单声道 WAV（非固定 44 字节头）按 RIFF 块遍历成功加载");
        if (loaded8)
        {
            AssetLease<AudioClip> lease = std::move(loaded8).value();
            const ID::Asset::AudioClipView& view = lease.view();
            Check(view.sample_rate == 8000u && view.channel_count == 1u && view.frame_count == 3u
                      && view.loop_start_frame == 0u && view.loop_end_frame == 0u
                      && !ID::Asset::audio_clip_has_loop(view)
                      && view.sample_format == ID::Asset::AudioSampleFormat::PcmF32Interleaved,
                  "idasset.formats.wav.pcm8_header",
                  "格式字段与帧数正确（smpl 循环块不解析：循环点保持未设置）");
            Check(view.samples.size() == 3 && near_enough(view.samples[0], -1.0f, 0.0f)
                      && near_enough(view.samples[1], 0.0f, 0.0f)
                      && near_enough(view.samples[2], 127.0f / 128.0f, 0.0f),
                  "idasset.formats.wav.pcm8_samples",
                  "8 位无符号 PCM 按 (v - 128) / 128 归一化：0x00→-1.0、0x80→0.0、0xFF→127/128");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        auto loaded_stereo = assets.load<AudioClip>("stereo.wav");
        Check(static_cast<bool>(loaded_stereo), "idasset.formats.wav.stereo_load_ok", "16 位立体声 WAV 加载成功");
        if (loaded_stereo)
        {
            AssetLease<AudioClip> lease = std::move(loaded_stereo).value();
            const ID::Asset::AudioClipView& view = lease.view();
            Check(view.sample_rate == 44100u && view.channel_count == 2u && view.frame_count == 1u
                      && view.samples.size() == 2 && near_enough(view.samples[0], -1.0f, 0.0f)
                      && near_enough(view.samples[1], 0.5f, 0.0f),
                  "idasset.formats.wav.pcm16_samples",
                  "16 位有符号 PCM 按 v / 32768 归一化为交错 f32：-32768→-1.0、+16384→0.5");

            SaveOptions export_options{};
            export_options.format_key = "wav.v1";
            SavedBytes exported{};
            const bool exported_ok = save_to_memory_checked(assets, lease.handle(), export_options, exported);
            Check(exported_ok && exported.bytes.compare(0, 4, "RIFF") == 0,
                  "idasset.formats.wav.export_ok", "AudioClip 以 wav.v1 写出 IEEE float WAV");
            if (exported_ok)
            {
                auto back = assets.load_memory<AudioClip>(
                    as_bytes(exported.bytes.data(), exported.bytes.size()));
                Check(static_cast<bool>(back), "idasset.formats.wav.reimport_ok",
                      "写出的 WAV 经内存来源（RIFF/WAVE 探测）读回成功");
                if (back)
                {
                    AssetLease<AudioClip> back_lease = std::move(back).value();
                    const ID::Asset::AudioClipView& back_view = back_lease.view();
                    Check(back_view.sample_rate == 44100u && back_view.channel_count == 2u
                              && back_view.frame_count == 1u && back_view.samples.size() == 2
                              && near_enough(back_view.samples[0], -1.0f, 0.0f)
                              && near_enough(back_view.samples[1], 0.5f, 0.0f),
                          "idasset.formats.wav.roundtrip_samples", "WAV 写出再读回的采样值与规格一致");
                    back_lease.reset();
                }
            }
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        CheckErrorOf(assets.load<AudioClip>("trunc.wav"), AssetError::InvalidData,
                     "idasset.formats.wav.truncated", "文件被截短导致 RIFF 块越界 → InvalidData");
        CheckErrorOf(assets.load<AudioClip>("bad_tag.wav"), AssetError::UnsupportedOperation,
                     "idasset.formats.wav.unsupported_encoding", "format tag=2（ADPCM）→ UnsupportedOperation");
        CheckErrorOf(assets.load<AudioClip>("bad_align.wav"), AssetError::InvalidData,
                     "idasset.formats.wav.block_align_mismatch", "block_align 与声道×位宽不符 → InvalidData");
        CheckErrorOf(assets.load<AudioClip>("bad_data_size.wav"), AssetError::InvalidData,
                     "idasset.formats.wav.data_chunk_overrun", "data 块声明长度超出 RIFF 长度 → InvalidData");

        end_session_checked("idasset.formats.wav.session_end");
    }

    // ---- 用例：JSON 文档 ----

    void CaseDocumentJson() noexcept
    {
        const std::string root = TempPath("idasset/formats/json");
        const std::string good = "{\"name\":\"值\",\"n\":1,\"flags\":[true,false,null],\"nested\":{\"a\":\"b\\n\"}}";
        const std::string with_bom = std::string("\xEF\xBB\xBF", 3) + good;
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok =
            write_binary_file(root + "/doc.json", with_bom.data(), with_bom.size())
            && write_binary_file(root + "/bom_only.json", "\xEF\xBB\xBF", 3)
            && write_text_file(root + "/bad_syntax.json", "{\"a\":1,}")
            && write_text_file(root + "/trailing.json", "{\"a\":1} {\"b\":2}")
            && write_binary_file(root + "/bad_utf8.json", "{\"a\":\"\xFF\"}", 9)
            && write_binary_file(root + "/empty.json", nullptr, 0);
        Check(dirs_ok && fixtures_ok, "idasset.formats.json.fixtures_written", "前置：写入 JSON 文档夹具与反例");

        if (!begin_or_skip("idasset.formats.json.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.json.mount_ok", "挂载 JSON 夹具根成功");

        auto loaded = assets.load<Document>("doc.json");
        Check(static_cast<bool>(loaded), "idasset.formats.json.load_ok", "带 BOM 的合法 JSON 文档加载成功");
        if (loaded)
        {
            AssetLease<Document> lease = std::move(loaded).value();
            Check(lease.view().text == std::string_view(good), "idasset.formats.json.text_bom_stripped",
                  "去掉恰好一个首部 BOM 后文本与源文档逐字节一致（含多字节 UTF-8 与转义）");
            SaveOptions export_options{};
            export_options.format_key = "json.v1";
            SavedBytes exported{};
            const bool exported_ok = save_to_memory_checked(assets, lease.handle(), export_options, exported);
            Check(exported_ok && exported.bytes == good, "idasset.formats.json.export_raw",
                  "json.v1 写出把规范载荷文本原样写出");
            if (exported_ok)
            {
                auto back = assets.load_memory<Document>(
                    as_bytes(exported.bytes.data(), exported.bytes.size()));
                Check(static_cast<bool>(back) && back.value().view().text == std::string_view(good),
                      "idasset.formats.json.memory_roundtrip",
                      "内存来源（Document 只有 json.v1 一个可读 codec）读回同一文本");
                if (back)
                {
                    back.value().reset();
                }
            }
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        CheckErrorOf(assets.load<Document>("bom_only.json"), AssetError::InvalidData,
                     "idasset.formats.json.bom_only", "只有 BOM 的输入去掉 BOM 后为空 → InvalidData");
        CheckErrorOf(assets.load<Document>("bad_syntax.json"), AssetError::InvalidData,
                     "idasset.formats.json.bad_syntax", "尾随逗号 JSON → InvalidData");
        CheckErrorOf(assets.load<Document>("trailing.json"), AssetError::InvalidData,
                     "idasset.formats.json.trailing_content", "两个根对象（尾随内容）→ InvalidData");
        CheckErrorOf(assets.load<Document>("bad_utf8.json"), AssetError::InvalidData,
                     "idasset.formats.json.invalid_utf8", "JSON 字符串含非法 UTF-8 字节 → InvalidData");
        CheckErrorOf(assets.load<Document>("empty.json"), AssetError::InvalidData,
                     "idasset.formats.json.empty_input", "0 字节不是合法 JSON → InvalidData");

        end_session_checked("idasset.formats.json.session_end");
    }

    // ---- 用例：CSV / TSV / 数据表 ----

    void CaseDataTableCsvTsv() noexcept
    {
        const std::string root = TempPath("idasset/formats/csv");
        const std::string csv =
            "name,age,score,note,tag\r\n"
            "alice,30,1.5,\"hello, world\",1\r\n"
            "bob,,2.5,plain,\r\n"
            "carol,25,-0.25,\"line\",x\r\n";
        const std::string quoted = "k,v\r\na,\"\"\r\nb,\r\n";
        const std::string tsv = "id\tlabel\tratio\r\n1\talpha\t0.5\r\n2\tbeta\t1.25\r\n";
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok =
            write_text_file(root + "/table.csv", csv)
            && write_text_file(root + "/quoted.csv", quoted)
            && write_text_file(root + "/table.tsv", tsv)
            && write_text_file(root + "/bad_columns.csv", "a,b\r\n1,2,3\r\n")
            && write_text_file(root + "/dup_header.csv", "a,a\r\n1,2\r\n")
            && write_text_file(root + "/empty_header.csv", "a,\r\n1,2\r\n")
            && write_text_file(root + "/unclosed_quote.csv", "a,b\r\n\"x,1\r\n")
            && write_text_file(root + "/quote_in_plain.csv", "a,b\r\nx\"y,1\r\n");
        Check(dirs_ok && fixtures_ok, "idasset.formats.csv.fixtures_written", "前置：写入 CSV/TSV 夹具与反例");

        if (!begin_or_skip("idasset.formats.csv.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.csv.mount_ok", "挂载表格夹具根成功");

        auto loaded = assets.load<DataTable>("table.csv");
        Check(static_cast<bool>(loaded), "idasset.formats.csv.load_ok", "CSV 数据表加载成功");
        if (loaded)
        {
            AssetLease<DataTable> lease = std::move(loaded).value();
            const ID::Asset::DataTableView& view = lease.view();
            Check(view.row_count == 3 && view.columns.size() == 5, "idasset.formats.csv.shape",
                  "5 列 3 行（首条记录为列名，之后每条记录字段数一致）");
            Check(ID::Asset::datatable_column_name(view, 0) == "name"
                      && ID::Asset::datatable_column_name(view, 1) == "age"
                      && ID::Asset::datatable_column_name(view, 2) == "score"
                      && ID::Asset::datatable_column_name(view, 3) == "note"
                      && ID::Asset::datatable_column_name(view, 4) == "tag",
                  "idasset.formats.csv.column_names", "列名按首条记录顺序保留");
            Check(ID::Asset::datatable_column_type(view, 0) == ID::Asset::DataTableColumnType::String
                      && ID::Asset::datatable_column_type(view, 1) == ID::Asset::DataTableColumnType::Int64
                      && ID::Asset::datatable_column_type(view, 2) == ID::Asset::DataTableColumnType::Float64
                      && ID::Asset::datatable_column_type(view, 3) == ID::Asset::DataTableColumnType::String
                      && ID::Asset::datatable_column_type(view, 4) == ID::Asset::DataTableColumnType::String,
                  "idasset.formats.csv.column_types",
                  "按确定规则推断列类型：name=String、age=Int64、score=Float64、note=String、tag=String");

            const std::span<const std::int64_t> ages = ID::Asset::datatable_column_int_values(view, 1);
            const std::span<const double> scores = ID::Asset::datatable_column_float_values(view, 2);
            const bool ages_ok = ages.size() == 3 && ages[0] == 30 && ages[1] == 0 && ages[2] == 25
                && !ID::Asset::datatable_cell_is_null(view, 1, 0)
                && ID::Asset::datatable_cell_is_null(view, 1, 1)
                && !ID::Asset::datatable_cell_is_null(view, 1, 2);
            Check(ages_ok, "idasset.formats.csv.int_column_values",
                  "Int64 列值为 [30, 空值槽写 0, 25]，空值由位图独立表达");
            const bool scores_ok = scores.size() == 3 && scores[0] == 1.5 && scores[1] == 2.5 && scores[2] == -0.25
                && !ID::Asset::datatable_cell_is_null(view, 2, 0)
                && !ID::Asset::datatable_cell_is_null(view, 2, 1) && !ID::Asset::datatable_cell_is_null(view, 2, 2);
            Check(scores_ok, "idasset.formats.csv.float_column_values", "Float64 列值为 [1.5, 2.5, -0.25]");
            Check(ID::Asset::datatable_string_cell(view, 0, 0) == "alice"
                      && ID::Asset::datatable_string_cell(view, 0, 1) == "bob"
                      && ID::Asset::datatable_string_cell(view, 0, 2) == "carol"
                      && ID::Asset::datatable_string_cell(view, 3, 0) == "hello, world"
                      && ID::Asset::datatable_string_cell(view, 3, 1) == "plain"
                      && ID::Asset::datatable_string_cell(view, 3, 2) == "line",
                  "idasset.formats.csv.string_cells",
                  "引号内逗号作为字段内容保留：note[0] == \"hello, world\"，其余字符串单元格一致");
            Check(ID::Asset::datatable_string_cell(view, 4, 0) == "1" && !ID::Asset::datatable_cell_is_null(view, 4, 0)
                      && ID::Asset::datatable_cell_is_null(view, 4, 1)
                      && ID::Asset::datatable_string_cell(view, 4, 2) == "x",
                  "idasset.formats.csv.string_column_with_empty_value",
                  "tag 列含空值 → 推断为 String；空值单元格由位图标记，非空值保留原文本");

            SaveOptions export_options{};
            export_options.format_key = "csv.v1";
            SavedBytes exported{};
            const bool exported_ok = save_to_memory_checked(assets, lease.handle(), export_options, exported);
            Check(exported_ok, "idasset.formats.csv.export_ok", "DataTable 以 csv.v1 导出成功");
            if (exported_ok)
            {
                auto back = assets.load_memory<DataTable>(
                    as_bytes(exported.bytes.data(), exported.bytes.size()),
                    SelectOptions{ .format_key = "csv.v1" });
                bool same = static_cast<bool>(back);
                if (same)
                {
                    AssetLease<DataTable> back_lease = std::move(back).value();
                    const ID::Asset::DataTableView& back_view = back_lease.view();
                    same = back_view.row_count == 3 && back_view.columns.size() == 5
                        && ID::Asset::datatable_column_type(back_view, 1) == ID::Asset::DataTableColumnType::Int64
                        && ID::Asset::datatable_column_type(back_view, 2) == ID::Asset::DataTableColumnType::Float64
                        && ID::Asset::datatable_column_type(back_view, 4) == ID::Asset::DataTableColumnType::String
                        && ID::Asset::datatable_string_cell(back_view, 3, 0) == "hello, world"
                        && ID::Asset::datatable_string_cell(back_view, 4, 0) == "1"
                        && ID::Asset::datatable_cell_is_null(back_view, 1, 1)
                        && ID::Asset::datatable_cell_is_null(back_view, 4, 1)
                        && ID::Asset::datatable_column_int_values(back_view, 1)[0] == 30
                        && ID::Asset::datatable_column_float_values(back_view, 2)[2] == -0.25;
                    back_lease.reset();
                }
                Check(same, "idasset.formats.csv.roundtrip",
                      "CSV 导出再读回保持列类型（数字样式的字符串单元格被加引号）与全部值/空值");
            }
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // 空值与空串区分
        auto quoted_loaded = assets.load<DataTable>("quoted.csv");
        Check(static_cast<bool>(quoted_loaded), "idasset.formats.csv.quoted_load_ok",
              "带引号空串与未加引号空字段的 CSV 加载成功");
        if (quoted_loaded)
        {
            AssetLease<DataTable> lease = std::move(quoted_loaded).value();
            const ID::Asset::DataTableView& view = lease.view();
            Check(view.row_count == 2 && view.columns.size() == 2
                      && ID::Asset::datatable_column_type(view, 1) == ID::Asset::DataTableColumnType::String
                      && !ID::Asset::datatable_cell_is_null(view, 1, 0)
                      && ID::Asset::datatable_string_cell(view, 1, 0).empty()
                      && ID::Asset::datatable_cell_is_null(view, 1, 1),
                  "idasset.formats.csv.null_vs_empty_string",
                  "加引号的空串 \"\" 是非空字符串（cell_is_null=false 且文本为空），未加引号的空字段是空值");
            Check(ID::Asset::datatable_string_cell(view, 0, 0) == "a",
                  "idasset.formats.csv.single_column_values", "首列单元格为 a / b");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // TSV
        auto tsv_loaded = assets.load<DataTable>("table.tsv");
        Check(static_cast<bool>(tsv_loaded), "idasset.formats.tsv.load_ok", "TSV 数据表加载成功");
        if (tsv_loaded)
        {
            AssetLease<DataTable> lease = std::move(tsv_loaded).value();
            const ID::Asset::DataTableView& view = lease.view();
            const std::span<const std::int64_t> ids = ID::Asset::datatable_column_int_values(view, 0);
            const std::span<const double> ratios = ID::Asset::datatable_column_float_values(view, 2);
            Check(view.row_count == 2 && view.columns.size() == 3 && ids.size() == 2 && ids[0] == 1 && ids[1] == 2
                      && ID::Asset::datatable_string_cell(view, 1, 1) == "beta" && ratios.size() == 2
                      && ratios[0] == 0.5 && ratios[1] == 1.25,
                  "idasset.formats.tsv.values",
                  "制表符分隔：id=Int64 [1,2]、label=String、ratio=Float64 [0.5, 1.25]");
            const AssetHandle handle = lease.handle();
            lease.reset();
            (void)assets.unload(handle);
        }

        // 内存来源无格式键：CSV/TSV 两个可读 codec → AmbiguousFormat
        CheckErrorOf(assets.load_memory<DataTable>(as_bytes(csv.data(), csv.size())), AssetError::AmbiguousFormat,
                     "idasset.formats.csv.memory_without_format_key",
                     "内存来源无格式键时 DataTable 有 csv/tsv 两个可读 codec → AmbiguousFormat");

        // 反例
        CheckErrorOf(assets.load<DataTable>("bad_columns.csv"), AssetError::InvalidData,
                     "idasset.formats.csv.field_count_mismatch", "记录字段数与列数不一致 → InvalidData");
        CheckErrorOf(assets.load<DataTable>("dup_header.csv"), AssetError::InvalidData,
                     "idasset.formats.csv.duplicate_column_name", "列名重复 → InvalidData");
        CheckErrorOf(assets.load<DataTable>("empty_header.csv"), AssetError::InvalidData,
                     "idasset.formats.csv.empty_column_name", "列名为空 → InvalidData");
        CheckErrorOf(assets.load<DataTable>("unclosed_quote.csv"), AssetError::InvalidData,
                     "idasset.formats.csv.unclosed_quote", "引号未闭合 → InvalidData");
        CheckErrorOf(assets.load<DataTable>("quote_in_plain.csv"), AssetError::InvalidData,
                     "idasset.formats.csv.quote_in_unquoted_field", "未加引号字段内出现引号 → InvalidData");

        end_session_checked("idasset.formats.csv.session_end");
    }

    // ---- glTF / GLB 辅助与用例 ----

    std::string base64_encode_bytes(const std::string& bytes)
    {
        static const char* const table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve((bytes.size() + 2) / 3 * 4);
        std::size_t index = 0;
        while (index + 3 <= bytes.size())
        {
            const unsigned int value
                = (static_cast<unsigned int>(static_cast<unsigned char>(bytes[index])) << 16)
                | (static_cast<unsigned int>(static_cast<unsigned char>(bytes[index + 1])) << 8)
                | static_cast<unsigned int>(static_cast<unsigned char>(bytes[index + 2]));
            out.push_back(table[(value >> 18) & 63u]);
            out.push_back(table[(value >> 12) & 63u]);
            out.push_back(table[(value >> 6) & 63u]);
            out.push_back(table[value & 63u]);
            index += 3;
        }
        if (index < bytes.size())
        {
            const std::size_t remain = bytes.size() - index;
            unsigned int value = static_cast<unsigned int>(static_cast<unsigned char>(bytes[index])) << 16;
            if (remain == 2)
            {
                value |= static_cast<unsigned int>(static_cast<unsigned char>(bytes[index + 1])) << 8;
            }
            out.push_back(table[(value >> 18) & 63u]);
            out.push_back(table[(value >> 12) & 63u]);
            out.push_back(remain == 2 ? table[(value >> 6) & 63u] : '=');
            out.push_back('=');
        }
        return out;
    }

    std::string data_uri_of(const std::string& bytes)
    {
        return std::string("data:application/octet-stream;base64,") + base64_encode_bytes(bytes);
    }

    std::string build_glb_file(const std::string& json, const std::string& bin)
    {
        std::string json_chunk = json;
        while ((json_chunk.size() % 4u) != 0u)
        {
            json_chunk.push_back(' ');
        }
        std::string bin_chunk = bin;
        while ((bin_chunk.size() % 4u) != 0u)
        {
            bin_chunk.push_back('\0');
        }
        std::string out;
        out.append("glTF", 4);
        append_u32_le(out, 2u);
        append_u32_le(out, static_cast<std::uint32_t>(12u + 8u + json_chunk.size() + 8u + bin_chunk.size()));
        append_u32_le(out, static_cast<std::uint32_t>(json_chunk.size()));
        append_u32_le(out, 0x4E4F534Au);        // "JSON"
        out.append(json_chunk);
        append_u32_le(out, static_cast<std::uint32_t>(bin_chunk.size()));
        append_u32_le(out, 0x004E4942u);        // "BIN\0"
        out.append(bin_chunk);
        return out;
    }

    void patch_u32_le(std::string& bytes, std::size_t offset, std::uint32_t value)
    {
        if (offset + 4 > bytes.size())
        {
            return;
        }
        for (std::size_t index = 0; index < 4; ++index)
        {
            bytes[offset + index] = static_cast<char>((value >> (index * 8u)) & 0xFFu);
        }
    }

    void append_f32_values(std::string& out, std::initializer_list<float> values)
    {
        for (const float value : values)
        {
            append_f32_le(out, value);
        }
    }

    void CaseGltf() noexcept
    {
        const std::string root = TempPath("idasset/formats/gltf");
        const bool dirs_ok = ensure_directory(root + "/ext");

        // 1) 内嵌 data URI：单位三角形 + 材质 + 两节点共享同一网格（实例）
        std::string bin;
        append_f32_values(bin, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f });
        append_u16_le(bin, 0u);
        append_u16_le(bin, 1u);
        append_u16_le(bin, 2u);
        const std::string embedded_json =
            std::string("{\"asset\":{\"version\":\"2.0\"},")
            + "\"buffers\":[{\"byteLength\":42,\"uri\":\"" + data_uri_of(bin) + "\"}],"
            + "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
              "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":6}],"
            + "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
              "{\"bufferView\":1,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}],"
            + "\"materials\":[{\"name\":\"Red\"}],"
            + "\"meshes\":[{\"name\":\"Tri\",\"primitives\":[{\"attributes\":{\"POSITION\":0},"
              "\"indices\":1,\"material\":0}]}],"
            + "\"nodes\":[{\"name\":\"root\",\"mesh\":0,\"children\":[1]},"
              "{\"name\":\"inst\",\"mesh\":0,\"translation\":[1,2,3]}]}";

        // 2) GLB：BIN chunk 提供 POSITION，节点引用同一网格
        std::string glb_bin;
        append_f32_values(glb_bin, { 0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f });
        const std::string glb_json =
            "{\"asset\":{\"version\":\"2.0\"},"
            "\"buffers\":[{\"byteLength\":36}],"
            "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],"
            "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
            "\"meshes\":[{\"name\":\"GlbMesh\",\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
            "\"nodes\":[{\"name\":\"glbnode\",\"mesh\":0}]}";
        const std::string glb = build_glb_file(glb_json, glb_bin);
        std::string glb_bad_length = glb;
        patch_u32_le(glb_bad_length, 8, static_cast<std::uint32_t>(glb.size() + 4u));
        std::string glb_version_one = glb;
        patch_u32_le(glb_version_one, 4, 1u);

        // 3) 稀疏访问器：基础 position 全为 0/哨兵值，稀疏覆盖第 2 个顶点；无索引流由导入层生成
        std::string sparse_bin;
        append_f32_values(sparse_bin,
            { 0.0f, 0.0f, 0.0f, 9.0f, 9.0f, 9.0f, 0.0f, 2.0f, 0.0f });
        sparse_bin.push_back(static_cast<char>(1));     // sparse index 1（单字节）
        while ((sparse_bin.size() % 4u) != 0u)
        {
            sparse_bin.push_back('\0');
        }
        append_f32_values(sparse_bin, { 1.0f, 1.0f, 1.0f });
        const std::string sparse_json =
            std::string("{\"asset\":{\"version\":\"2.0\"},")
            + "\"buffers\":[{\"byteLength\":52,\"uri\":\"" + data_uri_of(sparse_bin) + "\"}],"
            + "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
              "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":1},"
              "{\"buffer\":0,\"byteOffset\":40,\"byteLength\":12}],"
            + "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
              "\"sparse\":{\"count\":1,\"indices\":{\"bufferView\":1,\"componentType\":5121},"
              "\"values\":{\"bufferView\":2}}}],"
            + "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}";
        std::string sparse_bad_bin = sparse_bin;
        sparse_bad_bin[36] = static_cast<char>(5);      // sparse 索引越出 accessor.count
        const std::string sparse_bad_json =
            std::string("{\"asset\":{\"version\":\"2.0\"},")
            + "\"buffers\":[{\"byteLength\":52,\"uri\":\"" + data_uri_of(sparse_bad_bin) + "\"}],"
            + "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
              "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":1},"
              "{\"buffer\":0,\"byteOffset\":40,\"byteLength\":12}],"
            + "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
              "\"sparse\":{\"count\":1,\"indices\":{\"bufferView\":1,\"componentType\":5121},"
              "\"values\":{\"bufferView\":2}}}],"
            + "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}";

        // 4) 多网格：需 variant 或合并格式键
        std::string two_bin;
        append_f32_values(two_bin, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f });
        append_f32_values(two_bin, { 10.0f, 0.0f, 0.0f, 11.0f, 0.0f, 0.0f, 10.0f, 1.0f, 0.0f });
        const std::string two_mesh_json =
            std::string("{\"asset\":{\"version\":\"2.0\"},")
            + "\"buffers\":[{\"byteLength\":72,\"uri\":\"" + data_uri_of(two_bin) + "\"}],"
            + "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
              "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36}],"
            + "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
              "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
            + "\"meshes\":[{\"name\":\"A\",\"primitives\":[{\"attributes\":{\"POSITION\":0}}]},"
              "{\"name\":\"B\",\"primitives\":[{\"attributes\":{\"POSITION\":1}}]}]}";

        // 5) 外链 buffer：挂载目录内相对路径解析
        std::string external_bin;
        append_f32_values(external_bin, { 0.0f, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f, 0.0f, 5.0f, 0.0f });
        const std::string external_json =
            "{\"asset\":{\"version\":\"2.0\"},"
            "\"buffers\":[{\"byteLength\":36,\"uri\":\"geo.bin\"}],"
            "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],"
            "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
            "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}]}";

        // 6) 反例：未知必需扩展、非三角拓扑、版本不支持、非法 JSON
        const std::string required_ext_json =
            "{\"asset\":{\"version\":\"2.0\"},\"extensionsRequired\":[\"KHR_draco_mesh_compression\"]}";
        std::string mode_bin(36, '\0');
        const std::string mode_json =
            std::string("{\"asset\":{\"version\":\"2.0\"},")
            + "\"buffers\":[{\"byteLength\":36,\"uri\":\"" + data_uri_of(mode_bin) + "\"}],"
            + "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],"
            + "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
            + "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"mode\":1}]}]}";
        const std::string version_one_json = "{\"asset\":{\"version\":\"1.0\"}}";
        const std::string malformed_json = "{\"asset\":{\"version\":\"2.0\"}";

        const bool fixtures_ok =
            write_text_file(root + "/scene.gltf", embedded_json)
            && write_text_file(root + "/scene.glb", glb)
            && write_binary_file(root + "/bad_length.glb", glb_bad_length.data(), glb_bad_length.size())
            && write_binary_file(root + "/version_one.glb", glb_version_one.data(), glb_version_one.size())
            && write_text_file(root + "/sparse.gltf", sparse_json)
            && write_text_file(root + "/sparse_bad.gltf", sparse_bad_json)
            && write_text_file(root + "/two.gltf", two_mesh_json)
            && write_text_file(root + "/ext/geo.bin", external_bin)
            && write_text_file(root + "/ext/scene.gltf", external_json)
            && write_text_file(root + "/required_ext.gltf", required_ext_json)
            && write_text_file(root + "/line_mode.gltf", mode_json)
            && write_text_file(root + "/version_one.gltf", version_one_json)
            && write_text_file(root + "/malformed.gltf", malformed_json);
        Check(dirs_ok && fixtures_ok, "idasset.formats.gltf.fixtures_written",
              "前置：写入 glTF/GLB 夹具（内嵌 data URI、GLB、稀疏、多网格、外链与反例）");

        if (!begin_or_skip("idasset.formats.gltf.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.gltf.mount_ok", "挂载 glTF 夹具根成功");

        // 内嵌 data URI：Mesh 与 Model（节点实例）
        auto mesh_loaded = assets.load<Mesh>("scene.gltf");
        Check(static_cast<bool>(mesh_loaded), "idasset.formats.gltf.embedded_mesh_ok",
              "内嵌 data URI glTF 按扩展名加载 Mesh 成功");
        if (mesh_loaded)
        {
            AssetLease<Mesh> lease = std::move(mesh_loaded).value();
            const ID::Asset::MeshView& view = lease.view();
            Check(ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3
                      && !view.indices16.empty() && view.indices32.empty(),
                  "idasset.formats.gltf.embedded_mesh_shape",
                  "3 顶点 / 3 索引（u16 索引流），无额外属性流");
            Check(floats_equal(view.positions,
                      { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f }, 0.0f)
                      && view.bounds.max[0] == 1.0f && view.bounds.max[1] == 1.0f
                      && view.submeshes.size() == 1 && view.material_slots.size() == 1
                      && view.material_name_pool.substr(view.material_slots[0].name_offset,
                          view.material_slots[0].name_length) == "Red",
                  "idasset.formats.gltf.embedded_mesh_values",
                  "positions / AABB / 子网格 / 材质槽名 Red 与源文件一致");
            lease.reset();
        }

        auto model_loaded = assets.load<Model>("scene.gltf");
        Check(static_cast<bool>(model_loaded), "idasset.formats.gltf.embedded_model_ok",
              "同一内嵌 glTF 按 Model 加载成功（节点层次与实例）");
        if (model_loaded)
        {
            AssetLease<Model> lease = std::move(model_loaded).value();
            const ID::Asset::ModelView& view = lease.view();
            bool instance_ok = view.nodes.size() == 2
                && view.nodes[0].parent == ID::Asset::kModelRootParent
                && view.nodes[1].parent == 0;
            if (instance_ok)
            {
                const ID::Asset::ModelNode& root_node = view.nodes[0];
                const ID::Asset::ModelNode& inst_node = view.nodes[1];
                const std::string_view root_name
                    = view.string_pool.substr(root_node.name_offset, root_node.name_length);
                const std::string_view inst_name
                    = view.string_pool.substr(inst_node.name_offset, inst_node.name_length);
                const std::string_view root_key
                    = view.string_pool.substr(root_node.mesh_key_offset, root_node.mesh_key_length);
                const std::string_view inst_key
                    = view.string_pool.substr(inst_node.mesh_key_offset, inst_node.mesh_key_length);
                instance_ok = root_name == "root" && inst_name == "inst"
                    && root_key == "Tri" && inst_key == "Tri"
                    && inst_node.local_matrix[12] == 1.0f && inst_node.local_matrix[13] == 2.0f
                    && inst_node.local_matrix[14] == 3.0f
                    && root_node.material_binding_count == 1 && inst_node.material_binding_count == 1;
                if (instance_ok)
                {
                    const ID::Asset::ModelMaterialBinding& binding = view.material_bindings[1];
                    instance_ok = view.material_bindings[0].name_length == 3
                        && view.string_pool.substr(binding.name_offset, binding.name_length) == "Red";
                }
            }
            Check(instance_ok, "idasset.formats.gltf.model_instances_and_bindings",
                  "两个节点共享网格键 Tri（实例复用）、父子关系与平移矩阵正确、材质绑定 Red 去重保留");
            lease.reset();
        }

        // GLB
        auto glb_mesh = assets.load<Mesh>("scene.glb");
        Check(static_cast<bool>(glb_mesh), "idasset.formats.gltf.glb_mesh_ok",
              "GLB（JSON + BIN chunk）按扩展名加载 Mesh 成功");
        if (glb_mesh)
        {
            AssetLease<Mesh> lease = std::move(glb_mesh).value();
            const ID::Asset::MeshView& view = lease.view();
            Check(ID::Asset::mesh_vertex_count(view) == 3 && view.bounds.max[0] == 2.0f
                      && view.bounds.max[1] == 3.0f && ID::Asset::mesh_index_count(view) == 3,
                  "idasset.formats.gltf.glb_mesh_values",
                  "GLB BIN chunk 顶点数据读入正确，非索引图元生成 3 个索引");
            lease.reset();
        }
        auto glb_model = assets.load<Model>("scene.glb");
        Check(static_cast<bool>(glb_model), "idasset.formats.gltf.glb_model_ok", "同一 GLB 按 Model 加载成功");
        if (glb_model)
        {
            AssetLease<Model> lease = std::move(glb_model).value();
            Check(lease.view().nodes.size() == 1
                      && lease.view().string_pool.substr(lease.view().nodes[0].name_offset,
                          lease.view().nodes[0].name_length) == "glbnode",
                  "idasset.formats.gltf.glb_model_node", "GLB Model 保留节点名 glbnode");
            lease.reset();
        }
        CheckErrorOf(assets.load<Mesh>("bad_length.glb"), AssetError::InvalidData,
                     "idasset.formats.gltf.glb_length_mismatch", "GLB 头声明长度与实际字节数不符 → InvalidData");
        CheckErrorOf(assets.load<Mesh>("version_one.glb"), AssetError::UnsupportedVersion,
                     "idasset.formats.gltf.glb_version_unsupported", "GLB 容器版本 1 → UnsupportedVersion");

        // 稀疏访问器
        auto sparse_mesh = assets.load<Mesh>("sparse.gltf");
        Check(static_cast<bool>(sparse_mesh), "idasset.formats.gltf.sparse_mesh_ok", "稀疏 accessor glTF 加载成功");
        if (sparse_mesh)
        {
            AssetLease<Mesh> lease = std::move(sparse_mesh).value();
            const ID::Asset::MeshView& view = lease.view();
            const bool positions_ok = view.positions.size() == 9
                && view.positions[0] == 0.0f && view.positions[3] == 1.0f && view.positions[4] == 1.0f
                && view.positions[5] == 1.0f && view.positions[7] == 2.0f;
            Check(positions_ok && ID::Asset::mesh_index_count(view) == 3
                      && ID::Asset::mesh_index_at(view, 2) == 2,
                  "idasset.formats.gltf.sparse_override_and_generated_indices",
                  "sparse 覆盖第 1 号顶点的 (x,y,z) 为 (1,1,1)，其余基础值保留；非索引图元生成 [0,1,2]");
            lease.reset();
        }
        CheckErrorOf(assets.load<Mesh>("sparse_bad.gltf"), AssetError::InvalidData,
                     "idasset.formats.gltf.sparse_index_out_of_range",
                     "sparse 索引 5 越出 accessor.count=3 → InvalidData");

        // 多网格选择与合并
        CheckErrorOf(assets.load<Mesh>("two.gltf"), AssetError::InvalidData,
                     "idasset.formats.gltf.multi_mesh_requires_selection",
                     "多网格文件未指定 variant/合并格式 → InvalidData，不静默丢弃其余网格");
        auto select_a = assets.load<Mesh>("two.gltf", ID::Asset::SelectOptions{ .variant = "A" });
        Check(static_cast<bool>(select_a) && select_a.value().view().bounds.max[0] == 1.0f,
              "idasset.formats.gltf.multi_mesh_select_by_name", "variant=A 选中网格 A（AABB 0..1）");
        if (select_a)
        {
            select_a.value().reset();
        }
        auto select_index = assets.load<Mesh>("two.gltf", ID::Asset::SelectOptions{ .variant = "1" });
        Check(static_cast<bool>(select_index) && select_index.value().view().bounds.min[0] == 10.0f,
              "idasset.formats.gltf.multi_mesh_select_by_index", "variant=1 选中网格 B（AABB 10..11）");
        if (select_index)
        {
            select_index.value().reset();
        }
        auto merged = assets.load<Mesh>("two.gltf",
            ID::Asset::SelectOptions{ .format_key = "gltf-merge.v2" });
        Check(static_cast<bool>(merged), "idasset.formats.gltf.multi_mesh_merge_ok",
              "显式 gltf-merge.v2 合并全部网格成功");
        if (merged)
        {
            AssetLease<Mesh> lease = std::move(merged).value();
            const ID::Asset::MeshView& view = lease.view();
            Check(ID::Asset::mesh_vertex_count(view) == 6 && view.submeshes.size() == 2
                      && view.bounds.max[0] == 11.0f,
                  "idasset.formats.gltf.multi_mesh_merge_values",
                  "合并网格含 6 顶点、2 个子网格，AABB 覆盖两个网格（max x=11）");
            lease.reset();
        }
        CheckErrorOf(assets.load<Mesh>("two.gltf", ID::Asset::SelectOptions{ .variant = "missing" }),
                     AssetError::InvalidData,
                     "idasset.formats.gltf.unknown_variant", "variant 未匹配网格名/下标 → InvalidData");

        // 外链 buffer 正反例
        auto external_mesh = assets.load<Mesh>("ext/scene.gltf");
        Check(static_cast<bool>(external_mesh), "idasset.formats.gltf.external_buffer_file_ok",
              "挂载根内相对路径外链 buffer 加载成功");
        if (external_mesh)
        {
            Check(external_mesh.value().view().bounds.max[0] == 4.0f
                      && external_mesh.value().view().bounds.max[1] == 5.0f,
                  "idasset.formats.gltf.external_buffer_values", "外链 geo.bin 顶点数据读入正确");
            external_mesh.value().reset();
        }
        CheckErrorOf(assets.load_memory<Mesh>(
                         as_bytes(external_json.data(), external_json.size()),
                         ID::Asset::SelectOptions{ .format_key = "gltf.v2" }),
                     AssetError::MissingDependency,
                     "idasset.formats.gltf.memory_external_missing",
                     "内存来源无基路径、外链 buffer 不可解析 → MissingDependency");

        // 反例：必需扩展、非三角拓扑、版本、非法 JSON
        CheckErrorOf(assets.load<Model>("required_ext.gltf"), AssetError::UnsupportedOperation,
                     "idasset.formats.gltf.required_extension_rejected",
                     "extensionsRequired 非空（未知必需扩展）→ UnsupportedOperation");
        CheckErrorOf(assets.load<Mesh>("line_mode.gltf"), AssetError::UnsupportedOperation,
                     "idasset.formats.gltf.non_triangle_rejected",
                     "primitive.mode=1（LINES）→ UnsupportedOperation，不静默改拓扑");
        CheckErrorOf(assets.load<Model>("version_one.gltf"), AssetError::UnsupportedVersion,
                     "idasset.formats.gltf.version_one_rejected", "asset.version=1.0 → UnsupportedVersion");
        CheckErrorOf(assets.load<Model>("malformed.gltf"), AssetError::InvalidData,
                     "idasset.formats.gltf.malformed_json_rejected", "截断的 JSON → InvalidData");

        end_session_checked("idasset.formats.gltf.session_end");
    }

    // ---- 默认全部内置类型往返（Blob/Text IDAS 默认；Mesh/Model/Material 默认 IDAS 载荷；媒体按源格式） ----

    void CaseDefaultAllTypesRoundTrip() noexcept
    {
        const std::string root = TempPath("idasset/formats/alltypes");
        const std::string raw_blob("\x00\x01\x7F\x80\xFF", 5);
        const std::string doc_text = "{\"k\":\"v\",\"n\":1}";
        const std::string bmp = build_bmp_24();
        const std::string wav = build_wav_pcm16_stereo();
        const bool dirs_ok = ensure_directory(root + "/models");
        const bool fixtures_ok =
            write_text_file(root + "/models/mesh.obj", obj_mesh_text())
            && write_text_file(root + "/models/mat.mtl", mtl_single_text())
            && write_text_file(root + "/multi.obj", obj_multi_object_text())
            && write_binary_file(root + "/tex.bmp", bmp.data(), bmp.size())
            && write_binary_file(root + "/sound.wav", wav.data(), wav.size())
            && write_text_file(root + "/doc.json", doc_text)
            && write_text_file(root + "/table.csv", "id,name\r\n1,alpha\r\n2,beta\r\n");
        Check(dirs_ok && fixtures_ok, "idasset.formats.alltypes.fixtures_written",
              "前置：写入全部内置类型的源夹具");

        if (!begin_or_skip("idasset.formats.alltypes.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.formats.alltypes.mount_ok", "挂载全类型夹具根成功");

        // Blob / Text：默认格式（SaveOptions.format_key 为空）= IDAS v1
        auto blob_loaded = assets.load_memory<Blob>(as_bytes(raw_blob.data(), raw_blob.size()));
        Check(static_cast<bool>(blob_loaded), "idasset.formats.alltypes.blob_load_ok", "Blob 内存加载成功");
        if (blob_loaded)
        {
            AssetLease<Blob> lease = std::move(blob_loaded).value();
            SaveOptions options{};
            options.revision = 1;
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
            Check(saved_ok && saved.bytes.size() > 64 && saved.bytes.compare(0, 4, "IDAS") == 0,
                  "idasset.formats.alltypes.blob_default_idas_save",
                  "Blob 默认格式键写出 IDAS v1 容器字节");
            if (saved_ok)
            {
                auto back = assets.load_memory<Blob>(as_bytes(saved.bytes.data(), saved.bytes.size()));
                bool same = static_cast<bool>(back) && back.value().view().bytes.size() == raw_blob.size()
                    && std::memcmp(back.value().view().bytes.data(), raw_blob.data(), raw_blob.size()) == 0;
                if (back)
                {
                    back.value().reset();
                }
                Check(same, "idasset.formats.alltypes.blob_default_roundtrip",
                      "Blob 默认 IDAS 字节按魔数读回与原字节逐字节一致");
            }
            lease.reset();
        }

        const std::string text_input = "hello\r\nworld";
        auto text_loaded = assets.load_memory<Text>(as_bytes(text_input.data(), text_input.size()));
        Check(static_cast<bool>(text_loaded), "idasset.formats.alltypes.text_load_ok", "Text 内存加载成功");
        if (text_loaded)
        {
            AssetLease<Text> lease = std::move(text_loaded).value();
            SaveOptions options{};
            options.revision = 2;
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
            Check(saved_ok && saved.bytes.compare(0, 4, "IDAS") == 0,
                  "idasset.formats.alltypes.text_default_idas_save", "Text 默认格式键写出 IDAS v1 容器字节");
            if (saved_ok)
            {
                auto back = assets.load_memory<Text>(as_bytes(saved.bytes.data(), saved.bytes.size()));
                const bool same = static_cast<bool>(back) && back.value().view().text == text_input;
                if (back)
                {
                    back.value().reset();
                }
                Check(same, "idasset.formats.alltypes.text_default_roundtrip",
                      "Text 默认 IDAS 读回保持内容与换行");
            }
            lease.reset();
        }

        // Mesh / Model / Material：公开头声明默认持久格式为 IDAS v1 容器封装 mesh.v1/model.v1/material.v1
        auto mesh_loaded = assets.load<Mesh>("models/mesh.obj");
        Check(static_cast<bool>(mesh_loaded), "idasset.formats.alltypes.mesh_load_ok", "Mesh 源文件加载成功");
        if (mesh_loaded)
        {
            AssetLease<Mesh> lease = std::move(mesh_loaded).value();
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), SaveOptions{}, saved);
            Check(saved_ok && saved.bytes.size() > 64 && saved.bytes.compare(0, 4, "IDAS") == 0,
                  "idasset.formats.alltypes.mesh_default_idas_save",
                  "Mesh 默认格式键（空）按公开头声明写出 IDAS 容器");
            if (saved_ok)
            {
                auto back = assets.load_memory<Mesh>(as_bytes(saved.bytes.data(), saved.bytes.size()));
                const bool same = static_cast<bool>(back)
                    && ID::Asset::mesh_vertex_count(back.value().view()) == 4
                    && ID::Asset::mesh_index_count(back.value().view()) == 6;
                if (back)
                {
                    back.value().reset();
                }
                Check(same, "idasset.formats.alltypes.mesh_default_roundtrip",
                      "Mesh 默认 IDAS 字节按容器标识读回保留顶点/索引数量");
            }
            lease.reset();
        }

        auto model_loaded = assets.load<Model>("multi.obj");
        Check(static_cast<bool>(model_loaded), "idasset.formats.alltypes.model_load_ok", "Model 源文件加载成功");
        if (model_loaded)
        {
            AssetLease<Model> lease = std::move(model_loaded).value();
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), SaveOptions{}, saved);
            Check(saved_ok && saved.bytes.compare(0, 4, "IDAS") == 0,
                  "idasset.formats.alltypes.model_default_idas_save",
                  "Model 默认格式键（空）按公开头声明写出 IDAS 容器");
            if (saved_ok)
            {
                auto back = assets.load_memory<Model>(as_bytes(saved.bytes.data(), saved.bytes.size()));
                const bool same = static_cast<bool>(back) && back.value().view().nodes.size() == 2;
                if (back)
                {
                    back.value().reset();
                }
                Check(same, "idasset.formats.alltypes.model_default_roundtrip",
                      "Model 默认 IDAS 读回保留 2 个节点");
            }
            lease.reset();
        }

        auto material_loaded = assets.load<Material>("models/mat.mtl");
        Check(static_cast<bool>(material_loaded), "idasset.formats.alltypes.material_load_ok",
              "Material 源文件加载成功");
        if (material_loaded)
        {
            AssetLease<Material> lease = std::move(material_loaded).value();
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), SaveOptions{}, saved);
            Check(saved_ok && saved.bytes.compare(0, 4, "IDAS") == 0,
                  "idasset.formats.alltypes.material_default_idas_save",
                  "Material 默认格式键（空）按公开头声明写出 IDAS 容器");
            if (saved_ok)
            {
                auto back = assets.load_memory<Material>(as_bytes(saved.bytes.data(), saved.bytes.size()));
                const bool same = static_cast<bool>(back) && back.value().view().name == "red";
                if (back)
                {
                    back.value().reset();
                }
                Check(same, "idasset.formats.alltypes.material_default_roundtrip",
                      "Material 默认 IDAS 读回保留材质名 red");
            }
            lease.reset();
        }

        // Document / DataTable / Texture / AudioClip：按各类型声明的源/持久格式键往返
        auto doc_loaded = assets.load<Document>("doc.json");
        Check(static_cast<bool>(doc_loaded), "idasset.formats.alltypes.document_load_ok", "Document 加载成功");
        if (doc_loaded)
        {
            AssetLease<Document> lease = std::move(doc_loaded).value();
            SaveOptions options{};
            options.revision = 1;
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
            auto back = saved_ok
                ? assets.load_memory<Document>(as_bytes(saved.bytes.data(), saved.bytes.size()))
                : ID::Asset::Result<AssetLease<Document>>(AssetError::InvalidData);
            const bool same = saved_ok && saved.bytes.size() > 64 && saved.bytes.compare(0, 4, "IDAS") == 0
                && static_cast<bool>(back) && back.value().view().text == doc_text;
            if (back)
            {
                back.value().reset();
            }
            Check(same, "idasset.formats.alltypes.document_roundtrip",
                  "Document 默认格式键（空）写出 IDAS 容器并按魔数读回规范 JSON 文本");
            lease.reset();
        }

        auto table_loaded = assets.load<DataTable>("table.csv");
        Check(static_cast<bool>(table_loaded), "idasset.formats.alltypes.table_load_ok", "DataTable 加载成功");
        if (table_loaded)
        {
            AssetLease<DataTable> lease = std::move(table_loaded).value();
            SaveOptions options{};
            options.revision = 1;
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
            auto back = saved_ok
                ? assets.load_memory<DataTable>(as_bytes(saved.bytes.data(), saved.bytes.size()))
                : ID::Asset::Result<AssetLease<DataTable>>(AssetError::InvalidData);
            const bool same = saved_ok && saved.bytes.size() > 64 && saved.bytes.compare(0, 4, "IDAS") == 0
                && static_cast<bool>(back)
                && back.value().view().row_count == 2 && back.value().view().columns.size() == 2;
            if (back)
            {
                back.value().reset();
            }
            Check(same, "idasset.formats.alltypes.table_roundtrip",
                  "DataTable 默认格式键（空）写出 IDAS 容器并读回保留 2 行 2 列");
            lease.reset();
        }

        auto texture_loaded = assets.load<Texture>("tex.bmp");
        Check(static_cast<bool>(texture_loaded), "idasset.formats.alltypes.texture_load_ok", "Texture 加载成功");
        if (texture_loaded)
        {
            AssetLease<Texture> lease = std::move(texture_loaded).value();
            SaveOptions options{};
            options.revision = 1;
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
            auto back = saved_ok
                ? assets.load_memory<Texture>(as_bytes(saved.bytes.data(), saved.bytes.size()))
                : ID::Asset::Result<AssetLease<Texture>>(AssetError::InvalidData);
            const bool same = saved_ok && saved.bytes.size() > 64 && saved.bytes.compare(0, 4, "IDAS") == 0
                && static_cast<bool>(back)
                && back.value().view().width == 2 && back.value().view().height == 2;
            if (back)
            {
                back.value().reset();
            }
            Check(same, "idasset.formats.alltypes.texture_roundtrip",
                  "Texture 默认格式键（空）写出 IDAS 容器并读回保留 2x2 尺寸");
            lease.reset();
        }

        auto audio_loaded = assets.load<AudioClip>("sound.wav");
        Check(static_cast<bool>(audio_loaded), "idasset.formats.alltypes.audio_load_ok", "AudioClip 加载成功");
        if (audio_loaded)
        {
            AssetLease<AudioClip> lease = std::move(audio_loaded).value();
            SaveOptions options{};
            options.revision = 1;
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
            auto back = saved_ok
                ? assets.load_memory<AudioClip>(as_bytes(saved.bytes.data(), saved.bytes.size()))
                : ID::Asset::Result<AssetLease<AudioClip>>(AssetError::InvalidData);
            const bool same = saved_ok && saved.bytes.size() > 64 && saved.bytes.compare(0, 4, "IDAS") == 0
                && static_cast<bool>(back)
                && back.value().view().sample_rate == 44100u && back.value().view().channel_count == 2u
                && back.value().view().frame_count == 1u;
            if (back)
            {
                back.value().reset();
            }
            Check(same, "idasset.formats.alltypes.audio_roundtrip",
                  "AudioClip 默认格式键（空）写出 IDAS 容器并读回保持 44100Hz 立体声 1 帧");
            lease.reset();
        }

        end_session_checked("idasset.formats.alltypes.session_end");
    }
} // namespace

namespace ID::Bench
{
    void IdAssetFormatsCorrectnessTest() noexcept
    {
        ReportLine(std::string("config (IDAsset formats): 被测对象 = IDPlugin/IDAsset 公开源格式与内置类型"
                   "（ID_ASSET_API_VERSION=") + std::to_string(ID_ASSET_API_VERSION)
                   + "：Mesh/Model/Material/Texture/AudioClip/Document/DataTable + IDAS v1 容器写出与读回）；"
                   "经公开头与 CMake 目标 IDAsset 消费，夹具全部运行时生成于构建临时目录");
        ReportLine("config (IDAsset formats): 覆盖 = OBJ/MTL（外链相对路径、材质槽、多对象拒绝与 merge、Model 节点、"
                   "无后缀 probe、有后缀长注释与首行 vp 交解析器、扩展名正确损坏交解析器）"
                   " + STL（ASCII / solid 与非 solid 头二进制 / 有后缀长 solid 名交解析器 / 前缀与已知总长判别 /"
                   "未知数据与长度不符无关二进制 UnknownFormat / 84 字节边界实际解析语义 / 扩展名正确损坏交解析器 /"
                   "真实双匹配 AmbiguousFormat / 显式格式优先与错数据不兜底 / 长度不符 / 非有限）"
                   " + glTF/GLB（data URI 内嵌、GLB BIN chunk、稀疏访问器、多网格 variant/merge、节点实例、"
                   "外链 buffer 与必需扩展/版本/非法 JSON 反例）"
                   " + Mesh/Model/Material 的 IDAS 往返（确定性、revision、独立 CRC、损坏与截短）"
                   " + 默认全部内置类型往返（Blob/Text/Document/DataTable/Texture/AudioClip 默认 IDAS；"
                   "Mesh/Model/Material 默认 IDAS 载荷）"
                   " + PNG/JPEG/BMP/TGA/HDR（像素实值与导出往返、无编码器）"
                   " + WAV 非固定 44 字节头（8/16 位实值与反例） + JSON 文档 + CSV/TSV 列类型推断与空值语义");
        ReportLine("config (IDAsset formats): 未落地能力（FBX/PLY、压缩纹理、HDR 写出、压缩音频等）不设用例、"
                   "不记 Skip/Uncovered");

        CaseObjAndMtl();
        CaseModelAndMultiObject();
        CaseStl();
        CaseGltf();
        CaseIdasRoundTrip();
        CaseDefaultAllTypesRoundTrip();
        CaseTextureFormats();
        CaseAudioWav();
        CaseDocumentJson();
        CaseDataTableCsvTsv();
    }
} // namespace ID::Bench
