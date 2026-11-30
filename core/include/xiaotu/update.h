#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace xiaotu {

// 四条版本线中的产品版本（SemVer）。构建号、schema、API 版本均为整数，
// 分别由 XIAOTU_BUILD、schema_migration、XIAOTU_API_VERSION 提供。
struct ProductVersion {
  int major = 0;
  int minor = 0;
  int patch = 0;
};

bool parse_product_version(std::string_view text, ProductVersion& out);
int compare_product_version(const ProductVersion& a, const ProductVersion& b);
std::string format_product_version(const ProductVersion& version);

// 当前二进制携带的版本信息。
const char* current_product_version();
std::int64_t current_build_number();
int current_api_version();

// 清单声明的升级路径：旧 schema 需要先升级到某个中间版本。
struct UpgradeStep {
  int schema = 0;
  std::string version;
  std::int64_t build = 0;
};

// 更新清单。字段语义见 docs/进销存技术方案.md 6.8（软件更新与版本演进）。
struct UpdateManifest {
  int manifest_version = 1;
  std::string key_id;
  std::string platform;  // macos / windows
  std::string channel;   // stable / beta
  std::string version;
  std::int64_t build = 0;
  std::string min_os;
  std::string url;
  std::string sha256;
  std::int64_t size = 0;
  std::string published_at;
  std::string release_notes_url;
  bool mandatory = false;
  std::string mandatory_reason;    // SECURITY / PROTOCOL / REGULATORY / MIN_SUPPORTED
  std::string mandatory_deadline;  // ISO 8601 UTC，可空
  int schema_min = 0;
  int schema_max = 0;
  int api_min = 0;
  int api_max = 0;
  int rollout_percent = 100;
  std::string signature;
  // 可选的升级路径，按 schema 升序；本地 schema 低于 schema_min 时用于指引中间版本。
  std::vector<UpgradeStep> upgrade_path;
  // v2 实际选中的产物角色（windows: setup / portable / shell / shell-tree；macos: dmg）。
  // 壳据此决定安装通道：shell → relayup 单文件替换；shell-tree → relayup 整树替换；
  // 其余走 Inno / 绿色包手动覆盖。
  std::string artifact_role;
};

struct ManifestError {
  std::string code;
  std::string message;
};

// 解析并校验清单；失败时返回 false，error 带稳定错误码。
// 不带 platform 的重载等价于 platform 为空：v1 清单照常解析；v2 清单校验全部
// 平台段，但只把第一个可用平台段拍平进 out（仅用于「结构 + 签名」预检）。
bool parse_manifest(const nlohmann::json& body, UpdateManifest& out, ManifestError& error);

// v2 统一清单（manifest.json）按 platform 拍平：取 platforms.<platform> 的版本、
// 产物与灰度字段填进 UpdateManifest。platform 为空时行为同上。
// prefer_portable=true 时 Windows 优先选 portable 绿色包（绿色版壳用），
// 默认 false 优先 setup 安装包（安装版壳用）。
// prefer_shell=true 时 Windows 优先选 shell（桌面壳单文件），供已链接 relayup 的壳使用；
// prefer_shell_tree=true 时进一步优先 shell-tree（绿色版整树归档），供绿色版壳使用。
// 清单没有对应产物时按原规则回落 setup / portable。
// v2 不再携带 schema/api 区间与 upgrade_path，判定时也不做这些拦截。
bool parse_manifest(const nlohmann::json& body, std::string_view platform, UpdateManifest& out,
                    ManifestError& error, bool prefer_portable = false,
                    bool prefer_shell = false, bool prefer_shell_tree = false);

// 解析清单中的可选字段 upgrade_path；非法时返回 false 并设 MANIFEST_UPGRADE_PATH_INVALID。
bool parse_upgrade_path(const nlohmann::json& path, std::vector<UpgradeStep>& out,
                        ManifestError& error);

// 选出中间版本：schema 严格大于 local_schema 且最接近的一步；没有则返回 nullopt。
// 服务端 evaluate_manifest 与 macOS 原生桥共用这一条规则，避免两套判定。
std::optional<UpgradeStep> select_intermediate_step(const std::vector<UpgradeStep>& path,
                                                    int local_schema);

struct UpdateQuery {
  std::string version;
  std::int64_t build = 0;
  std::string channel = "stable";
  std::string platform = "macos";
  int schema_version = 0;
  int api_version = 0;
  std::string os_version;  // 可空；用于 min_os 判断
  // 服务端自查更新时忽略 min_os：该字段描述桌面客户端的最低系统版本，
  // 与服务端所在机器无关，不能因为拿不到系统版本就判成 OS_UNSUPPORTED。
  bool ignore_min_os = false;
  std::string install_id;  // 随机 UUID，仅用于灰度分桶
  std::string skipped_version;
  std::int64_t skip_until_epoch = 0;  // 跳过期截止（UTC 秒）
};

struct UpdateDecision {
  bool update_available = false;
  bool mandatory = false;
  std::string code;    // NO_UPDATE / UPDATE_AVAILABLE / SKIPPED / INCOMPATIBLE_SCHEMA 等
  std::string reason;  // 强制原因；非强制为空
  // code == INTERMEDIATE_REQUIRED 时给出应先升级到的版本；其余情况为空。
  bool intermediate_required = false;
  UpgradeStep intermediate;
};

// now_epoch 为 UTC 秒。纯函数，便于测试注入时钟。
UpdateDecision evaluate_manifest(const UpdateManifest& manifest, const UpdateQuery& query,
                                 std::int64_t now_epoch);

// 灰度分桶：SHA-256(install_id + ":" + build) 前 4 字节 mod 100。
int rollout_bucket(std::string_view install_id, std::int64_t build);
bool rollout_allows(int percent, int bucket);

// ---- 原生桥接层复用的小判定（纯函数，便于 ctest 覆盖） ----

// 跳过天数合法范围：1–30 的整数。
bool valid_skip_days(int days);

// 清单检查失败后的退避间隔（秒）：第 1 次 1 分钟，第 2 次 10 分钟，之后 1 小时。
// 用失败次数而不是上次间隔，保证重启后仍能从持久化的计数恢复同一节奏。
std::int64_t check_retry_delay(int failures);

// install 桥方法的三种结果，对应 STARTED / UNAVAILABLE / NO_PENDING_UPDATE。
enum class InstallDecision { kStarted, kUnavailable, kNoPendingUpdate };

// 无安装器时优先返回不可用；有待安装版本（pending_build > current_build）才可启动安装。
InstallDecision decide_install(bool installer_available, std::int64_t pending_build,
                               std::int64_t current_build);

// 清单是否比本机新（三仓统一口径）：
//   version 更高，或 version 相同且远端 build > 本地 build；
//   本地 build <= 0（未注入构建号）时同版本不比 build。
bool is_update_newer(std::string_view remote_version, std::int64_t remote_build,
                     std::string_view local_version, std::int64_t local_build);

// target 严格高于 current 才算有新版本；任一侧无法解析时返回 false。
bool is_newer_product_version(std::string_view target, std::string_view current);

// 两个版本号相等（按 SemVer 解析后比较）；任一侧无法解析时返回 false。
bool is_same_product_version(std::string_view a, std::string_view b);

// 安装待处理版本的判定：按构建号比较（Windows / macOS 同一口径）。
InstallDecision decide_install(bool installer_available, std::int64_t pending_build,
                               std::int64_t current_build);

// resume 桥方法的结果：RESUMED / NOT_PAUSED。
enum class ResumeDecision { kResumed, kNotPaused };
ResumeDecision decide_resume(bool paused);

// 连续启动失败后的恢复判定：
//   validating_build == current_build 表示新版本仍在验证期（安装后首次运行）；
//   pending_build != 0 && pending_build != current_build 表示更高版本已下载但还没装上。
// 任一情况成立且失败次数达到 threshold 时进入恢复模式，提示回退或继续使用当前版本。
//
// 注意（2026-11-30）：本函数与下面的 should_enter_recovery_version 当前在运行时已无调用方。
// 单机版壳随 mote 模式收敛移除了自研恢复模式与一键回退，不再触发恢复；仅 tests/update_smoke.cpp
// 仍覆盖判定逻辑。是否保留未定（后续可能复用于恢复/诊断 UI，也可能清理），
// 见 docs/待决策清单.md 第 24 条。
bool should_enter_recovery(int launch_attempts, int threshold, std::int64_t validating_build,
                           std::int64_t current_build, std::int64_t pending_build);

// should_enter_recovery 的版本口径：macOS v2 使用。validating_version 等于当前版本
// 表示新版本仍在验证期；pending_version 高于当前版本表示更高版本已下载但还没装上。
bool should_enter_recovery_version(int launch_attempts, int threshold,
                                   std::string_view validating_version,
                                   std::string_view pending_version,
                                   std::string_view current_version);

// ISO 8601 UTC（YYYY-MM-DDTHH:MM:SSZ）与 epoch 互转；解析失败返回 nullopt。
std::optional<std::int64_t> parse_iso8601_utc(std::string_view text);

// 点分版本比较（如 "12.0" < "13.1"）；无法解析时按 0 处理。
int compare_dotted_version(std::string_view a, std::string_view b);

}  // namespace xiaotu
