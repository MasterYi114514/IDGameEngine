#include "benchmark_idasset.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>

#include "IDAsset.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "IDAsset/Types/Text.hpp"
#include "IDLog.hpp"
#include "benchmark_support.hpp"
#include "idasset/idasset_probe_abi.hpp"
#include "idasset/idasset_test_support.hpp"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#endif

/**
 *  IDAsset 正确性用例（P0）。
 *
 *  契约来源：`IDPlugin/IDAsset/include` 下的公开头与 `README.md`（接口版本以 `IDAssetCore.hpp` 的
 *  `ID_ASSET_API_VERSION` 宏为准，报告 config 行输出该宏的真实取值）。
 *  覆盖：
 *  - 生命周期四入口与 IDLog 生命周期归属、last_error 线程本地；Draining 期间 Busy/查询/重试关停；
 *  - Manager 未初始化错误、configure 校验与失败不改写、start 冻结、mount 语法/数量/根不存在/非目录；
 *  - 相对路径策略负例（空/绝对/盘符/ADS/`.`/`..`/空组件/尾部点空格/NUL/过长）、缺文件/目录/中间段是文件；
 *  - Blob 原样字节（内存与文件，含 NUL/非法 UTF-8/BOM/CRLF/空输入/不按扩展名）；
 *  - Text 严格 UTF-8、单个首部 BOM 去除、换行保留、嵌入 NUL、空输入；非法 UTF-8 类别逐项负例；
 *  - 预算上限（单次/驻留）、LoadOptions、失败不留半成品（槽与预算回滚）；
 *  - 句柄位编码/默认无效、contains/is_ready/acquire/unload/clear、类型不匹配先于存活检查、重复释放；
 *  - 租约只移、移动清除源、clone 固定修订、reset、跨线程析构；
 *  - 容量/代数耗尽与重启下界在独立子进程取证（`--idasset-child=<case>`），按退出码与落盘捕获内容判定；
 *  - 共享拓扑（仅 `BENCHMARK_IDASSET_SHARED=1`）：比较 EXE 与两个夹具 DLL 的 `&AssetManager::instance()`
 *    地址，EXE 侧 `load` 取得真实句柄后由两个 DLL 经 `acquire<Blob/Text>` 比较内容；STATIC 只 Skip 跨库项。
 *
 *  纪律：
 *  - 每个用例自包含：先结束残留会话再建立干净会话，租约在局部作用域内释放，失败用 `Check` 收集不终止进程；
 *  - 会写 IDLog 终端日志的入口（init / Draining 中的 shutdown）只在 StdoutRedirect 窗口内调用，窗口内不产生
 *    本设施输出；重定向不可用（非 Windows）时对应用例记 Skip（环境不适用）；
 *  - 跨库获取只经公开接口 `acquire`，不从 raw 位伪造句柄；句柄按值传递的是 8 字节平凡 POD（允许的测试 ABI）。
 */

static_assert(sizeof(ID::Asset::AssetHandle) == 8, "公开契约：AssetHandle 必须恰好 8 字节");
static_assert(std::is_trivially_copyable_v<ID::Asset::AssetHandle>, "公开契约：AssetHandle 必须可平凡复制");
static_assert(sizeof(ID::Asset::BlobView) == sizeof(std::span<const std::byte>), "公开契约：BlobView 只含字节范围");

namespace
{
    namespace IdAssetTest = ID::Bench::IdAssetTest;

    using ID::Asset::AssetError;
    using ID::Asset::AssetHandle;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::AssetType;
    using ID::Asset::Blob;
    using ID::Asset::LoadOptions;
    using ID::Asset::ManagerConfig;
    using ID::Asset::Text;
    using ID::Bench::Check;
    using ID::Bench::ReportLine;
    using ID::Bench::Skip;
    using ID::Bench::TempPath;
    using ID::Bench::Uncovered;

    constexpr const char* kRedirectUnavailable =
        "环境不适用：StdoutRedirect 无法建立（非 Windows 平台未实现），生命周期入口的 IDLog 终端日志无法与报告输出分离";

    /**
     *  @brief 建立干净会话；失败时按原因记 Skip 或 Check 并返回 false
     */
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

    std::span<const std::byte> as_bytes(const void* data, std::size_t size) noexcept
    {
        if (size == 0)
        {
            return std::span<const std::byte>();
        }
        return std::span<const std::byte>(static_cast<const std::byte*>(data), size);
    }

    std::string make_string(std::initializer_list<int> bytes)
    {
        std::string out;
        out.reserve(bytes.size());
        for (const int value : bytes)
        {
            out.push_back(static_cast<char>(static_cast<unsigned int>(value) & 0xFFu));
        }
        return out;
    }

    template <typename T>
    void CheckErrorOf(const ID::Asset::Result<T>& result, AssetError expected,
                      const char* name, const char* detail) noexcept
    {
        Check(!result && result.error() == expected, name,
              std::string(detail) + "；期望 " + ID::Asset::asset_error_name(expected) + "，实际 "
                  + ID::Asset::asset_error_name(result.error()));
    }

    struct ContentResult
    {
        bool        ok      = false;
        AssetError  error   = AssetError::None;
        std::string bytes;          // 视图字节（二进制安全）
    };

    ContentResult load_blob_memory_released(AssetManager& assets, const void* data, std::size_t size) noexcept
    {
        ContentResult out{};
        auto loaded = assets.load_memory<Blob>(as_bytes(data, size));
        if (!loaded)
        {
            out.error = loaded.error();
            return out;
        }
        AssetLease<Blob> lease = std::move(loaded).value();
        const std::span<const std::byte> view = lease.view().bytes;
        out.bytes.resize(view.size());
        if (!view.empty())
        {
            std::memcpy(out.bytes.data(), view.data(), view.size());
        }
        const AssetHandle handle = lease.handle();
        lease.reset();
        out.ok = static_cast<bool>(assets.unload(handle));
        return out;
    }

    ContentResult load_text_memory_released(AssetManager& assets, const void* data, std::size_t size) noexcept
    {
        ContentResult out{};
        auto loaded = assets.load_memory<Text>(as_bytes(data, size));
        if (!loaded)
        {
            out.error = loaded.error();
            return out;
        }
        AssetLease<Text> lease = std::move(loaded).value();
        const std::string_view view = lease.view().text;
        if (!view.empty())
        {
            out.bytes.assign(view.data(), view.size());
        }
        const AssetHandle handle = lease.handle();
        lease.reset();
        out.ok = static_cast<bool>(assets.unload(handle));
        return out;
    }

    ContentResult load_blob_file_released(AssetManager& assets, std::string_view relative_path) noexcept
    {
        ContentResult out{};
        auto loaded = assets.load<Blob>(relative_path);
        if (!loaded)
        {
            out.error = loaded.error();
            return out;
        }
        AssetLease<Blob> lease = std::move(loaded).value();
        const std::span<const std::byte> view = lease.view().bytes;
        out.bytes.resize(view.size());
        if (!view.empty())
        {
            std::memcpy(out.bytes.data(), view.data(), view.size());
        }
        const AssetHandle handle = lease.handle();
        lease.reset();
        out.ok = static_cast<bool>(assets.unload(handle));
        return out;
    }

    ContentResult load_text_file_released(AssetManager& assets, std::string_view relative_path) noexcept
    {
        ContentResult out{};
        auto loaded = assets.load<Text>(relative_path);
        if (!loaded)
        {
            out.error = loaded.error();
            return out;
        }
        AssetLease<Text> lease = std::move(loaded).value();
        const std::string_view view = lease.view().text;
        if (!view.empty())
        {
            out.bytes.assign(view.data(), view.size());
        }
        const AssetHandle handle = lease.handle();
        lease.reset();
        out.ok = static_cast<bool>(assets.unload(handle));
        return out;
    }

    struct LiveLoad
    {
        bool            ok      = false;
        AssetError      error   = AssetError::None;
        AssetHandle     handle{};
    };

    // 加载并释放初始租约，但保留槽位存活（驻留字节仍记账），用于预算/容量累积场景
    LiveLoad load_blob_keep_slot_released(AssetManager& assets, const void* data, std::size_t size,
                                          LoadOptions options = {}) noexcept
    {
        LiveLoad out{};
        auto loaded = assets.load_memory<Blob>(as_bytes(data, size), options);
        if (!loaded)
        {
            out.error = loaded.error();
            return out;
        }
        AssetLease<Blob> lease = std::move(loaded).value();
        out.handle = lease.handle();
        lease.reset();
        out.ok = true;
        return out;
    }

    LiveLoad load_text_keep_slot_released(AssetManager& assets, const void* data, std::size_t size,
                                          LoadOptions options = {}) noexcept
    {
        LiveLoad out{};
        auto loaded = assets.load_memory<Text>(as_bytes(data, size), options);
        if (!loaded)
        {
            out.error = loaded.error();
            return out;
        }
        AssetLease<Text> lease = std::move(loaded).value();
        out.handle = lease.handle();
        lease.reset();
        out.ok = true;
        return out;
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

    std::string read_text_file(const std::string& path) noexcept
    {
        std::ifstream stream(path, std::ios::binary);
        if (!stream.is_open())
        {
            return std::string();
        }
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }

    // ---- 子进程隔离（耗尽/代数类场景） ----

    struct ChildOutcome
    {
        bool            spawned     = false;
        bool            timed_out   = false;
        unsigned long   exit_code   = 0;
    };

#if defined(_WIN32)
    ChildOutcome run_child_case(const std::string& case_name, const std::string& capture_path) noexcept
    {
        ChildOutcome outcome;

        char exe_path[MAX_PATH] = {};
        const DWORD exe_length = ::GetModuleFileNameA(nullptr, exe_path, sizeof(exe_path));
        if (exe_length == 0 || exe_length >= sizeof(exe_path))
        {
            return outcome;
        }

        SECURITY_ATTRIBUTES security{};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;

        HANDLE output_handle = ::CreateFileA(capture_path.c_str(), GENERIC_WRITE,
                                             FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output_handle == INVALID_HANDLE_VALUE)
        {
            return outcome;
        }

        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = output_handle;
        startup.hStdError = output_handle;
        startup.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);

        const std::string argument = std::string("\"--idasset-child=") + case_name + "\"";
        std::string command_line = std::string("\"") + exe_path + "\" " + argument;

        PROCESS_INFORMATION process{};
        std::fflush(stdout);
        const BOOL created = ::CreateProcessA(nullptr, command_line.data(), nullptr, nullptr, TRUE, 0,
                                              nullptr, nullptr, &startup, &process);
        ::CloseHandle(output_handle);
        if (created == FALSE)
        {
            return outcome;
        }
        outcome.spawned = true;

        if (::WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0)
        {
            DWORD exit_code = 0;
            if (::GetExitCodeProcess(process.hProcess, &exit_code) != FALSE)
            {
                outcome.exit_code = static_cast<unsigned long>(exit_code);
            }
        }
        else
        {
            outcome.timed_out = true;
            ::TerminateProcess(process.hProcess, 1);
            ::WaitForSingleObject(process.hProcess, 5000);
        }

        ::CloseHandle(process.hThread);
        ::CloseHandle(process.hProcess);
        return outcome;
    }
#else
    ChildOutcome run_child_case(const std::string& case_name, const std::string& capture_path) noexcept
    {
        (void)case_name;
        (void)capture_path;
        return ChildOutcome{};
    }
#endif

    // ---- 生命周期用例 ----

    bool can_create_idlog_logger() noexcept
    {
        const ID::Log::LoggerHandle handle = ::ID::Log::create_logger("idasset-bench-probe");
        const bool valid = handle.is_valid();
        if (valid)
        {
            ::ID::Log::destroy_logger(handle);
        }
        return valid;
    }

    void CaseShutdownWhileUninitialized() noexcept
    {
        (void)ID::Asset::shutdown();
        const bool shutdown_ok = ID::Asset::shutdown();
        Check(shutdown_ok && !ID::Asset::is_initialized(),
              "idasset.lifecycle.shutdown_while_uninitialized",
              "公开契约：本就未初始化时 shutdown() 返回 true，且 is_initialized() 保持 false");
    }

    void CaseInitAndShutdown() noexcept
    {
        bool ignored = false;
        (void)IdAssetTest::quiet_shutdown(ignored);
        ::ID::Log::shutdown();

        bool init_result = false;
        if (!IdAssetTest::quiet_init(init_result))
        {
            Skip("idasset.lifecycle.init_and_shutdown", kRedirectUnavailable);
            return;
        }
        Check(init_result, "idasset.lifecycle.init_returns_true",
              init_result ? std::string("公开契约：未初始化时 init() 成功返回 true")
                          : IdAssetTest::with_last_error("init() 返回 false"));
        Check(ID::Asset::is_initialized(), "idasset.lifecycle.is_initialized_after_init",
              "公开契约：init() 成功后 is_initialized() 为 true");

        bool second_init = false;
        if (!IdAssetTest::quiet_init(second_init))
        {
            Skip("idasset.lifecycle.init_idempotent", kRedirectUnavailable);
        }
        else
        {
            const bool init_idempotent_ok = second_init && ID::Asset::is_initialized();
            Check(init_idempotent_ok, "idasset.lifecycle.init_idempotent",
                  init_idempotent_ok
                      ? std::string("公开契约：已初始化时再次 init() 返回 true 且保持已初始化")
                      : IdAssetTest::with_last_error("再次 init() 失败或状态丢失"));
        }

        Check(can_create_idlog_logger(), "idasset.lifecycle.init_initializes_idlog",
              "公开契约：init() 先调 ::ID::Log::init()，成功后应可创建日志器");

        const char* const text = ID::Asset::last_error();
        Check(text != nullptr && text[0] == '\0', "idasset.lifecycle.last_error_unchanged_on_success",
              "公开契约：last_error() 成功不清空——本进程没有失败记录，成功后仍为空串");

        bool shutdown_ok = false;
        if (!IdAssetTest::quiet_shutdown(shutdown_ok))
        {
            Skip("idasset.lifecycle.shutdown_returns_true", kRedirectUnavailable);
            return;
        }
        Check(shutdown_ok, "idasset.lifecycle.shutdown_returns_true", "公开契约：已初始化时 shutdown() 返回 true");
        Check(!ID::Asset::is_initialized(), "idasset.lifecycle.uninitialized_after_shutdown",
              "公开契约：shutdown() 完成后 is_initialized() 为 false");
        Check(can_create_idlog_logger(), "idasset.lifecycle.shutdown_keeps_idlog_initialized",
              "公开契约：shutdown() 不调用 ::ID::Log::shutdown()，IDLog 生命周期属于上层");

        bool second_shutdown = false;
        if (!IdAssetTest::quiet_shutdown(second_shutdown))
        {
            Skip("idasset.lifecycle.shutdown_idempotent", kRedirectUnavailable);
        }
        else
        {
            Check(second_shutdown && !ID::Asset::is_initialized(), "idasset.lifecycle.shutdown_idempotent",
                  "公开契约：重复 shutdown() 返回 true 且保持未初始化");
        }

        ::ID::Log::shutdown();
    }

    void CaseRestartAfterShutdown() noexcept
    {
        bool ignored = false;
        (void)IdAssetTest::quiet_shutdown(ignored);
        ::ID::Log::shutdown();

        bool first_init = false;
        if (!IdAssetTest::quiet_init(first_init))
        {
            Skip("idasset.lifecycle.restart_after_shutdown", kRedirectUnavailable);
            return;
        }
        const bool restart_first_init_ok = first_init && ID::Asset::is_initialized();
        Check(restart_first_init_ok, "idasset.lifecycle.restart_first_init",
              restart_first_init_ok ? std::string("前置：首次 init() 返回 true 且进入已初始化")
                                    : IdAssetTest::with_last_error("首次 init() 失败"));

        bool first_shutdown = false;
        const bool redirected = IdAssetTest::quiet_shutdown(first_shutdown);
        const bool restart_first_shutdown_ok = first_shutdown && !ID::Asset::is_initialized();
        Check(restart_first_shutdown_ok, "idasset.lifecycle.restart_first_shutdown",
              restart_first_shutdown_ok ? std::string("前置：shutdown() 返回 true 且回到未初始化")
                                        : IdAssetTest::with_last_error("shutdown() 未完成关闭"));
        if (!redirected)
        {
            return;
        }

        ::ID::Log::shutdown();
        bool second_init = false;
        if (!IdAssetTest::quiet_init(second_init))
        {
            Skip("idasset.lifecycle.reinit_after_shutdown", kRedirectUnavailable);
            ::ID::Log::shutdown();
            return;
        }
        const bool reinit_ok = second_init && ID::Asset::is_initialized();
        Check(reinit_ok, "idasset.lifecycle.reinit_after_shutdown",
              reinit_ok
                  ? std::string("公开契约：shutdown() 之后可重新 init()；IDLog 已由上层关闭时 init() 仍先调 "
                                "::ID::Log::init() 恢复")
                  : IdAssetTest::with_last_error("重新 init() 失败"));

        bool second_shutdown = false;
        (void)IdAssetTest::quiet_shutdown(second_shutdown);
        const bool reinit_shutdown_ok = second_shutdown && !ID::Asset::is_initialized();
        Check(reinit_shutdown_ok, "idasset.lifecycle.reinit_shutdown",
              reinit_shutdown_ok ? std::string("重新 init 后的 shutdown() 返回 true 且回到未初始化")
                                 : IdAssetTest::with_last_error("重新 init 后的 shutdown() 未完成关闭"));
        ::ID::Log::shutdown();
    }

    void CaseLastErrorThreadLocal() noexcept
    {
        const char* const main_text = ID::Asset::last_error();
        Check(main_text != nullptr, "idasset.lifecycle.last_error_returns_pointer",
              "公开契约：last_error() 返回线程本地缓冲指针，不得为 nullptr");

        bool worker_is_empty = false;
        bool worker_has_own_buffer = false;
        std::thread worker([&]() noexcept
        {
            const char* const worker_text = ID::Asset::last_error();
            worker_is_empty = (worker_text != nullptr && worker_text[0] == '\0');
            worker_has_own_buffer = (worker_text != main_text);
        });
        worker.join();

        Check(worker_is_empty, "idasset.lifecycle.last_error_thread_local_empty",
              "公开契约：last_error() 线程本地且初始为空串——新线程读到空串");
        Check(worker_has_own_buffer, "idasset.lifecycle.last_error_thread_local_pointer",
              "公开契约：last_error() 线程本地——另一线程返回的缓冲地址与本线程不同");
    }

    void CaseManagerBeforeInit() noexcept
    {
        bool ignored = false;
        (void)IdAssetTest::quiet_shutdown(ignored);
        AssetManager& assets = AssetManager::instance();

        Check(!ID::Asset::is_initialized(), "idasset.preinit.uninitialized",
              "前置：完成 shutdown 后 is_initialized() 为 false");
        Check(&assets == &AssetManager::instance(), "idasset.manager.instance_stable",
              "契约：instance() 返回同一实例（地址稳定）");

        CheckErrorOf(assets.configure(ManagerConfig{}), AssetError::NotInitialized,
                     "idasset.preinit.configure_not_initialized", "未初始化时 configure() 返回 NotInitialized");
        CheckErrorOf(assets.mount("C:/"), AssetError::NotInitialized,
                     "idasset.preinit.mount_not_initialized", "未初始化时 mount() 返回 NotInitialized");
        CheckErrorOf(assets.start(), AssetError::NotInitialized,
                     "idasset.preinit.start_not_initialized", "未初始化时 start() 返回 NotInitialized");
        CheckErrorOf(assets.load_memory<Blob>(std::span<const std::byte>()), AssetError::NotInitialized,
                     "idasset.preinit.load_memory_not_initialized", "未初始化时 load_memory() 返回 NotInitialized");
        CheckErrorOf(assets.load<Blob>("any.txt"), AssetError::NotInitialized,
                     "idasset.preinit.load_file_not_initialized", "未初始化时 load() 返回 NotInitialized");
        CheckErrorOf(assets.acquire<Blob>(AssetHandle{}), AssetError::NotInitialized,
                     "idasset.preinit.acquire_not_initialized", "未初始化时 acquire() 返回 NotInitialized");
        CheckErrorOf(assets.unload(AssetHandle{}), AssetError::NotInitialized,
                     "idasset.preinit.unload_not_initialized", "未初始化时 unload() 返回 NotInitialized");
        CheckErrorOf(assets.clear(), AssetError::NotInitialized,
                     "idasset.preinit.clear_not_initialized", "未初始化时 clear() 返回 NotInitialized");
        Check(!assets.contains(AssetHandle{}), "idasset.preinit.contains_false",
              "未初始化时 contains() 返回 false");
        Check(!assets.is_ready(AssetHandle{}), "idasset.preinit.is_ready_false",
              "未初始化时 is_ready() 返回 false");

        // 默认无效句柄的解码字段（Common::Handle 全 1 位型）
        const AssetHandle invalid{};
        Check(!invalid.is_valid() && ID::Asset::type_of(invalid) == 0xFFFu
                  && ID::Asset::slot_of(invalid) == 0x00FFFFFFu
                  && ID::Asset::generation_of(invalid) == 0x0FFFFFFFu,
              "idasset.handle.default_invalid_bits",
              "契约：默认构造句柄为全 1 无效哨兵（type=0xFFF、slot=0xFFFFFF、generation=0x0FFFFFFF）");
    }

    void CaseConfigureValidation() noexcept
    {
        AssetManager& assets = AssetManager::instance();

        // 子会话 A：非法配置不改变既有配置（失败后用加载验证原单次字节上限仍生效）
        if (begin_or_skip("idasset.configure.session_a"))
        {
            ManagerConfig config{};
            config.max_source_bytes = 64;
            Check(static_cast<bool>(assets.configure(config)), "idasset.configure.valid_tight_ok",
                  "configure(max_source_bytes=64) 返回成功");

            ManagerConfig invalid_slots{};
            invalid_slots.max_slots_per_type = 16777217u;
            CheckErrorOf(assets.configure(invalid_slots), AssetError::InvalidData,
                         "idasset.configure.slots_above_limit_invalid",
                         "max_slots_per_type = 16,777,217 超过编码上限 16,777,216 → InvalidData");

            ManagerConfig invalid_generation{};
            invalid_generation.max_generation = 268435456u;
            CheckErrorOf(assets.configure(invalid_generation), AssetError::InvalidData,
                         "idasset.configure.generation_above_limit_invalid",
                         "max_generation = 268,435,456 超过编码上限 268,435,455 → InvalidData");

            std::byte payload[65] = {};
            const ContentResult over = load_blob_memory_released(assets, payload, 65);
            Check(!over.ok && over.error == AssetError::OutOfBudget,
                  "idasset.configure.failed_configure_keeps_previous_limits",
                  "两次失败的 configure 不得改写先前生效的单次上限：65 字节仍应 OutOfBudget（上限 64）");
            end_session_checked("idasset.configure.session_a_end");
        }

        // 子会话 B：编码上限取值可接受、0 字段重置默认、start 后 configure/mount 返回 Busy、start 幂等
        if (begin_or_skip("idasset.configure.session_b"))
        {
            ManagerConfig max_values{};
            max_values.max_slots_per_type = 16777216u;
            max_values.max_generation = 268435455u;
            max_values.max_source_bytes = 1024;
            max_values.max_resident_bytes = 4096;
            Check(static_cast<bool>(assets.configure(max_values)), "idasset.configure.encoding_max_accepted",
                  "configure 接受编码上限值（16,777,216 槽 / 268,435,455 代）且不预分配");

            Check(static_cast<bool>(assets.configure(ManagerConfig{})), "idasset.configure.zero_resets_defaults",
                  "configure 用 0 字段整体覆盖回默认上限");

            Check(static_cast<bool>(assets.start()), "idasset.configure.start_ok", "start() 冻结配置返回成功");
            CheckErrorOf(assets.configure(ManagerConfig{}), AssetError::Busy,
                         "idasset.configure.after_start_busy", "start 之后 configure() 返回 Busy");
            const std::string root = TempPath("idasset/configure/mount_after_start");
            Check(ensure_directory(root), "idasset.configure.fixture_dir",
                  "前置：创建挂载根测试目录成功");
            CheckErrorOf(assets.mount(root), AssetError::Busy,
                         "idasset.configure.mount_after_start_busy", "start 之后 mount() 返回 Busy");
            Check(static_cast<bool>(assets.start()), "idasset.configure.start_idempotent",
                  "已冻结时再次 start() 幂等返回成功");
            end_session_checked("idasset.configure.session_b_end");
        }
    }

    void CaseMountPolicy() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        if (!begin_or_skip("idasset.mount.session"))
        {
            return;
        }

        CheckErrorOf(assets.mount("relative/root"), AssetError::InvalidData,
                     "idasset.mount.relative_rejected", "相对路径不是绝对根 → InvalidData");
        CheckErrorOf(assets.mount(std::string_view()), AssetError::InvalidData,
                     "idasset.mount.empty_rejected", "空挂载根 → InvalidData");

        std::string nul_root("C:/tmp");
        nul_root.push_back('\0');
        nul_root += "x";
        CheckErrorOf(assets.mount(std::string_view(nul_root.data(), nul_root.size())), AssetError::InvalidData,
                     "idasset.mount.nul_rejected", "含 NUL 的挂载根 → InvalidData");

        std::string long_root = "C:/";
        long_root.append(1021, 'a');
        CheckErrorOf(assets.mount(long_root), AssetError::InvalidData,
                     "idasset.mount.too_long_rejected", "长度（含 NUL）达到 1024 字节 → InvalidData");

        const std::string root = TempPath("idasset/mount/roots");
        const std::string missing = TempPath("idasset/mount/not-exists");
        const std::string file_path = root + "/not_a_directory.txt";
        Check(ensure_directory(root), "idasset.mount.fixture_root_created", "前置：创建挂载根夹具目录");
        const std::string file_content = "file";
        Check(write_binary_file(file_path, file_content.data(), file_content.size()),
              "idasset.mount.fixture_file_created", "前置：创建非目录文件夹具");

        CheckErrorOf(assets.mount(missing), AssetError::IoError,
                     "idasset.mount.missing_root_io_error", "不存在的绝对目录 → IoError");
        CheckErrorOf(assets.mount(file_path), AssetError::IoError,
                     "idasset.mount.file_root_io_error", "绝对路径指向文件而不是目录 → IoError");

        bool all_accepted = true;
        for (int index = 0; index < 8; ++index)
        {
            const std::string sub = root + "/r" + std::to_string(index);
            if (!ensure_directory(sub) || !assets.mount(sub))
            {
                all_accepted = false;
                break;
            }
        }
        Check(all_accepted, "idasset.mount.eight_roots_accepted", "挂载 8 个已存在目录全部成功");

        const std::string ninth = root + "/r8";
        (void)ensure_directory(ninth);
        CheckErrorOf(assets.mount(ninth), AssetError::CapacityExceeded,
                     "idasset.mount.ninth_root_capacity_exceeded", "第 9 个挂载根 → CapacityExceeded");

        Check(static_cast<bool>(assets.start()), "idasset.mount.start_ok", "start() 冻结挂载配置成功");
        const std::string after_start = root + "/after";
        (void)ensure_directory(after_start);
        CheckErrorOf(assets.mount(after_start), AssetError::Busy,
                     "idasset.mount.after_start_busy", "start 之后 mount() 返回 Busy");
        end_session_checked("idasset.mount.session_end");
    }

    void CaseLoadPathPolicy() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        const std::string root = TempPath("idasset/path/root");
        const std::string sub = root + "/sub";
        Check(ensure_directory(sub), "idasset.path.fixture_root_created", "前置：创建路径策略夹具目录");
        const std::string ok_content = "ok";
        const std::string inner_content = "inner";
        Check(write_binary_file(root + "/ok.txt", ok_content.data(), ok_content.size()), "idasset.path.fixture_ok",
              "前置：写入 ok.txt");
        Check(write_binary_file(sub + "/inner.txt", inner_content.data(), inner_content.size()),
              "idasset.path.fixture_inner", "前置：写入 sub/inner.txt");
        Check(write_binary_file(root + "/empty.bin", nullptr, 0), "idasset.path.fixture_empty",
              "前置：写入空文件 empty.bin");

        if (!begin_or_skip("idasset.path.session"))
        {
            return;
        }
        Check(static_cast<bool>(assets.mount(root)), "idasset.path.mount_ok", "挂载夹具根成功");
        Check(static_cast<bool>(assets.start()), "idasset.path.start_ok", "start() 冻结配置成功");

        struct BadPath
        {
            const char* text;
            const char* name;
        };
        const BadPath bad_paths[] = {
            { "",                    "idasset.path.empty_rejected" },
            { "/abs.txt",            "idasset.path.leading_slash_rejected" },
            { "\\abs.txt",           "idasset.path.leading_backslash_rejected" },
            { "C:/x.txt",            "idasset.path.drive_prefix_rejected" },
            { "a:b.txt",             "idasset.path.colon_rejected" },
            { "a/../b.txt",          "idasset.path.dotdot_component_rejected" },
            { "..",                  "idasset.path.dotdot_only_rejected" },
            { ".",                   "idasset.path.dot_only_rejected" },
            { "a//b.txt",            "idasset.path.empty_component_rejected" },
            { "a/",                  "idasset.path.trailing_separator_rejected" },
            { "a\\",                 "idasset.path.trailing_backslash_rejected" },
            { "./a.txt",             "idasset.path.leading_dot_component_rejected" },
            { "sub/./inner.txt",     "idasset.path.middle_dot_component_rejected" },
            { "sub/../ok.txt",       "idasset.path.middle_dotdot_rejected" },
#if defined(_WIN32)
            { "seg.",                "idasset.path.trailing_dot_rejected" },
            { "seg ",                "idasset.path.trailing_space_rejected" },
#endif
        };
        for (const BadPath& entry : bad_paths)
        {
            const auto result = assets.load<Blob>(entry.text);
            CheckErrorOf(result, AssetError::InvalidData, entry.name,
                         "相对路径违反公开路径策略 → InvalidData（即使文件存在也不得加载）");
        }

        std::string nul_path("ok");
        nul_path.push_back('\0');
        nul_path += ".txt";
        CheckErrorOf(assets.load<Blob>(std::string_view(nul_path.data(), nul_path.size())), AssetError::InvalidData,
                     "idasset.path.nul_relative_rejected", "相对路径含 NUL → InvalidData");

        std::string too_long(4200, 'a');
        CheckErrorOf(assets.load<Blob>(too_long), AssetError::InvalidData,
                     "idasset.path.resolved_too_long_rejected", "解析后的完整路径超过 4096 字节 → InvalidData");

        const ContentResult ok_blob = load_blob_file_released(assets, "ok.txt");
        Check(ok_blob.ok && ok_blob.bytes == ok_content, "idasset.path.load_slash_ok",
              "合法相对路径（/ 分隔）加载成功且内容一致");
        const ContentResult inner_blob = load_blob_file_released(assets, "sub/inner.txt");
        Check(inner_blob.ok && inner_blob.bytes == inner_content, "idasset.path.load_nested_ok",
              "嵌套相对路径加载成功且内容一致");
        const ContentResult backslash_blob = load_blob_file_released(assets, "sub\\inner.txt");
        Check(backslash_blob.ok && backslash_blob.bytes == inner_content, "idasset.path.backslash_separator_ok",
              "契约：所有平台都把 \\ 视为分隔符，sub\\inner.txt 与 sub/inner.txt 同义");

        const ContentResult empty_blob = load_blob_file_released(assets, "empty.bin");
        Check(empty_blob.ok && empty_blob.bytes.empty(), "idasset.path.empty_file_ok",
              "空文件加载成功且视图长度为 0");

        CheckErrorOf(assets.load<Blob>("missing.bin"), AssetError::IoError,
                     "idasset.path.missing_file_io_error", "挂载根下不存在该文件 → IoError");
        CheckErrorOf(assets.load<Blob>("sub"), AssetError::IoError,
                     "idasset.path.directory_as_file_io_error", "末段是目录 → IoError");
        CheckErrorOf(assets.load<Blob>("ok.txt/x"), AssetError::IoError,
                     "idasset.path.intermediate_file_io_error", "中间组件是文件而不是目录 → IoError");

        end_session_checked("idasset.path.session_end");

        // 未挂载任何根时合法相对路径的加载 → IoError
        if (begin_or_skip("idasset.path.no_mount_session"))
        {
            Check(static_cast<bool>(assets.start()), "idasset.path.no_mount_start_ok", "未挂载时 start() 成功");
            CheckErrorOf(assets.load<Blob>("ok.txt"), AssetError::IoError,
                         "idasset.path.no_mount_io_error", "未挂载任何挂载根时 load() → IoError");
            end_session_checked("idasset.path.no_mount_session_end");
        }
    }

    void CaseBlobMemory() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        if (!begin_or_skip("idasset.blob.session"))
        {
            return;
        }

        const std::string raw = make_string({ 0x00, 0xFF, 0xC0, 0x80, 0xEF, 0xBB, 0xBF, 0x7F, 0x0D, 0x0A });
        const ContentResult content = load_blob_memory_released(assets, raw.data(), raw.size());
        Check(content.ok && content.bytes == raw, "idasset.blob.memory_raw_bytes_preserved",
              "Blob 内存加载原样保留字节（含 NUL/非法 UTF-8/BOM/CRLF），不做任何变换");

        const ContentResult empty = load_blob_memory_released(assets, nullptr, 0);
        Check(empty.ok && empty.bytes.empty(), "idasset.blob.memory_empty_ok",
              "空输入是合法空资源：Blob 内存加载成功且视图长度为 0");

        // 句柄位编码与生命周期：真实 handle 的解码字段必须与其打包位一致
        std::byte payload[] = { std::byte{ 0x10 }, std::byte{ 0x20 }, std::byte{ 0x30 } };
        auto loaded = assets.load_memory<Blob>(as_bytes(payload, 3));
        Check(static_cast<bool>(loaded), "idasset.blob.memory_load_ok", "Blob 内存加载返回成功");
        if (loaded)
        {
            AssetLease<Blob> lease = std::move(loaded).value();
            const AssetHandle handle = lease.handle();
            const std::uint32_t type = ID::Asset::type_of(handle);
            const std::uint32_t slot = ID::Asset::slot_of(handle);
            const std::uint32_t generation = ID::Asset::generation_of(handle);
            Check(handle.is_valid() && type == 1u, "idasset.handle.blob_type_code",
                  "Blob 句柄类型域等于内置 TypeCode 1");
            Check(slot <= ID::Asset::kAssetHandleMaxSlot && generation >= 1u
                      && generation <= ID::Asset::kAssetHandleMaxGeneration,
                  "idasset.handle.fields_in_range", "槽号与代数落在 24/28 位合法范围内");
            const std::uint64_t packed = (static_cast<std::uint64_t>(type) << ID::Asset::kHandleTypeShift)
                | (static_cast<std::uint64_t>(generation) << ID::Asset::kHandleGenerationShift)
                | static_cast<std::uint64_t>(slot);
            Check(packed == handle.get_id(), "idasset.handle.packed_bits_match",
                  "type_of/slot_of/generation_of 与 64 位句柄位布局一致");
            Check(assets.contains(handle) && assets.is_ready(handle), "idasset.blob.contains_and_ready",
                  "已发布槽位 contains() 与 is_ready() 为 true");
            Check(lease.view().bytes.size() == 3 && std::memcmp(lease.view().bytes.data(), payload, 3) == 0,
                  "idasset.blob.view_matches", "租约视图内容与输入一致");

            // 输入复制：修改调用方缓冲不影响不可变修订
            payload[0] = std::byte{ 0x77 };
            Check(lease.view().bytes[0] == std::byte{ 0x10 }, "idasset.blob.memory_copied",
                  "load_memory 复制输入，不借用调用方缓冲");

            const AssetHandle handle_copy = handle;
            lease.reset();
            Check(!lease.is_valid(), "idasset.lease.reset_invalid", "reset() 后租约为空");
            Check(assets.contains(handle_copy), "idasset.blob.slot_alive_without_external_lease",
                  "释放外部租约后槽仍存活（槽自身持有一份强引用）");
            Check(static_cast<bool>(assets.unload(handle_copy)), "idasset.blob.unload_ok", "unload() 成功释放槽位");
            Check(!assets.contains(handle_copy) && !assets.is_ready(handle_copy), "idasset.blob.unloaded_stale",
                  "unload 后句柄不再存活");
            CheckErrorOf(assets.unload(handle_copy), AssetError::InvalidHandle,
                         "idasset.blob.repeat_unload_invalid", "重复卸载旧句柄 → InvalidHandle");
        }

        // 无去重：同一份内容两次加载得到两个独立句柄，卸载一个不影响另一个
        const std::string twice = "same";
        auto first = assets.load_memory<Blob>(as_bytes(twice.data(), twice.size()));
        auto second = assets.load_memory<Blob>(as_bytes(twice.data(), twice.size()));
        Check(first && second, "idasset.blob.no_dedup_two_loads_ok", "同一内容两次加载均成功");
        if (first && second)
        {
            AssetLease<Blob> lease_first = std::move(first).value();
            AssetLease<Blob> lease_second = std::move(second).value();
            const AssetHandle h1 = lease_first.handle();
            const AssetHandle h2 = lease_second.handle();
            Check(h1 != h2, "idasset.blob.no_dedup_distinct_handles",
                  "P0 不做路径/内容去重：两次成功加载产生不同句柄");
            lease_first.reset();
            Check(static_cast<bool>(assets.unload(h1)), "idasset.blob.no_dedup_unload_first",
                  "卸载第一个句柄成功");
            Check(assets.contains(h2) && lease_second.view().bytes.size() == twice.size()
                      && std::memcmp(lease_second.view().bytes.data(), twice.data(), twice.size()) == 0,
                  "idasset.blob.no_dedup_second_intact", "卸载一个句柄不影响另一个句柄及其修订");
            lease_second.reset();
            Check(static_cast<bool>(assets.unload(h2)), "idasset.blob.no_dedup_unload_second",
                  "卸载第二个句柄成功");
        }

        end_session_checked("idasset.blob.session_end");
    }

    void CaseTextMemory() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        if (!begin_or_skip("idasset.text.session"))
        {
            return;
        }

        // 合法 UTF-8、CRLF/LF/CR 原样保留、含 4 字节码点（U+1F600）
        const std::string utf8_body = make_string({
            0xE4, 0xB8, 0xAD,                 // 中
            0xE6, 0x96, 0x87,                 // 文
            0x0D, 0x0A, 'l', '2', 0x0A, 'l', '3', 0x0D,
            0xF0, 0x9F, 0x98, 0x80 });        // U+1F600
        const ContentResult utf8 = load_text_memory_released(assets, utf8_body.data(), utf8_body.size());
        Check(utf8.ok && utf8.bytes == utf8_body, "idasset.text.memory_valid_utf8_newlines_preserved",
              "Text 保留 LF/CRLF/CR 原样，不做换行规范化");

        const std::string with_nul = make_string({ 'a', 0x00, 'b' });
        const ContentResult nul_text = load_text_memory_released(assets, with_nul.data(), with_nul.size());
        Check(nul_text.ok && nul_text.bytes == with_nul && nul_text.bytes.size() == 3,
              "idasset.text.memory_embedded_nul_allowed", "允许正文含嵌入 NUL，长度由视图 size() 给出");

        const std::string bom_text = make_string({ 0xEF, 0xBB, 0xBF, 'o', 'k' });
        const ContentResult single_bom = load_text_memory_released(assets, bom_text.data(), bom_text.size());
        Check(single_bom.ok && single_bom.bytes == "ok", "idasset.text.memory_single_bom_stripped",
              "首部恰好一个 UTF-8 BOM 被去除，视图得到去 BOM 后的正文");

        const std::string double_bom = make_string({ 0xEF, 0xBB, 0xBF, 0xEF, 0xBB, 0xBF, 'x' });
        const std::string double_bom_expected = make_string({ 0xEF, 0xBB, 0xBF, 'x' });
        const ContentResult two_boms = load_text_memory_released(assets, double_bom.data(), double_bom.size());
        Check(two_boms.ok && two_boms.bytes == double_bom_expected, "idasset.text.memory_second_bom_kept",
              "第二个及以后的 BOM 保留为正文");

        const std::string bom_only = make_string({ 0xEF, 0xBB, 0xBF });
        const ContentResult empty_after_bom = load_text_memory_released(assets, bom_only.data(), bom_only.size());
        Check(empty_after_bom.ok && empty_after_bom.bytes.empty(), "idasset.text.memory_bom_only_empty",
              "仅含 BOM 的输入合法，去 BOM 后视图长度为 0");

        const std::string bom_in_middle = make_string({ 'a', 0xEF, 0xBB, 0xBF });
        const ContentResult middle_bom = load_text_memory_released(assets, bom_in_middle.data(), bom_in_middle.size());
        Check(middle_bom.ok && middle_bom.bytes == bom_in_middle, "idasset.text.memory_non_leading_bom_kept",
              "非首部 BOM 字节作为正文保留");

        const ContentResult empty_text = load_text_memory_released(assets, nullptr, 0);
        Check(empty_text.ok && empty_text.bytes.empty(), "idasset.text.memory_empty_ok",
              "空输入合法：Text 空资源视图长度为 0");

        // 合法边界码点：U+0800、U+D7FF、U+10FFFF、U+007F
        const std::string boundaries = make_string({
            0xE0, 0xA0, 0x80,                 // U+0800
            0xED, 0x9F, 0xBF,                 // U+D7FF
            0xF4, 0x8F, 0xBF, 0xBF,           // U+10FFFF
            0x7F });
        const ContentResult boundary_ok = load_text_memory_released(assets, boundaries.data(), boundaries.size());
        Check(boundary_ok.ok && boundary_ok.bytes == boundaries, "idasset.text.memory_boundary_codepoints_ok",
              "边界合法码点（U+0800/U+D7FF/U+10FFFF）接受并原样保留");

        struct BadUtf8
        {
            const char*                name;
            std::initializer_list<int> bytes;
        };
        const BadUtf8 bad[] = {
            { "idasset.text.reject_lone_continuation",      { 0x80 } },
            { "idasset.text.reject_overlong_c0",            { 0xC0, 0x80 } },
            { "idasset.text.reject_overlong_c1",            { 0xC1, 0xBF } },
            { "idasset.text.reject_overlong_e0_low",        { 0xE0, 0x80, 0x80 } },
            { "idasset.text.reject_overlong_e0_9f",         { 0xE0, 0x9F, 0x80 } },
            { "idasset.text.reject_surrogate_ed_a0",        { 0xED, 0xA0, 0x80 } },
            { "idasset.text.reject_surrogate_ed_bf",        { 0xED, 0xBF, 0xBF } },
            { "idasset.text.reject_above_u10ffff",          { 0xF4, 0x90, 0x80, 0x80 } },
            { "idasset.text.reject_lead_f5",                { 0xF5, 0x80, 0x80, 0x80 } },
            { "idasset.text.reject_truncated_e2_82",        { 0xE2, 0x82 } },
            { "idasset.text.reject_truncated_f0",           { 0xF0, 0x9F, 0x98 } },
            { "idasset.text.reject_truncated_c2",           { 0xC2 } },
            { "idasset.text.reject_invalid_ff",             { 0xFF } },
        };
        for (const BadUtf8& entry : bad)
        {
            const std::string raw = make_string(entry.bytes);
            const ContentResult result = load_text_memory_released(assets, raw.data(), raw.size());
            Check(!result.ok && result.error == AssetError::InvalidData, entry.name,
                  "Text 严格 UTF-8：非法序列（过长/代理区/超范围/截断/非法引导字节）拒绝 → InvalidData");
        }

        end_session_checked("idasset.text.session_end");
    }

    void CaseBudgetAndRollback() noexcept
    {
        AssetManager& assets = AssetManager::instance();

        // 子会话 A：单次上限、LoadOptions::max_bytes、驻留累计与卸载释放
        if (begin_or_skip("idasset.budget.session_a"))
        {
            ManagerConfig config{};
            config.max_source_bytes = 8;
            config.max_resident_bytes = 12;
            Check(static_cast<bool>(assets.configure(config)), "idasset.budget.configure_ok",
                  "configure(max_source_bytes=8, max_resident_bytes=12) 成功");

            std::byte payload[16] = {};
            const ContentResult too_big = load_blob_memory_released(assets, payload, 9);
            Check(!too_big.ok && too_big.error == AssetError::OutOfBudget,
                  "idasset.budget.source_bytes_exceeded",
                  "9 字节输入超过单次来源上限 8 → OutOfBudget");

            const LiveLoad first = load_blob_keep_slot_released(assets, payload, 8);
            Check(first.ok, "idasset.budget.source_bytes_at_limit_ok",
                  "恰好 8 字节（等于单次上限）加载成功并驻留");
            if (first.ok)
            {
                const LiveLoad second = load_blob_keep_slot_released(assets, payload, 5);
                Check(!second.ok && second.error == AssetError::OutOfBudget,
                      "idasset.budget.resident_bytes_exceeded",
                      "剩余驻留预算 4 字节，再加载 5 字节 → OutOfBudget");

                LoadOptions small_option{};
                small_option.max_bytes = 4;
                const LiveLoad option_exceeded = load_blob_keep_slot_released(assets, payload, 5, small_option);
                Check(!option_exceeded.ok && option_exceeded.error == AssetError::OutOfBudget,
                      "idasset.budget.load_options_max_bytes_enforced",
                      "LoadOptions::max_bytes = 4 时 5 字节输入 → OutOfBudget");

                Check(assets.contains(first.handle), "idasset.budget.failed_loads_do_not_touch_live_slot",
                      "失败加载不影响已驻留槽位");
                Check(static_cast<bool>(assets.unload(first.handle)), "idasset.budget.unload_frees_budget",
                      "卸载第一个槽位成功并释放驻留预算");

                const LiveLoad kept_a = load_blob_keep_slot_released(assets, payload, 5);
                const LiveLoad kept_b = load_blob_keep_slot_released(assets, payload, 7);
                Check(kept_a.ok && kept_b.ok, "idasset.budget.reused_budget_accepts_exact_total",
                      "释放后可再驻留 5 + 7 = 12 字节（恰好等于总驻留预算）");
                const LiveLoad over_total = load_blob_keep_slot_released(assets, payload, 1);
                Check(!over_total.ok && over_total.error == AssetError::OutOfBudget,
                      "idasset.budget.total_resident_exhausted",
                      "总驻留预算用尽时再加载 1 字节 → OutOfBudget");
                Check(static_cast<bool>(assets.clear()), "idasset.budget.clear_after_unload",
                      "无外部租约时 clear() 成功并释放全部驻留字节");

                const LiveLoad after_clear_a = load_blob_keep_slot_released(assets, payload, 8);
                const LiveLoad after_clear_b = load_blob_keep_slot_released(assets, payload, 4);
                Check(after_clear_a.ok && after_clear_b.ok, "idasset.budget.clear_resets_resident_budget",
                      "clear 后驻留预算归零：单次上限 8 内可再驻留 8 + 4 = 12 字节");
                if (after_clear_a.ok)
                {
                    (void)assets.unload(after_clear_a.handle);
                }
                if (after_clear_b.ok)
                {
                    (void)assets.unload(after_clear_b.handle);
                }
            }
            end_session_checked("idasset.budget.session_a_end");
        }

        // 子会话 B：失败加载（非法 UTF-8）不消耗槽容量与预算
        if (begin_or_skip("idasset.budget.session_b"))
        {
            ManagerConfig config{};
            config.max_slots_per_type = 1;
            config.max_resident_bytes = 4;
            Check(static_cast<bool>(assets.configure(config)), "idasset.budget.configure_single_slot_ok",
                  "configure(max_slots_per_type=1, max_resident_bytes=4) 成功");

            const std::string invalid_utf8 = make_string({ 0xF0, 0x9F, 0x98 });     // 截断 4 字节序列，3 字节
            const ContentResult rejected = load_text_memory_released(assets, invalid_utf8.data(), invalid_utf8.size());
            Check(!rejected.ok && rejected.error == AssetError::InvalidData,
                  "idasset.budget.invalid_utf8_rejected_before_commit",
                  "非法 UTF-8 的 Text 加载（3 字节，未超 4 字节预算）→ InvalidData");

            const std::string valid4 = "abcd";
            const LiveLoad valid = load_text_keep_slot_released(assets, valid4.data(), valid4.size());
            Check(valid.ok, "idasset.budget.failed_text_load_rolls_back_slot_and_budget",
                  "失败的加载不占槽、不记账：max_slots=1 与 max_resident=4 下随后 4 字节合法 Text 仍加载成功");

            const std::string one = "x";
            const LiveLoad over = load_text_keep_slot_released(assets, one.data(), one.size());
            Check(!over.ok && over.error == AssetError::OutOfBudget,
                  "idasset.budget.text_resident_uses_view_bytes",
                  "4 字节视图已占满驻留预算，再加载 1 字节 → OutOfBudget");

            if (valid.ok)
            {
                (void)assets.unload(valid.handle);
            }
            end_session_checked("idasset.budget.session_b_end");
        }

        // 子会话 C：BOM 不参与驻留记账（输入 3+4 字节通过预算检查，驻留只记视图 4 字节）
        if (begin_or_skip("idasset.budget.session_c"))
        {
            ManagerConfig config{};
            config.max_resident_bytes = 8;
            Check(static_cast<bool>(assets.configure(config)), "idasset.budget.configure_bom_session_ok",
                  "configure(max_resident_bytes=8) 成功");
            const std::string bom_text = make_string({ 0xEF, 0xBB, 0xBF, 'a', 'b', 'c', 'd' });
            const LiveLoad loaded = load_text_keep_slot_released(assets, bom_text.data(), bom_text.size());
            Check(loaded.ok, "idasset.budget.bom_text_load_ok",
                  "BOM 3 字节 + 正文 4 字节（输入 7 字节 ≤ 8 预算）加载成功");
            const std::string four = "wxyz";
            const LiveLoad second = load_blob_keep_slot_released(assets, four.data(), four.size());
            Check(second.ok, "idasset.budget.bom_excluded_from_resident_accounting",
                  "驻留按对外视图字节记账：首项记 4 字节（不是含 BOM 的 7 字节），第二项 4 字节仍成功（合计 8）");
            const std::string one = "q";
            const LiveLoad third = load_blob_keep_slot_released(assets, one.data(), one.size());
            Check(!third.ok && third.error == AssetError::OutOfBudget,
                  "idasset.budget.bom_session_budget_exhausted",
                  "合计 8 字节已占满预算，再加载 1 字节 → OutOfBudget");
            if (loaded.ok)
            {
                (void)assets.unload(loaded.handle);
            }
            if (second.ok)
            {
                (void)assets.unload(second.handle);
            }
            end_session_checked("idasset.budget.session_c_end");
        }
    }

    void CaseTextBlobFile() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        const std::string root = TempPath("idasset/files/root");
        Check(ensure_directory(root), "idasset.file.fixture_root_created", "前置：创建文件来源夹具目录");

        const std::string blob_raw = make_string({ 0x00, 0xFF, 0xC0, 0x80, 0xEF, 0xBB, 0xBF, 0x0D, 0x0A });
        const std::string text_body = make_string({ 0xE4, 0xB8, 0xAD, 0xE6, 0x96, 0x87, 0x0D, 0x0A,
                                                    's', 'e', 'c', 'o', 'n', 'd', 0x0A });
        const std::string text_bom_file = make_string({ 0xEF, 0xBB, 0xBF }) + text_body;
        const std::string text_invalid_file = make_string({ 0xFF, 'a' });
        const std::string data_txt_file = make_string({ 0xEF, 0xBB, 0xBF, 0xFF, 'z' });
        const std::string utf8_bin_file = make_string({ 0xEF, 0xBB, 0xBF }) + "ok\n";
        const std::string size8(8, 'a');
        const std::string size9(9, 'a');

        bool fixtures_ok = true;
        fixtures_ok = write_binary_file(root + "/blob.bin", blob_raw.data(), blob_raw.size()) && fixtures_ok;
        fixtures_ok = write_binary_file(root + "/text_bom.txt", text_bom_file.data(), text_bom_file.size())
            && fixtures_ok;
        fixtures_ok = write_binary_file(root + "/text_invalid.txt", text_invalid_file.data(),
                                        text_invalid_file.size()) && fixtures_ok;
        fixtures_ok = write_binary_file(root + "/data.txt", data_txt_file.data(), data_txt_file.size())
            && fixtures_ok;
        fixtures_ok = write_binary_file(root + "/utf8.bin", utf8_bin_file.data(), utf8_bin_file.size())
            && fixtures_ok;
        fixtures_ok = write_binary_file(root + "/empty.bin", nullptr, 0) && fixtures_ok;
        fixtures_ok = write_binary_file(root + "/size8.bin", size8.data(), size8.size()) && fixtures_ok;
        fixtures_ok = write_binary_file(root + "/size9.bin", size9.data(), size9.size()) && fixtures_ok;
        Check(fixtures_ok, "idasset.file.fixtures_written", "前置：写入全部文件来源夹具成功");

        if (begin_or_skip("idasset.file.session"))
        {
            Check(static_cast<bool>(assets.mount(root)), "idasset.file.mount_ok", "挂载文件夹具根成功");
            Check(static_cast<bool>(assets.start()), "idasset.file.start_ok", "start() 冻结配置成功");

            const ContentResult blob = load_blob_file_released(assets, "blob.bin");
            Check(blob.ok && blob.bytes == blob_raw, "idasset.file.blob_raw_preserved",
                  "Blob 文件加载原样保留字节（含 NUL/非法 UTF-8/BOM/CRLF）");

            const ContentResult text = load_text_file_released(assets, "text_bom.txt");
            Check(text.ok && text.bytes == text_body, "idasset.file.text_bom_stripped_newlines_kept",
                  "Text 文件加载去除单个首部 BOM 并原样保留 CRLF/LF 换行");

            const ContentResult text_invalid = load_text_file_released(assets, "text_invalid.txt");
            Check(!text_invalid.ok && text_invalid.error == AssetError::InvalidData,
                  "idasset.file.text_invalid_utf8_rejected", "含非法 UTF-8 的文本文件 → InvalidData");

            const ContentResult blob_override = load_blob_file_released(assets, "data.txt");
            Check(blob_override.ok && blob_override.bytes == data_txt_file,
                  "idasset.file.blob_not_by_extension", "data.txt 以 Blob 加载：不看扩展名，原样返回全部字节");
            const ContentResult text_override = load_text_file_released(assets, "data.txt");
            Check(!text_override.ok && text_override.error == AssetError::InvalidData,
                  "idasset.file.text_not_by_extension", "同一文件以 Text 加载：按 T 校验 UTF-8 → InvalidData");

            const ContentResult text_from_bin = load_text_file_released(assets, "utf8.bin");
            Check(text_from_bin.ok && text_from_bin.bytes == "ok\n",
                  "idasset.file.text_from_bin_extension_ignored", "utf8.bin 以 Text 加载：去 BOM 得 \"ok\\n\"");
            const ContentResult blob_from_bin = load_blob_file_released(assets, "utf8.bin");
            Check(blob_from_bin.ok && blob_from_bin.bytes == utf8_bin_file,
                  "idasset.file.blob_keeps_bom_bytes", "同一文件以 Blob 加载：BOM 字节原样保留");

            const ContentResult empty_blob = load_blob_file_released(assets, "empty.bin");
            Check(empty_blob.ok && empty_blob.bytes.empty(), "idasset.file.empty_blob_ok", "空文件 Blob 加载成功");
            const ContentResult empty_text = load_text_file_released(assets, "empty.bin");
            Check(empty_text.ok && empty_text.bytes.empty(), "idasset.file.empty_text_ok", "空文件 Text 加载成功");

            end_session_checked("idasset.file.session_end");
        }

        // 文件来源的预算与 LoadOptions
        if (begin_or_skip("idasset.file.budget_session"))
        {
            ManagerConfig config{};
            config.max_source_bytes = 8;
            Check(static_cast<bool>(assets.configure(config)), "idasset.file.budget_configure_ok",
                  "configure(max_source_bytes=8) 成功");
            Check(static_cast<bool>(assets.mount(root)), "idasset.file.budget_mount_ok", "挂载夹具根成功");
            Check(static_cast<bool>(assets.start()), "idasset.file.budget_start_ok", "start() 成功");

            CheckErrorOf(assets.load<Blob>("size9.bin"), AssetError::OutOfBudget,
                         "idasset.file.budget_size9_rejected", "9 字节文件超过单次上限 8 → OutOfBudget");
            const ContentResult size8_result = load_blob_file_released(assets, "size8.bin");
            Check(size8_result.ok && size8_result.bytes == size8, "idasset.file.budget_size8_ok",
                  "恰好 8 字节文件在上限内加载成功");

            LoadOptions option{};
            option.max_bytes = 4;
            CheckErrorOf(assets.load<Blob>("size8.bin", option), AssetError::OutOfBudget,
                         "idasset.file.budget_load_option_max_bytes",
                         "LoadOptions::max_bytes = 4 时 8 字节文件 → OutOfBudget");

            end_session_checked("idasset.file.budget_session_end");
        }
    }

    void CaseHandleErrorsAndClear() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        if (!begin_or_skip("idasset.errors.session"))
        {
            return;
        }

        const std::string blob_data = "blob";
        const std::string text_data = "text";
        auto blob_result = assets.load_memory<Blob>(as_bytes(blob_data.data(), blob_data.size()));
        auto text_result = assets.load_memory<Text>(as_bytes(text_data.data(), text_data.size()));
        Check(blob_result && text_result, "idasset.errors.setup_loaded", "前置：加载 Blob 与 Text 各一份成功");
        if (!blob_result || !text_result)
        {
            end_session_checked("idasset.errors.session_end");
            return;
        }

        AssetLease<Blob> blob_lease = std::move(blob_result).value();
        AssetLease<Text> text_lease = std::move(text_result).value();
        const AssetHandle blob_handle = blob_lease.handle();
        const AssetHandle text_handle = text_lease.handle();

        Check(!assets.contains(AssetHandle{}), "idasset.errors.invalid_contains_false",
              "默认无效句柄 contains() 为 false");
        Check(!assets.is_ready(AssetHandle{}), "idasset.errors.invalid_is_ready_false",
              "默认无效句柄 is_ready() 为 false");
        CheckErrorOf(assets.acquire<Blob>(AssetHandle{}), AssetError::InvalidHandle,
                     "idasset.errors.invalid_acquire_invalid_handle", "acquire 无效哨兵 → InvalidHandle");
        CheckErrorOf(assets.unload(AssetHandle{}), AssetError::InvalidHandle,
                     "idasset.errors.invalid_unload_invalid_handle", "unload 无效哨兵 → InvalidHandle");

        CheckErrorOf(assets.acquire<Blob>(text_handle), AssetError::TypeMismatch,
                     "idasset.errors.acquire_text_as_blob_type_mismatch", "acquire<Blob>(Text 句柄) → TypeMismatch");
        CheckErrorOf(assets.acquire<Text>(blob_handle), AssetError::TypeMismatch,
                     "idasset.errors.acquire_blob_as_text_type_mismatch", "acquire<Text>(Blob 句柄) → TypeMismatch");

        text_lease.reset();
        Check(static_cast<bool>(assets.unload(text_handle)), "idasset.errors.unload_text_ok", "卸载 Text 槽位成功");
        Check(!assets.contains(text_handle) && !assets.is_ready(text_handle),
              "idasset.errors.stale_text_handle_false", "卸载后旧 Text 句柄不再命中");
        CheckErrorOf(assets.acquire<Text>(text_handle), AssetError::InvalidHandle,
                     "idasset.errors.stale_same_type_invalid_handle",
                     "已释放的 Text 句柄再 acquire<Text> → InvalidHandle");
        CheckErrorOf(assets.acquire<Blob>(text_handle), AssetError::TypeMismatch,
                     "idasset.errors.type_mismatch_before_liveness",
                     "类型不匹配判定先于槽位存活检查：已释放的 Text 句柄 acquire<Blob> 仍返回 TypeMismatch");
        CheckErrorOf(assets.unload(text_handle), AssetError::InvalidHandle,
                     "idasset.errors.repeat_unload_invalid_handle", "重复卸载同一句柄 → InvalidHandle");

        CheckErrorOf(assets.unload(blob_handle), AssetError::Busy,
                     "idasset.errors.unload_busy_with_external_lease", "仍有外部租约时 unload → Busy");
        Check(assets.contains(blob_handle) && blob_lease.is_valid()
                  && blob_lease.view().bytes.size() == blob_data.size(),
              "idasset.errors.unload_busy_keeps_state", "Busy 的 unload 不改变槽位与租约状态");

        auto second_blob = assets.load_memory<Blob>(as_bytes(blob_data.data(), blob_data.size()));
        AssetLease<Blob> second_lease;
        AssetHandle second_handle{};
        bool second_valid = false;
        if (second_blob)
        {
            second_lease = std::move(second_blob).value();
            second_handle = second_lease.handle();
            second_valid = true;
        }
        Check(second_valid, "idasset.errors.second_blob_loaded", "前置：加载第二个 Blob 成功");

        CheckErrorOf(assets.clear(), AssetError::Busy,
                     "idasset.errors.clear_busy_with_external_lease", "存在外部租约时 clear() → Busy");
        Check(assets.contains(blob_handle) && (!second_valid || assets.contains(second_handle)),
              "idasset.errors.clear_busy_no_partial_clear", "clear 返回 Busy 时不产生部分清空");

        blob_lease.reset();
        second_lease.reset();
        Check(static_cast<bool>(assets.clear()), "idasset.errors.clear_after_release_ok",
              "释放外部租约后 clear() 成功");
        Check(!assets.contains(blob_handle) && (!second_valid || !assets.contains(second_handle)),
              "idasset.errors.clear_invalidates_handles", "clear() 后旧句柄不再命中");
        Check(static_cast<bool>(assets.clear()), "idasset.errors.clear_empty_ok", "空表 clear() 幂等成功");
        CheckErrorOf(assets.unload(blob_handle), AssetError::InvalidHandle,
                     "idasset.errors.unload_after_clear_invalid_handle", "clear 后卸载旧句柄 → InvalidHandle");

        end_session_checked("idasset.errors.session_end");
    }

    void CaseLeaseSemantics() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        if (!begin_or_skip("idasset.lease.session"))
        {
            return;
        }

        AssetLease<Blob> empty;
        Check(!empty.is_valid() && !empty.handle().is_valid() && empty.view().bytes.empty(),
              "idasset.lease.default_empty", "默认构造租约为空（is_valid false、句柄无效、视图空）");
        CheckErrorOf(empty.clone(), AssetError::InvalidHandle,
                     "idasset.lease.empty_clone_invalid_handle", "空租约 clone() → InvalidHandle");
        empty.reset();
        Check(!empty.is_valid(), "idasset.lease.empty_reset_safe", "空租约 reset() 安全无副作用");

        // 移动构造与 clone 固定修订
        const std::string move_data = "move";
        auto loaded = assets.load_memory<Blob>(as_bytes(move_data.data(), move_data.size()));
        Check(static_cast<bool>(loaded), "idasset.lease.load_ok", "前置：加载 Blob 成功");
        if (loaded)
        {
            AssetLease<Blob> first = std::move(loaded).value();
            const AssetHandle handle = first.handle();
            AssetLease<Blob> second = std::move(first);
            Check(!first.is_valid() && !first.handle().is_valid() && first.view().bytes.empty(),
                  "idasset.lease.move_ctor_clears_source", "移动构造后源租约为空");
            Check(second.is_valid() && second.handle() == handle && second.view().bytes.size() == move_data.size()
                      && std::memcmp(second.view().bytes.data(), move_data.data(), move_data.size()) == 0,
                  "idasset.lease.move_ctor_transfers", "移动构造后新租约持有同一句柄与内容");

            auto cloned = second.clone();
            Check(static_cast<bool>(cloned), "idasset.lease.clone_ok", "有效租约 clone() 成功");
            CheckErrorOf(assets.unload(handle), AssetError::Busy,
                         "idasset.lease.unload_busy_with_two_leases", "两份租约时 unload → Busy");
            if (cloned)
            {
                AssetLease<Blob> third = std::move(cloned).value();
                Check(third.is_valid() && third.handle() == handle
                          && third.view().bytes.size() == move_data.size()
                          && std::memcmp(third.view().bytes.data(), move_data.data(), move_data.size()) == 0,
                      "idasset.lease.clone_same_revision_content", "clone 指向同一不可变修订（句柄与内容相同）");

                second.reset();
                CheckErrorOf(assets.unload(handle), AssetError::Busy,
                             "idasset.lease.unload_busy_while_clone_alive", "释放原租约后 clone 仍阻止 unload");
                Check(third.is_valid() && third.view().bytes.size() == move_data.size(),
                      "idasset.lease.clone_pins_revision", "原租约释放后 clone 仍持有固定修订");
                third.reset();
            }
            else
            {
                second.reset();
            }
            Check(static_cast<bool>(assets.unload(handle)), "idasset.lease.unload_after_all_released",
                  "全部租约释放后可成功 unload");
        }

        // 移动赋值释放旧持有
        const std::string data_a = "A";
        const std::string data_b = "B";
        auto loaded_a = assets.load_memory<Blob>(as_bytes(data_a.data(), data_a.size()));
        auto loaded_b = assets.load_memory<Blob>(as_bytes(data_b.data(), data_b.size()));
        Check(loaded_a && loaded_b, "idasset.lease.move_assign_setup", "前置：加载 A 与 B 成功");
        if (loaded_a && loaded_b)
        {
            const AssetHandle handle_a = loaded_a.value().handle();
            const AssetHandle handle_b = loaded_b.value().handle();
            AssetLease<Blob> lease_a = std::move(loaded_a).value();
            AssetLease<Blob> lease_b = std::move(loaded_b).value();

            AssetLease<Blob>* const self_alias = &lease_a;
            lease_a = std::move(*self_alias);     // 自移动赋值：实现守卫 this != &other，应保持有效
            Check(lease_a.is_valid() && lease_a.handle() == handle_a, "idasset.lease.self_move_assign_safe",
                  "自移动赋值后租约仍有效且句柄不变");

            lease_a = std::move(lease_b);
            Check(!lease_b.is_valid() && !lease_b.handle().is_valid(),
                  "idasset.lease.move_assign_clears_source", "移动赋值后源租约为空");
            Check(lease_a.is_valid() && lease_a.handle() == handle_b
                      && lease_a.view().bytes.size() == data_b.size(),
                  "idasset.lease.move_assign_takes_target", "移动赋值后目标持有 B 绑定的修订");

            Check(static_cast<bool>(assets.unload(handle_a)), "idasset.lease.move_assign_releases_old_hold",
                  "移动赋值释放了对 A 的外部持有：A 可立即 unload");
            CheckErrorOf(assets.unload(handle_b), AssetError::Busy,
                         "idasset.lease.move_assign_keeps_new_hold", "B 仍由租约持有：unload → Busy");
            lease_a.reset();
            Check(static_cast<bool>(assets.unload(handle_b)), "idasset.lease.reset_releases_hold",
                  "reset() 后 B 可 unload");
        }

        // 租约析构可在其它线程调用（单次原子递减）
        const std::string thread_data = "thread";
        auto thread_loaded = assets.load_memory<Blob>(as_bytes(thread_data.data(), thread_data.size()));
        Check(static_cast<bool>(thread_loaded), "idasset.lease.thread_load_ok", "前置：加载线程测试资源成功");
        if (thread_loaded)
        {
            AssetLease<Blob> lease = std::move(thread_loaded).value();
            const AssetHandle handle = lease.handle();
            std::thread worker([moved = std::move(lease)]() noexcept
            {
                (void)moved.is_valid();
            });
            worker.join();
            Check(static_cast<bool>(assets.unload(handle)), "idasset.lease.destroy_on_other_thread_releases",
                  "租约在另一线程析构后引用计数回落，所有者线程 unload 成功");
        }

        Uncovered("idasset.lease.clone_revision_changed",
                  "P0 中外部租约存在时 unload/clear 均返回 Busy，公开流程无法让槽位在旧租约存活期间改指其它修订；"
                  "clone() 的“槽位不再指向该修订 → InvalidHandle”分支无受控注入点，不改被测实现无法构造");

        end_session_checked("idasset.lease.session_end");
    }

    void CaseDraining() noexcept
    {
        AssetManager& assets = AssetManager::instance();
        if (!begin_or_skip("idasset.drain.session"))
        {
            return;
        }

        const std::string data_a = "A";
        const std::string data_b = "B";
        auto loaded_a = assets.load_memory<Blob>(as_bytes(data_a.data(), data_a.size()));
        auto loaded_b = assets.load_memory<Blob>(as_bytes(data_b.data(), data_b.size()));
        Check(loaded_a && loaded_b, "idasset.drain.setup_loaded", "前置：加载 A 与 B 成功");
        if (!loaded_a || !loaded_b)
        {
            end_session_checked("idasset.drain.session_end");
            return;
        }

        AssetLease<Blob> lease_a = std::move(loaded_a).value();
        AssetLease<Blob> lease_b = std::move(loaded_b).value();
        const AssetHandle handle_a = lease_a.handle();
        const AssetHandle handle_b = lease_b.handle();
        lease_b.reset();        // 只保留 A 的外部租约；B 的槽仍存活

        bool drain_shutdown = true;
        const bool redirected = IdAssetTest::quiet_shutdown(drain_shutdown);
        Check(redirected, "idasset.drain.shutdown_redirected", "前置：Draining 关停日志已重定向捕获");
        Check(!drain_shutdown, "idasset.drain.shutdown_returns_false_with_lease",
              "存在外部租约时 shutdown() 返回 false 并进入 Draining");
        Check(ID::Asset::is_initialized(), "idasset.drain.is_initialized_stays_true",
              "公开契约：Draining 期间 is_initialized() 仍为 true");
        const char* const drain_error = ID::Asset::last_error();
        Check(drain_error != nullptr && drain_error[0] != '\0', "idasset.drain.last_error_set",
              "Draining 失败原因写入 last_error()");

        const std::string data_c = "C";
        CheckErrorOf(assets.load_memory<Blob>(as_bytes(data_c.data(), data_c.size())), AssetError::Busy,
                     "idasset.drain.load_memory_busy", "Draining 期间 load_memory() → Busy");
        CheckErrorOf(assets.load<Blob>("any.txt"), AssetError::Busy,
                     "idasset.drain.load_file_busy", "Draining 期间 load() → Busy");
        CheckErrorOf(assets.acquire<Blob>(handle_b), AssetError::Busy,
                     "idasset.drain.acquire_busy", "Draining 期间 acquire()（即使句柄有效）→ Busy");
        CheckErrorOf(lease_a.clone(), AssetError::Busy,
                     "idasset.drain.clone_busy", "Draining 期间 clone() → Busy");
        CheckErrorOf(assets.configure(ManagerConfig{}), AssetError::Busy,
                     "idasset.drain.configure_busy", "Draining 期间 configure() → Busy");
        CheckErrorOf(assets.mount("C:/"), AssetError::Busy,
                     "idasset.drain.mount_busy", "Draining 期间 mount() → Busy");
        CheckErrorOf(assets.start(), AssetError::Busy,
                     "idasset.drain.start_busy", "Draining 期间 start() → Busy");

        bool drain_init = false;
        const bool init_redirected = IdAssetTest::quiet_init(drain_init);
        Check(init_redirected && drain_init && ID::Asset::is_initialized(),
              "idasset.drain.init_idempotent_keeps_draining",
              "Draining 期间 init() 按幂等返回 true 且不退出 Draining");
        CheckErrorOf(assets.load_memory<Blob>(as_bytes(data_c.data(), data_c.size())), AssetError::Busy,
                     "idasset.drain.still_busy_after_init", "Draining 中再次 init() 后 load_memory() 仍 Busy");

        Check(assets.contains(handle_a) && assets.is_ready(handle_a), "idasset.drain.query_still_available",
              "Draining 期间 contains/is_ready 查询仍可用");
        Check(static_cast<bool>(assets.unload(handle_b)), "idasset.drain.unload_without_external_lease_allowed",
              "Draining 期间无外部租约的槽位仍可 unload");
        Check(!assets.contains(handle_b), "idasset.drain.unloaded_b_stale", "Draining 中 unload 后 B 不再命中");
        CheckErrorOf(assets.clear(), AssetError::Busy,
                     "idasset.drain.clear_blocked_by_a_lease", "仍有 A 的外部租约：clear() → Busy");
        Check(assets.contains(handle_a), "idasset.drain.clear_busy_keeps_a", "Busy 的 clear 不清空任何槽位");

        lease_a.reset();
        bool retry_shutdown = false;
        const bool retry_redirected = IdAssetTest::quiet_shutdown(retry_shutdown);
        Check(retry_redirected && retry_shutdown, "idasset.drain.shutdown_retry_succeeds",
              "租约全部释放后重试 shutdown() 完成关闭并返回 true");
        Check(!ID::Asset::is_initialized(), "idasset.drain.uninitialized_after_close",
              "关闭完成后 is_initialized() 为 false");
        Check(!assets.contains(handle_a), "idasset.drain.handles_stale_after_close",
              "关闭完成后旧句柄不再命中");
    }

    void CaseTypeAndErrorTables() noexcept
    {
        Check(!ID::Asset::is_valid_type_code(0), "idasset.type.code_zero_reserved", "TypeCode 0 为保留值");
        Check(!ID::Asset::is_valid_type_code(0xFFF), "idasset.type.code_fff_reserved", "TypeCode 0xFFF 为保留值");
        Check(ID::Asset::is_builtin_type_code(1) && ID::Asset::is_builtin_type_code(0x7FF),
              "idasset.type.builtin_range", "内置类型编号范围 1..0x7FF");
        Check(!ID::Asset::is_builtin_type_code(0x800) && ID::Asset::is_valid_type_code(0x800)
                  && ID::Asset::is_valid_type_code(0xFFE),
              "idasset.type.extension_range", "扩展类型编号范围 0x800..0xFFE（不属于内置）");
        Check(ID::Asset::to_asset_type_uint(AssetType::Blob) == 1
                  && ID::Asset::to_asset_type_uint(AssetType::Text) == 2,
              "idasset.type.blob_text_codes", "内置编号固定：Blob = 1、Text = 2");
        Check(std::string_view(ID::Asset::asset_error_name(AssetError::None)) == "None"
                  && std::string_view(ID::Asset::asset_error_name(AssetError::Busy)) == "Busy"
                  && std::string_view(ID::Asset::asset_error_name(static_cast<AssetError>(200))) == "Unknown",
              "idasset.error.names", "asset_error_name 返回稳定名称，未知取值返回 Unknown");
    }

    void CaseSharedTopology() noexcept
    {
#if BENCHMARK_IDASSET_SHARED
        AssetManager& assets = AssetManager::instance();
        if (!begin_or_skip("idasset.shared.session"))
        {
            return;
        }

        const void* const exe_manager = static_cast<const void*>(&assets);
        const void* const exe_probe_manager = ID_BenchAssetProbeExe_ManagerAddress();
        const void* const a_manager = ID_BenchAssetProbeA_ManagerAddress();
        const void* const b_manager = ID_BenchAssetProbeB_ManagerAddress();
        Check(exe_manager != nullptr && exe_probe_manager == exe_manager
                  && exe_manager == a_manager && exe_manager == b_manager,
              "idasset.shared.manager_address_equal",
              "EXE 与 IDAssetProbeA/B 的 &AssetManager::instance() 地址相等：三个模块访问同一共享 Manager"
              "（EXE 侧地址经 ID_BenchAssetProbeExe_ManagerAddress 复核）");

        const void* const exe_token = ID_BenchAssetProbeExe_TokenAddress();
        const void* const a_token = ID_BenchAssetProbeA_TokenAddress();
        const void* const b_token = ID_BenchAssetProbeB_TokenAddress();
        Check(exe_token != nullptr && a_token != nullptr && b_token != nullptr
                  && exe_token != a_token && exe_token != b_token && a_token != b_token,
              "idasset.shared.probe_modules_distinct",
              "三个模块的本地令牌地址互不相同：探针来自三个独立模块，Manager 地址相等不是同模块巧合");

        Check(ID_BenchAssetProbeExe_IsInitialized() == 1 && ID_BenchAssetProbeA_IsInitialized() == 1
                  && ID_BenchAssetProbeB_IsInitialized() == 1,
              "idasset.shared.lifecycle_visible_across_modules",
              "EXE 调用 init() 后三个模块都观察到已初始化状态");

        const std::string blob_bytes = make_string({ 0x00, 0xFF, 0x10, 0x20, 0xEF, 0xBB, 0xBF });
        auto blob_loaded = assets.load_memory<Blob>(as_bytes(blob_bytes.data(), blob_bytes.size()));
        Check(static_cast<bool>(blob_loaded), "idasset.shared.exe_load_blob_ok",
              "EXE 侧 load_memory<Blob> 成功取得真实句柄");
        if (blob_loaded)
        {
            AssetLease<Blob> blob_lease = std::move(blob_loaded).value();
            const AssetHandle blob_handle = blob_lease.handle();
            blob_lease.reset();     // 槽自身仍持有引用；跨模块 acquire 由 DLL 侧新增租约

            const int a_blob = ID_BenchAssetProbeA_AcquireBlobMatches(blob_handle, blob_bytes.data(),
                                                                      blob_bytes.size());
            const int b_blob = ID_BenchAssetProbeB_AcquireBlobMatches(blob_handle, blob_bytes.data(),
                                                                      blob_bytes.size());
            Check(a_blob == 0 && b_blob == 0, "idasset.shared.both_probes_acquire_same_blob",
                  "IDAssetProbeA/B 均经公共接口 acquire<Blob>(EXE 句柄) 成功并与 EXE 视图字节逐字节一致");

            const char* const wrong = "wrong";
            Check(ID_BenchAssetProbeA_AcquireBlobMatches(blob_handle, wrong, 5) == -1,
                  "idasset.shared.probe_detects_content_mismatch",
                  "期望内容不一致时探针返回 -1（内容比较真实执行）");
            Check(static_cast<bool>(assets.acquire<Blob>(blob_handle)), "idasset.shared.exe_acquire_still_works",
                  "跨 DLL 获取后 EXE 侧仍可 acquire 同一句柄");
            Check(static_cast<bool>(assets.unload(blob_handle)), "idasset.shared.unload_blob_ok",
                  "EXE 侧 unload 该句柄成功");
            Check(ID_BenchAssetProbeA_AcquireBlobMatches(blob_handle, blob_bytes.data(), blob_bytes.size())
                      == -(static_cast<int>(AssetError::InvalidHandle) + 2),
                  "idasset.shared.probe_acquire_after_unload_invalid",
                  "unload 后 DLL 侧 acquire 返回 -(InvalidHandle + 2)");
        }

        const std::string text_input = make_string({ 0xEF, 0xBB, 0xBF }) + "ok\r\n";
        auto text_loaded = assets.load_memory<Text>(as_bytes(text_input.data(), text_input.size()));
        Check(static_cast<bool>(text_loaded), "idasset.shared.exe_load_text_ok",
              "EXE 侧 load_memory<Text>（带 BOM）成功取得真实句柄");
        if (text_loaded)
        {
            AssetLease<Text> text_lease = std::move(text_loaded).value();
            const AssetHandle text_handle = text_lease.handle();
            const std::string expected_text = "ok\r\n";
            text_lease.reset();

            const int a_text = ID_BenchAssetProbeA_AcquireTextMatches(text_handle, expected_text.data(),
                                                                      expected_text.size());
            const int b_text = ID_BenchAssetProbeB_AcquireTextMatches(text_handle, expected_text.data(),
                                                                      expected_text.size());
            Check(a_text == 0 && b_text == 0, "idasset.shared.both_probes_acquire_same_text",
                  "DLL 侧 acquire<Text> 得到与 EXE 一致的已去 BOM 视图（CRLF 保留）");
            const int type_mismatch = ID_BenchAssetProbeA_AcquireBlobMatches(text_handle, blob_bytes.data(),
                                                                             blob_bytes.size());
            Check(type_mismatch == -(static_cast<int>(AssetError::TypeMismatch) + 2),
                  "idasset.shared.probe_type_mismatch_code",
                  "DLL 侧 acquire<Blob>(Text 句柄) 返回 -(TypeMismatch + 2)");

            auto probe_blob = assets.load_memory<Blob>(as_bytes(blob_bytes.data(), blob_bytes.size()));
            Check(static_cast<bool>(probe_blob), "idasset.shared.exe_load_for_drain_ok",
                  "前置：为跨模块 Draining 场景加载 Blob 成功");
            if (probe_blob)
            {
                AssetLease<Blob> drain_lease = std::move(probe_blob).value();
                const AssetHandle drain_handle = drain_lease.handle();

                bool drain_result = true;
                const bool redirect_ok = IdAssetTest::quiet_shutdown(drain_result);
                Check(redirect_ok && !drain_result, "idasset.shared.draining_visible",
                      "EXE 持有租约时 shutdown() 返回 false（Draining）");
                Check(ID_BenchAssetProbeA_AcquireBlobMatches(drain_handle, blob_bytes.data(), blob_bytes.size())
                          == -(static_cast<int>(AssetError::Busy) + 2),
                      "idasset.shared.probe_sees_draining_busy",
                      "共享 Manager 处于 Draining 时 DLL 侧 acquire 返回 -(Busy + 2)");

                drain_lease.reset();
                bool close_result = false;
                const bool close_redirected = IdAssetTest::quiet_shutdown(close_result);
                Check(close_redirected && close_result && !ID::Asset::is_initialized(),
                      "idasset.shared.exe_shutdown_completes", "释放租约后重试 shutdown() 完成关闭");
                Check(ID_BenchAssetProbeA_IsInitialized() == 0 && ID_BenchAssetProbeB_IsInitialized() == 0,
                      "idasset.shared.probes_see_uninitialized_after_close",
                      "关闭后两个 DLL 模块都观察到未初始化状态");
            }
            else
            {
                end_session_checked("idasset.shared.session_end_early");
            }
        }
#else
        Skip("idasset.shared.topology",
             "本构建 BENCHMARK_IDASSET_SHARED=0（IDAsset=STATIC）：跨 DLL 共享 Manager 拓扑未选中，"
             "仅在 BENCHMARK_IDASSET_SHARED=1 构建取证；本构建只验证同进程内的生命周期与静态库行为");
#endif
    }

    void CaseChildExhaustion() noexcept
    {
#if defined(_WIN32)
        struct ChildCase
        {
            const char* name;
            const char* check_prefix;
        };
        const ChildCase cases[] = {
            { "slots_capacity",     "idasset.exhaustion.slots_capacity" },
            { "generation_retire",  "idasset.exhaustion.generation_retire" },
            { "generation_restart", "idasset.exhaustion.generation_restart" },
        };
        for (const ChildCase& entry : cases)
        {
            const std::string capture_path = TempPath(std::string("idasset-child-") + entry.name + ".log");
            std::error_code remove_error;
            std::filesystem::remove(capture_path, remove_error);

            const ChildOutcome outcome = run_child_case(entry.name, capture_path);
            Check(outcome.spawned && !outcome.timed_out, std::string(entry.check_prefix) + ".isolated_process",
                  "耗尽/代数场景在独立子进程中执行并正常退出（不污染主进程其它用例）");
            Check(outcome.spawned && !outcome.timed_out && outcome.exit_code == 0,
                  std::string(entry.check_prefix) + ".child_exit_zero",
                  "子进程退出码为 0（子进程内全部断言通过）");
            const std::string capture = read_text_file(capture_path);
            const std::string marker = std::string("RESULT ") + entry.name + " pass=";
            const bool has_marker = capture.find(marker) != std::string::npos;
            const bool fail_zero = capture.find("fail=0") != std::string::npos;
            Check(has_marker && fail_zero, std::string(entry.check_prefix) + ".capture_fail_zero",
                  "子进程捕获文件含 RESULT 行且 fail=0（判定依据为退出码 + 实际落盘内容，不只看非 0）");
        }
#else
        Uncovered("idasset.exhaustion.child_isolation",
                  "非 Windows 平台没有子进程隔离实现（framework.md §9），容量/代数耗尽与重启下界场景未在子进程隔离中取证");
#endif
    }
} // namespace

namespace ID::Bench
{
    void IdAssetCorrectnessTest() noexcept
    {
        ReportLine(std::string("config (IDAsset): 被测对象 = IDPlugin/IDAsset 公开面（ID_ASSET_API_VERSION=")
                   + std::to_string(ID_ASSET_API_VERSION)
                   + "：生命周期、AssetManager、AssetHandle、Result/AssetError、AssetLease、Blob/Text）；"
                     "以普通库方式消费（公开头 + CMake 目标 IDAsset），只经公开接口断言，不读私有状态、"
                     "不从 raw 位伪造句柄");
        ReportLine(std::string("config (IDAsset): 构建形态 = BENCHMARK_IDASSET_SHARED=")
                   + std::to_string(BENCHMARK_IDASSET_SHARED)
                   + "（1=链接共享 IDAsset 与 IDAssetProbeA/B 两个夹具 DLL，比较 &AssetManager::instance() "
                     "并跨模块 acquire 同一资源；0=STATIC，跨库用例按 Skip 记录未选中）");
        ReportLine("config (IDAsset): 覆盖 = 公开头自包含探针 + 生命周期/Draining + 配置/挂载/路径策略 + "
                   "Blob/Text 内存与文件（BOM/非法 UTF-8/换行/空输入/嵌入 NUL/不按扩展名）+ 预算与回滚 + "
                   "句柄/错误/重复释放 + 租约移动/clone/跨线程析构 + 容量与代数耗尽的隔离子进程（Windows）");
        ReportLine("config (IDAsset): 显式未覆盖项以 [UNCOVERED] 单列，Skip 只用于 STATIC 构建未选中跨 DLL 拓扑"
                   "或重定向不可用的环境限制");

        // 首次加载状态：本域默认在其它域之后运行，进入用例前先断言 IDAsset 默认未初始化与 last_error 初始空串
        Check(!ID::Asset::is_initialized(), "idasset.lifecycle.default_uninitialized",
              "公开契约：未调用 init() 时 is_initialized() 为 false");
        const char* const initial_text = ID::Asset::last_error();
        Check(initial_text != nullptr && initial_text[0] == '\0', "idasset.lifecycle.last_error_initial_empty",
              "公开契约：last_error() 初始为空串且返回线程本地缓冲指针（不得为 nullptr）");

        CaseShutdownWhileUninitialized();
        CaseInitAndShutdown();
        CaseRestartAfterShutdown();
        CaseLastErrorThreadLocal();
        CaseManagerBeforeInit();
        CaseTypeAndErrorTables();
        CaseConfigureValidation();
        CaseMountPolicy();
        CaseLoadPathPolicy();
        CaseBlobMemory();
        CaseTextMemory();
        CaseBudgetAndRollback();
        CaseTextBlobFile();
        CaseHandleErrorsAndClear();
        CaseLeaseSemantics();
        CaseDraining();
        CaseSharedTopology();
        CaseChildExhaustion();

        // 同一 IDAsset 域入口依次接入 P1、P2 格式、存储层与 P3 用例（--idasset-only 与默认全量域都经此处）
        IdAssetP1CorrectnessTest();
        IdAssetFormatsCorrectnessTest();
        IdAssetCatalogCorrectnessTest();
        IdAssetP3CorrectnessTest();
    }
} // namespace ID::Bench
