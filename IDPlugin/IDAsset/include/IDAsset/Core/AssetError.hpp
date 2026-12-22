#pragma once

#include <cstdint>
#include <type_traits>

/**
 *  资产操作的紧凑错误码。
 *
 *  - 成败由 `Result` 的 bool（`error() == AssetError::None`）表达，错误码本身只说明"是什么失败"，
 *    不把成功/失败与原因压进同一个返回值；
 *  - 无分配：错误码是单字节枚举；诊断文本只走线程本地 `last_error()` 通道，热查询失败不格式化字符串；
 *  - 枚举数值不写入持久格式，只在本次接口版本内有效。
 *
 *  当前 P0 实现会产生的取值：None、NotInitialized、InvalidHandle、TypeMismatch、LayoutMismatch、
 *  InvalidData、IoError、CapacityExceeded、OutOfBudget、Busy。其余取值是专项设计第 7 节冻结错误集的
 *  保留项，由后续阶段（格式、依赖、取消与版本）产生，P0 不返回它们。
 */

namespace ID::Asset
{
    using AssetErrorUINT = std::uint8_t;

    enum class AssetError : AssetErrorUINT
    {
        None                    = 0,    // 无错误
        NotInitialized          = 1,    // Manager 未初始化
        InvalidHandle           = 2,    // 哨兵、保留类型、未分配页、越界、未存活或代数不符
        NotReady                = 3,    // 槽位存在但未就绪（后续阶段状态，P0 不产生）
        TypeMismatch            = 4,    // acquire 的期望类型与句柄类型不同
        LayoutMismatch          = 5,    // 槽位布局索引或视图版本与期望不同
        UnknownFormat           = 6,    // 后续阶段保留：无可用格式
        AmbiguousFormat         = 7,    // 后续阶段保留：多个格式同级匹配
        UnsupportedOperation    = 8,    // 后续阶段保留：能力不支持
        UnsupportedVersion      = 9,    // 后续阶段保留：版本不受支持
        InvalidData             = 10,   // 路径策略拒绝、非法 UTF-8、非法配置取值
        IoError                 = 11,   // 未配置挂载根、文件不存在或读失败、非常规文件
        MissingDependency       = 12,   // 后续阶段保留：缺少硬依赖
        DependencyCycle         = 13,   // 后续阶段保留：依赖成环
        CapacityExceeded        = 14,   // 槽容量、代数上限或挂载数量耗尽
        OutOfBudget             = 15,   // 超过单次/总驻留字节预算，或内部内存分配失败
        Cancelled               = 16,   // 后续阶段保留：请求被取消
        Busy                    = 17,   // Draining 拒绝新加载/持有/配置，或存在租约时 unload/clear 被阻止
    };

    static_assert(sizeof(AssetError) == sizeof(AssetErrorUINT), "AssetError 必须是单字节错误码");

    /**
     *  @brief 取错误码的稳定名称（诊断用冷路径）
     *  @param error 错误码
     *  @return 指向静态字面量的名称；未知取值返回 "Unknown"
     *  @note 返回值只用于日志与诊断文本，不参与业务分支
     */
    constexpr const char* asset_error_name(AssetError error) noexcept
    {
        switch (error)
        {
        case AssetError::None:                  return "None";
        case AssetError::NotInitialized:        return "NotInitialized";
        case AssetError::InvalidHandle:         return "InvalidHandle";
        case AssetError::NotReady:              return "NotReady";
        case AssetError::TypeMismatch:          return "TypeMismatch";
        case AssetError::LayoutMismatch:        return "LayoutMismatch";
        case AssetError::UnknownFormat:         return "UnknownFormat";
        case AssetError::AmbiguousFormat:       return "AmbiguousFormat";
        case AssetError::UnsupportedOperation:  return "UnsupportedOperation";
        case AssetError::UnsupportedVersion:    return "UnsupportedVersion";
        case AssetError::InvalidData:           return "InvalidData";
        case AssetError::IoError:               return "IoError";
        case AssetError::MissingDependency:     return "MissingDependency";
        case AssetError::DependencyCycle:       return "DependencyCycle";
        case AssetError::CapacityExceeded:      return "CapacityExceeded";
        case AssetError::OutOfBudget:           return "OutOfBudget";
        case AssetError::Cancelled:             return "Cancelled";
        case AssetError::Busy:                  return "Busy";
        }
        return "Unknown";
    }
} // namespace ID::Asset
