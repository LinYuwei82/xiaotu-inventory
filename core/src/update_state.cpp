#include "xiaotu/update_state.h"

#include <array>
#include <string>

#include "xiaotu/error.h"

namespace xiaotu {
namespace {

using Mask = unsigned;

constexpr Mask bit(UpdatePhase phase) { return 1u << static_cast<unsigned>(phase); }

constexpr std::size_t kPhaseCount = 7;

// 每行是 from，位图是允许到达的 to（自身由 update_phase_transition_allowed 放行）。
// 设计口径：
//   - 检查只能从空闲 / 待下载 / 已下载 / 失败进入；
//   - 下载只能从待下载 / 失败进入（已下载再下载是幂等重下）；
//   - 安装只能从已下载 / 失败进入（失败态允许修好包后直接重试）；
//   - 崩溃恢复允许下载/安装回退到空闲、待下载或已下载。
constexpr std::array<Mask, kPhaseCount> kAllowed = {
    /* Idle            */ bit(UpdatePhase::kChecking) | bit(UpdatePhase::kUpdateAvailable) |
        bit(UpdatePhase::kDone) | bit(UpdatePhase::kFailed),
    /* Checking        */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kUpdateAvailable) |
        bit(UpdatePhase::kDone) | bit(UpdatePhase::kFailed),
    /* UpdateAvailable */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kChecking) |
        bit(UpdatePhase::kDownloading) | bit(UpdatePhase::kDone) | bit(UpdatePhase::kFailed) |
        bit(UpdatePhase::kInstalling),
    /* Downloading     */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kUpdateAvailable) |
        bit(UpdatePhase::kDone) | bit(UpdatePhase::kFailed),
    /* Done            */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kChecking) |
        bit(UpdatePhase::kUpdateAvailable) | bit(UpdatePhase::kDownloading) |
        bit(UpdatePhase::kFailed) | bit(UpdatePhase::kInstalling),
    /* Failed          */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kChecking) |
        bit(UpdatePhase::kUpdateAvailable) | bit(UpdatePhase::kDownloading) |
        bit(UpdatePhase::kDone) | bit(UpdatePhase::kInstalling),
    /* Installing      */ bit(UpdatePhase::kIdle) | bit(UpdatePhase::kDone),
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
    case UpdatePhase::kDownloading:
      return "DOWNLOADING";
    case UpdatePhase::kDone:
      return "DONE";
    case UpdatePhase::kFailed:
      return "FAILED";
    case UpdatePhase::kInstalling:
      return "INSTALLING";
  }
  return "IDLE";
}

bool parse_update_phase(std::string_view name, UpdatePhase& out) {
  if (name == "IDLE") out = UpdatePhase::kIdle;
  else if (name == "CHECKING") out = UpdatePhase::kChecking;
  else if (name == "UPDATE_AVAILABLE") out = UpdatePhase::kUpdateAvailable;
  else if (name == "DOWNLOADING") out = UpdatePhase::kDownloading;
  else if (name == "DONE") out = UpdatePhase::kDone;
  else if (name == "FAILED") out = UpdatePhase::kFailed;
  else if (name == "INSTALLING") out = UpdatePhase::kInstalling;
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
