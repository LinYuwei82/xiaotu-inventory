#include "shell_relayup.h"
#include "shell_tree_precheck.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#if defined(XIAOTU_SHELL_WITH_RELAYUP)
#include "relayup/health.h"
#include "relayup/http.h"
#include "relayup/provider.h"
#include "relayup/update_manager.h"
#include "relayup/verifier.h"
#endif

namespace xiaotu::shell {
namespace {

constexpr const char* kDefaultFeed =
    "https://dl.xiaotu.online/xiaotu/updates/stable/shell-relayup/manifest.json";
constexpr const char* kDefaultTreeFeed =
    "https://dl.xiaotu.online/xiaotu/updates/stable/shell-relayup-tree/manifest.json";

std::string env_value(const char* name) {
  const char* value = std::getenv(name);
  return value == nullptr ? std::string{} : std::string(value);
}

int env_int(const char* name, int fallback) {
  const std::string text = env_value(name);
  if (text.empty()) return fallback;
  try {
    return std::stoi(text);
  } catch (const std::exception&) {
    return fallback;
  }
}

std::filesystem::path path_from_utf8(const std::string& text) {
  return std::filesystem::path(
      std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

constexpr auto kActiveTreeWindow = std::chrono::minutes(10);

bool is_relayup_tree_dir(const std::filesystem::directory_entry& entry,
                         std::error_code& ec) {
  if (!entry.is_directory(ec)) return false;
  return entry.path().filename().wstring().rfind(L".relayup-xiaotu-shell-", 0) == 0;
}

bool is_stale_tree_dir(const std::filesystem::directory_entry& entry, bool apply_in_progress,
                       std::filesystem::file_time_type now) {
  if (!apply_in_progress) return true;
  std::error_code te;
  const auto mtime = entry.last_write_time(te);
  return !te && now - mtime >= kActiveTreeWindow;
}

bool newer_tree_dir_first(const std::filesystem::directory_entry& a,
                          const std::filesystem::directory_entry& b) {
  std::error_code ea, eb;
  const auto ta = a.last_write_time(ea);
  const auto tb = b.last_write_time(eb);
  if (ea || eb) return a.path().filename() < b.path().filename();
  if (ta != tb) return ta > tb;
  return a.path().filename() < b.path().filename();
}

// 更新进行中时，正在使用的事务目录没有被计入 stale（隐含保留 1 份），
// 因此历史目录能保留的数量要相应减 1，否则旧目录会一直留下。
int retained_backup_count(int keep, bool apply_in_progress) {
  const int effective = apply_in_progress ? keep - 1 : keep;
  return effective < 0 ? 0 : effective;
}

// relayup 每次整树更新会在安装根旁建一个 .relayup-<product>-<update_id> 事务目录，
// keep_backups>0 时提交后把旧树留在 old/ 里。relayup 只按单次事务决定删/留，
// 不会清理历史事务目录，长时间多次升级就会累积多份整树副本（每份几十 MB）。
// 这里在壳启动时收敛：只保留最近 keep 个完成的事务目录，其余整目录删除。
// 更新进行中（apply.lock 存在）时，只清理 10 分钟前的历史事务目录，
// 刚创建、正在换树的事务目录不会被误删。
void prune_stale_tree_backups(const std::filesystem::path& install_root,
                              const std::filesystem::path& work_root, int keep) {
  std::error_code ec;
  const bool apply_in_progress = std::filesystem::exists(work_root / "apply.lock", ec);
  const auto now = std::filesystem::file_time_type::clock::now();
  const auto parent = install_root.parent_path();
  if (parent.empty()) return;
  std::vector<std::filesystem::directory_entry> stale;
  for (std::filesystem::directory_iterator it(parent, ec), end; !ec && it != end;
       it.increment(ec)) {
    if (!is_relayup_tree_dir(*it, ec)) continue;
    if (!is_stale_tree_dir(*it, apply_in_progress, now)) continue;
    stale.push_back(*it);
  }
  if (ec || stale.empty()) return;
  const int retain = retained_backup_count(keep, apply_in_progress);
  if (stale.size() <= static_cast<std::size_t>(retain)) return;
  std::sort(stale.begin(), stale.end(), newer_tree_dir_first);
  const std::size_t retain_count = static_cast<std::size_t>(retain);
  for (std::size_t i = retain_count; i < stale.size(); ++i) {
    std::filesystem::remove_all(stale[i].path(), ec);
    ec.clear();
  }
}

}  // namespace

#if defined XIAOTU_SHELL_WITH_RELAYUP
namespace {

bool ensure_tree_writable(const ShellRelayupConfig& config, ShellRelayupOutcome& outcome) {
  std::string why;
  if (tree_directory_writable(config.install_root.parent_path(), why)) return true;
  outcome.code = "READONLY";
  outcome.message = why;
  return false;
}

relayup::UpdateOptions build_update_options(const ShellRelayupConfig& config) {
  relayup::UpdateOptions options;
  // 产品名独立：壳的 relayup 源与 server 完全分开，版本号、灰度、work_root 不共享。
  options.product = "xiaotu-shell";
  options.work_root = config.work_root;
  options.state_file = config.work_root / "update-state.json";
  options.install_root = config.install_root;
  options.updater_exe = config.updater_exe;
  options.relaunch_exe = config.relaunch_exe;
  options.health_timeout = std::chrono::milliseconds(
      config.health_timeout_ms > 0 ? config.health_timeout_ms : 60000);
  options.keep_backups = config.keep_backups;
  options.manifest_public_key = config.public_key;
  // 未签名分发：Ed25519 清单是唯一硬门槛；平台签名不强制（require_* 全关）。
  options.require_platform_signature = false;
  options.require_notarization = false;
  options.require_signing_identity = false;
  return options;
}

// 整树替换会把 install_root/relayup 一起挪走，更新器必须先复制到安装根之外。
// 必须在 UpdateManager 构造前改 options，manager 内部保存的是构造时的副本。
bool stage_tree_updater(const ShellRelayupConfig& config, relayup::UpdateOptions& options,
                        ShellRelayupOutcome& outcome) {
  std::error_code ec;
  const auto updater_dir = config.work_root / "updater";
  std::filesystem::create_directories(updater_dir, ec);
  if (ec) {
    outcome.code = "RELAYUP_UPDATER_COPY_FAILED";
    outcome.message = "无法创建更新器暂存目录：" + updater_dir.string();
    return false;
  }
  const auto copied_updater = updater_dir / "relayup_app.exe";
  std::filesystem::copy_file(config.updater_exe, copied_updater,
                             std::filesystem::copy_options::overwrite_existing, ec);
  if (ec) {
    outcome.code = "RELAYUP_UPDATER_COPY_FAILED";
    outcome.message = "无法复制 relayup 更新器：" + ec.message();
    return false;
  }
  options.updater_exe = copied_updater;
  return true;
}

std::unique_ptr<relayup::UpdateProvider> make_provider(const std::string& feed,
                                                       const std::filesystem::path& work_root,
                                                       bool feed_is_http) {
  if (feed_is_http) {
    relayup::HttpProviderOptions http;
    http.manifest_url = feed;
    http.cache_root = work_root / "http-cache";
    http.tls.require_https = true;
    http.tls.allow_insecure_localhost = true;
    return std::make_unique<relayup::HttpProvider>(std::move(http));
  }
  return std::make_unique<relayup::FileSystemProvider>(path_from_utf8(feed));
}

void stage_and_apply(relayup::UpdateManager& manager, const relayup::UpdateInfo& info,
                     bool tree_mode, const ShellRelayupConfig& config,
                     ShellRelayupOutcome& outcome) {
  outcome.version = info.version;
  outcome.build = info.build;
  if (info.artifact.archive != tree_mode) {
    // 配置与 feed 必须一致：安装版只吃单文件，绿色版只吃整树归档。
    outcome.code = "RELAYUP_MODE_MISMATCH";
    outcome.message = tree_mode ? "整树 feed 返回了单文件产物"
                                : "单文件 feed 返回了整树产物";
    return;
  }

  const auto staged = manager.download_and_stage(info);
  if (!staged) {
    outcome.code = "RELAYUP_STAGE_FAILED";
    outcome.message = staged.error().message;
    return;
  }
  outcome.staged = true;
  outcome.update_id = staged.value().journal.update_id;

  if (tree_mode) {
    // 用户文件保护 + payload 完整性：任何安装根里不在新树中的文件都会让整树
    // 替换把它挪进备份甚至最终丢掉，所以这里直接拒绝并回退手动覆盖。
    const auto pre = shell_tree_precheck(config.install_root, staged.value().payload,
                                         config.relaunch_exe);
    if (!pre.ok) {
      outcome.code = pre.code;
      outcome.message = pre.message;
      return;
    }
  }

  const auto receipt = manager.apply_and_relaunch(staged.value());
  if (!receipt) {
    outcome.code = "RELAYUP_APPLY_FAILED";
    outcome.message = receipt.error().message;
    return;
  }
  outcome.ok = true;
  outcome.updater_pid = receipt.value().updater_pid;
}

}  // namespace
#endif

bool shell_relayup_compiled() {
#if defined(XIAOTU_SHELL_WITH_RELAYUP)
  return true;
#else
  return false;
#endif
}

bool shell_relayup_configure(const std::filesystem::path& app_dir,
                             const std::filesystem::path& data_dir,
                             ShellRelayupConfig& config, std::string& error) {
  config = ShellRelayupConfig{};
  if (!shell_relayup_compiled()) {
    error = "当前构建未链接 relayup；壳更新回落 Inno / 绿色包通道";
    return false;
  }
  if (app_dir.empty()) {
    error = "无法确定壳可执行文件目录";
    return false;
  }

  config.feed_url = env_value("XIAOTU_SHELL_RELAYUP_FEED");
  if (config.feed_url.empty()) config.feed_url = kDefaultFeed;
  config.tree_feed_url = env_value("XIAOTU_SHELL_RELAYUP_TREE_FEED");
  if (config.tree_feed_url.empty()) config.tree_feed_url = kDefaultTreeFeed;
  config.public_key = env_value("XIAOTU_SHELL_RELAYUP_PUBLIC_KEY");
#if defined(XIAOTU_SHELL_RELAYUP_PUBKEY_BASE64)
  if (config.public_key.empty()) {
    config.public_key = XIAOTU_SHELL_RELAYUP_PUBKEY_BASE64;
  }
#endif
  if (config.public_key.empty()) {
    error = "缺少 relayup 清单公钥（XIAOTU_SHELL_RELAYUP_PUBLIC_KEY 或构建期公钥）";
    return false;
  }

  config.install_root = app_dir;
  const std::string updater_env = env_value("XIAOTU_SHELL_RELAYUP_UPDATER");
  config.updater_exe = updater_env.empty()
                           ? config.install_root / "relayup" / "relayup_app.exe"
                           : path_from_utf8(updater_env);
  std::error_code ec;
  if (!std::filesystem::is_regular_file(config.updater_exe, ec)) {
    error = "找不到 relayup 更新器：" + config.updater_exe.string() + "（" +
            ec.message() + "）";
    return false;
  }
  const std::string work = env_value("XIAOTU_SHELL_RELAYUP_WORK");
  config.work_root = work.empty() ? data_dir / "relayup-shell" : path_from_utf8(work);
  config.health_timeout_ms = env_int("XIAOTU_SHELL_RELAYUP_HEALTH_TIMEOUT_MS", 60000);
  config.keep_backups = env_int("XIAOTU_SHELL_RELAYUP_KEEP_BACKUPS", 1);
  prune_stale_tree_backups(config.install_root, config.work_root, config.keep_backups);
  return true;
}

bool shell_relayup_handoff_active() {
#if defined(XIAOTU_SHELL_WITH_RELAYUP)
  return relayup::health_handoff_active();
#else
  return false;
#endif
}

bool shell_relayup_report_ready(int build, std::string& error) {
#if defined(XIAOTU_SHELL_WITH_RELAYUP)
  const auto ready = relayup::report_update_ready(build);
  if (!ready) {
    error = ready.error().message;
    return false;
  }
  return true;
#else
  (void)build;
  error = "当前构建未链接 relayup";
  return false;
#endif
}

void shell_relayup_report_failure(int build, const std::string& reason) {
#if defined(XIAOTU_SHELL_WITH_RELAYUP)
  const auto reported = relayup::report_update_failure(build, reason);
  (void)reported;
#else
  (void)build;
  (void)reason;
#endif
}

ShellRelayupOutcome shell_relayup_run_update(const ShellRelayupConfig& config,
                                             const std::string& current_version,
                                             int current_build, bool tree_mode) {
  ShellRelayupOutcome outcome;
#if !defined(XIAOTU_SHELL_WITH_RELAYUP)
  (void)config;
  (void)current_version;
  (void)current_build;
  (void)tree_mode;
  outcome.code = "RELAYUP_NOT_COMPILED";
  outcome.message = "当前构建未链接 relayup";
  return outcome;
#else
  // 整树更新要在安装根父目录里做 rename：先做可写预检，避免下载完才失败。
  if (tree_mode && !ensure_tree_writable(config, outcome)) return outcome;

  const std::string& feed = tree_mode ? config.tree_feed_url : config.feed_url;
  const bool feed_is_http = feed.rfind("http://", 0) == 0 ||
                            feed.rfind("https://", 0) == 0;

  auto key = relayup::Ed25519Verifier::from_base64(config.public_key);
  if (!key) {
    outcome.code = "RELAYUP_KEY_INVALID";
    outcome.message = "relayup 清单公钥非法：" + key.error().message;
    return outcome;
  }

  relayup::UpdateOptions options = build_update_options(config);
  if (tree_mode && !stage_tree_updater(config, options, outcome)) return outcome;

  std::unique_ptr<relayup::UpdateProvider> provider =
      make_provider(feed, config.work_root, feed_is_http);
  relayup::UpdateManager manager(
      options, std::move(provider),
      std::make_shared<relayup::Ed25519Verifier>(key.take()));

  const auto checked = manager.check(current_version, current_build);
  if (!checked) {
    outcome.code = "RELAYUP_CHECK_FAILED";
    outcome.message = checked.error().message;
    return outcome;
  }
  if (!checked.value().available) {
    outcome.code = "NO_UPDATE";
    outcome.message = checked.value().unavailable_reason.empty()
                          ? "壳已是最新版本"
                          : checked.value().unavailable_reason;
    return outcome;
  }

  stage_and_apply(manager, checked.value().info, tree_mode, config, outcome);
  return outcome;
#endif
}

}  // namespace xiaotu::shell
