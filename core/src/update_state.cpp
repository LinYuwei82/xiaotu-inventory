#include "xiaotu/update_state.h"

#include <array>
#include <string>

#include "xiaotu/error.h"

namespace xiaotu {
namespace {

using Mask = unsigned;

constexpr Mask bit(UpdatePhase phase) { return 1u << static_cast<unsigned>(phase); }

constexpr std::size_t kPhaseCount = 4;

// 每行是 from，位图是允许到达的 to（自身由 update_phase_transition_allowed 放行）。
// 设计口径：
//   - 检查只能从空闲 / 待下载 / 失败进入；
//   - 下载/安装阶段在壳侧（DownloadPhase），不在引擎迁移表里。
constexpr std::array<Mask, kPhaseCount> kAllowed = {
    /* Idle            */ bit(UpdatePhase::kChecking) | bit(UpdatePhase::kUpdateAvailable) |
        bit(UpdatePhase::kFailed),
    /* Checking        */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kUpdateAvailable) |
        bit(UpdatePhase::kFailed),
    /* UpdateAvailable */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kChecking) |
        bit(UpdatePhase::kFailed),
    /* Failed          */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kChecking) |
        bit(UpdatePhase::kUpdateAvailable),
};

}  // namespace

const char* update_phase_name(UpdatePhase phase) {
  switch (phase) {
    case UpdatePhase::kIdle:
      return "IDLE";
    case UpdatePhase::kChecking:
      return "CHECKING";
    case UpdatePhase::kUpdateAvailable:
      return "UPDATE_AVAILABLE";
    case UpdatePhase::kFailed:
      return "FAILED";
  }
  return "IDLE";
}

// 下载时代的旧状态名（DOWNLOADING/DONE/INSTALLING）不再解析；
// 旧落盘文件的收敛在引擎 load() 特判（见 update_engine.cpp）。
bool parse_update_phase(std::string_view name, UpdatePhase& out) {
  if (name == "IDLE") out = UpdatePhase::kIdle;
  else if (name == "CHECKING") out = UpdatePhase::kChecking;
  else if (name == "UPDATE_AVAILABLE") out = UpdatePhase::kUpdateAvailable;
  else if (name == "FAILED") out = UpdatePhase::kFailed;
  else return false;
  return true;
}

bool update_phase_transition_allowed(UpdatePhase from, UpdatePhase to) {
  if (from == to) return true;
  const auto index = static_cast<std::size_t>(from);
  if (index >= kAllowed.size()) return false;
  return (kAllowed[index] & bit(to)) != 0;
}

void ensure_update_phase_transition(UpdatePhase from, UpdatePhase to) {
  if (update_phase_transition_allowed(from, to)) return;
  throw AppError("UPDATE_STATE_INVALID",
                 std::string("非法的更新状态迁移: ") + update_phase_name(from) + " -> " +
                     update_phase_name(to));
}

}  // namespace xiaotu
