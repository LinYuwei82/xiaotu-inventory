#include "update_test_support.h"

namespace xiaotu::test_update {

void stage_state_machine() {
    xiaotu::ManifestError error;
      // 更新状态机：合法迁移与非法迁移表驱动覆盖，非法迁移必须抛 UPDATE_STATE_INVALID。
      {
        using xiaotu::UpdatePhase;
        struct TransitionCase {
          UpdatePhase from;
          UpdatePhase to;
          bool allowed;
        };
        // 引擎收缩为「检测 + 状态」后迁移表只剩四态，且检测态之间两两可达
        //（失败可重查、待下载可跳过/被覆盖清理）；下载/安装阶段在壳侧
        //（win 壳 DownloadPhase），不在引擎迁移表里。
        const UpdatePhase all4[] = {
            UpdatePhase::kIdle,        UpdatePhase::kChecking,
            UpdatePhase::kUpdateAvailable, UpdatePhase::kFailed,
        };
        for (const UpdatePhase from : all4) {
          for (const UpdatePhase to : all4) {
            const std::string label = std::string("状态迁移判定错误: ") +
                                      xiaotu::update_phase_name(from) + " -> " +
                                      xiaotu::update_phase_name(to);
            check(xiaotu::update_phase_transition_allowed(from, to), label.c_str());
            bool threw = false;
            try {
              xiaotu::ensure_update_phase_transition(from, to);
            } catch (const xiaotu::AppError& error) {
              threw = error.code() == "UPDATE_STATE_INVALID";
            }
            check(!threw, "ensure_update_phase_transition 误抛");
          }
        }
        // 下载时代旧名不再解析（引擎 load() 特判收敛）。
        UpdatePhase junk_phase = UpdatePhase::kIdle;
        check(!xiaotu::parse_update_phase("DOWNLOADING", junk_phase),
              "DOWNLOADING 不再解析");
        check(!xiaotu::parse_update_phase("INSTALLING", junk_phase),
              "INSTALLING 不再解析");

        for (const UpdatePhase phase : all4) {
          UpdatePhase parsed = UpdatePhase::kIdle;
          check(xiaotu::parse_update_phase(xiaotu::update_phase_name(phase), parsed) &&
                    parsed == phase,
                "状态名称往返失败");
        }
      }
}

}  // namespace xiaotu::test_update
