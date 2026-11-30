#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace xiaotu {

// 服务侧 relayup v2 适配层。默认构建不链接 relayup，所有接口返回“不支持”；
// 仅当编译时打开 XIAOTU_WITH_RELAYUP 且运行时环境变量齐全时才走新路径，
// 已发布的 1.0.32 更新路径不受影响。
struct RelayupConfig {
  std::string feed;        // relayup 清单目录或 https 地址
  std::string public_key;  // 清单 Ed25519 公钥（base64，32 字节）
  std::filesystem::path updater_exe;
  std::filesystem::path bootstrap_exe;
  std::filesystem::path install_root;
  std::string relaunch_exe;
  std::filesystem::path work_root;
  std::vector<std::string> relaunch_args;
  int health_timeout_ms = 60000;
  int keep_backups = 3;
  // 严格模式：开启后要求平台签名/公证/签名身份；P0 默认关闭，
  // 清单 Ed25519 仍然强制校验，未签名状态写进意图标记与日志。
  bool require_platform_signature = false;
  bool require_notarization = false;
  bool require_signing_identity = false;
};

struct RelayupUpdateOutcome {
  bool ok = false;
  // prepare 是否被调用（即已下载并暂存、进入交接准备阶段）。
  bool staged = false;
  std::string code;
  std::string message;
  std::string version;
  int build = 0;
  std::string update_id;
  unsigned long long updater_pid = 0;
};

bool relayup_compiled();
bool relayup_handoff_active();

// 从环境变量加载 relayup 配置：
//   XIAOTU_RELAYUP_FEED / XIAOTU_RELAYUP_PUBLIC_KEY / XIAOTU_RELAYUP_UPDATER
//   XIAOTU_RELAYUP_INSTALL_ROOT / XIAOTU_RELAYUP_RELAUNCH_EXE / XIAOTU_RELAYUP_WORK
//   XIAOTU_RELAYUP_BOOTSTRAP / XIAOTU_RELAYUP_HEALTH_TIMEOUT_MS / XIAOTU_RELAYUP_KEEP_BACKUPS
//   XIAOTU_RELAYUP_STRICT_SIGNATURE=1（严格模式）
// 未配置 FEED 或公钥时返回 false，调用方继续走原有更新路径。
bool relayup_load_config(const std::filesystem::path& data_dir,
                         const std::filesystem::path& executable, RelayupConfig& config,
                         std::string& error);

// Windows 平台签名探测结果。P0 不购买代码签名证书：清单 Ed25519 是唯一硬门槛，
// WinVerifyTrust 只记录、不拒绝；严格模式仍由 relayup 的 require_* 开关控制。
struct PlatformSignatureInfo {
  // signed / unsigned / invalid / not_checked / not_applicable
  std::string state = "not_checked";
  long status = 0;  // WinVerifyTrust HRESULT（非 Windows 为 0）
  std::string detail;
};

// 对暂存后的可执行文件执行 WinVerifyTrust（仅 file 安装模式）。
// 结果用于写更新意图标记和日志，不改变接力策略。
PlatformSignatureInfo relayup_probe_platform_signature(const std::filesystem::path& payload);

// prepare 在暂存完成后、交接前调用，拿到新版本信息用于写意图标记与备份命名。
// 返回 false 时中止，不交接；apply 成功后调用方必须尽快退出进程。
using RelayupPrepare =
    std::function<bool(const std::string& version, int build, const std::string& update_id,
                       const std::filesystem::path& payload, bool archive, std::string& error)>;

// 检查 → 下载/暂存 → 调用 prepare() → apply_and_relaunch。
RelayupUpdateOutcome relayup_run_update(const RelayupConfig& config,
                                        const RelayupPrepare& prepare);

// 新进程业务探针通过后调用；仅在 health handoff 环境存在时生效。
bool relayup_report_ready(int build, std::string& error);
void relayup_report_failure(int build, const std::string& reason);

}  // namespace xiaotu
