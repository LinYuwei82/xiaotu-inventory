#pragma once

// 更新生命周期阶段与合法迁移表。
//
// 引擎（update_engine）原先把状态写成散落的 `st_->state = ...`，哪些迁移是
// 允许的只存在于代码路径里，出现新分支时容易把状态推到互斥的两条线上。
// 这里把阶段与迁移规则显式化、纯函数化：引擎只通过 set_state_locked 走这张表，
// 单测可以按「合法 / 非法」成对覆盖，不依赖下载、安装等外部依赖。

#include <string_view>

namespace xiaotu {

// 与 update_engine 的 UpdateState 一一对应；顺序不要改，迁移表按下标索引。
enum class UpdatePhase {
  kIdle,             // 空闲
  kChecking,         // 正在检查清单
  kUpdateAvailable,  // 有可用更新，待下载
  kDownloading,      // 下载中
  kDone,             // 包已下载并校验通过，待安装
  kFailed,           // 检查 / 下载 / 校验失败
  kInstalling,       // 安装已启动
};

const char* update_phase_name(UpdatePhase phase);
bool parse_update_phase(std::string_view name, UpdatePhase& out);

// 迁移是否合法；from == to 视为合法的空操作。
bool update_phase_transition_allowed(UpdatePhase from, UpdatePhase to);

// 非法迁移抛 AppError("UPDATE_STATE_INVALID", ...)。
void ensure_update_phase_transition(UpdatePhase from, UpdatePhase to);

}  // namespace xiaotu
