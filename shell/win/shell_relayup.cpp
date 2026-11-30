#include "shell_relayup.h"

#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>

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

}  // namespace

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
                                             int current_build) {
  ShellRelayupOutcome outcome;
#if !defined(XIAOTU_SHELL_WITH_RELAYUP)
  (void)config;
  (void)current_version;
  (void)current_build;
  outcome.code = "RELAYUP_NOT_COMPILED";
  outcome.message = "当前构建未链接 relayup";
  return outcome;
#else
  const bool feed_is_http = config.feed_url.rfind("http://", 0) == 0 ||
                            config.feed_url.rfind("https://", 0) == 0;

  auto key = relayup::Ed25519Verifier::from_base64(config.public_key);
  if (!key) {
    outcome.code = "RELAYUP_KEY_INVALID";
    outcome.message = "relayup 清单公钥非法：" + key.error().message;
    return outcome;
  }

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

  std::unique_ptr<relayup::UpdateProvider> provider;
  if (feed_is_http) {
    relayup::HttpProviderOptions http;
    http.manifest_url = config.feed_url;
    http.cache_root = config.work_root / "http-cache";
    http.tls.require_https = true;
    http.tls.allow_insecure_localhost = true;
    provider = std::make_unique<relayup::HttpProvider>(std::move(http));
  } else {
    provider =
        std::make_unique<relayup::FileSystemProvider>(path_from_utf8(config.feed_url));
  }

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

  const relayup::UpdateInfo& info = checked.value().info;
  outcome.version = info.version;
  outcome.build = info.build;
  if (info.artifact.archive) {
    // P0 只支持单文件替换；archive 版本必须走 Inno 通道（发布端不要把它们写进壳 feed）。
    outcome.code = "RELAYUP_ARCHIVE_UNSUPPORTED";
    outcome.message = "壳 relayup feed 返回了目录产物，请改走 Inno 安装包";
    return outcome;
  }

  const auto staged = manager.download_and_stage(info);
  if (!staged) {
    outcome.code = "RELAYUP_STAGE_FAILED";
    outcome.message = staged.error().message;
    return outcome;
  }
  outcome.staged = true;
  outcome.update_id = staged.value().journal.update_id;

  const auto receipt = manager.apply_and_relaunch(staged.value());
  if (!receipt) {
    outcome.code = "RELAYUP_APPLY_FAILED";
    outcome.message = receipt.error().message;
    return outcome;
  }
  outcome.ok = true;
  outcome.updater_pid = receipt.value().updater_pid;
  return outcome;
#endif
}

}  // namespace xiaotu::shell
