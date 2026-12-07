#include "xiaotu/relayup_bridge.h"

#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <system_error>

#include "xiaotu/log.h"
#include "xiaotu/platform.h"
#include "xiaotu/update.h"

#if defined(XIAOTU_WITH_RELAYUP)
#include "relayup/health.h"
#include "relayup/http.h"
#include "relayup/provider.h"
#include "relayup/update_manager.h"
#include "relayup/verifier.h"
#endif

#if defined(_WIN32) && defined(XIAOTU_WITH_RELAYUP)
#include <windows.h>
#include <softpub.h>
#include <wintrust.h>
#endif

namespace xiaotu {
namespace {

std::string env_value(const char* name) {
  const char* value = std::getenv(name);
  return value == nullptr ? std::string{} : std::string(value);
}

int env_int(const char* name, int fallback) {
  const std::string text = env_value(name);
  if (text.empty()) {
    return fallback;
  }
  try {
    return std::stoi(text);
  } catch (const std::exception&) {
    return fallback;
  }
}

bool env_flag(const char* name) {
  const std::string text = env_value(name);
  return text == "1" || text == "true" || text == "TRUE" || text == "yes";
}

// 更新器路径：环境变量优先，否则 <可执行文件目录>/relayup/relayup_app.exe。
// 配置加载与诊断共用同一套解析，避免两处判断不一致。
std::filesystem::path resolve_updater_path(const std::filesystem::path& executable) {
  const std::string updater_env = env_value("XIAOTU_RELAYUP_UPDATER");
  if (!updater_env.empty()) {
    return path_from_utf8(updater_env);
  }
  if (executable.empty()) {
    return {};
  }
  return executable.parent_path() / "relayup" / "relayup_app.exe";
}

#if defined(XIAOTU_WITH_RELAYUP)
bool feed_uses_http(const std::string& feed) {
  return feed.rfind("http://", 0) == 0 || feed.rfind("https://", 0) == 0;
}

bool strict_signature(const RelayupConfig& config) {
  return config.require_platform_signature || config.require_notarization ||
         config.require_signing_identity;
}

relayup::UpdateOptions build_update_options(const RelayupConfig& config) {
  relayup::UpdateOptions options;
  options.product = "xiaotu-inventory";
  options.work_root = config.work_root;
  options.state_file = config.work_root / "update-state.json";
  options.install_root = config.install_root;
  options.updater_exe = config.updater_exe;
  options.bootstrap_exe = config.bootstrap_exe;
  options.relaunch_exe = config.relaunch_exe;
  options.relaunch_args = config.relaunch_args;
  options.health_timeout = std::chrono::milliseconds(
      config.health_timeout_ms > 0 ? config.health_timeout_ms : 60000);
  options.keep_backups = config.keep_backups;
  options.manifest_public_key = config.public_key;
  options.require_platform_signature = config.require_platform_signature;
  options.require_notarization = config.require_notarization;
  options.require_signing_identity = config.require_signing_identity;
  return options;
}

std::unique_ptr<relayup::UpdateProvider> build_update_provider(const RelayupConfig& config,
                                                               bool feed_is_http) {
  if (!feed_is_http) {
    return std::make_unique<relayup::FileSystemProvider>(path_from_utf8(config.feed));
  }
  relayup::HttpProviderOptions http;
  http.manifest_url = config.feed;
  http.cache_root = config.work_root / "http-cache";
  // 本地测试允许 http，生产清单必须 https；这里不主动放宽。
  http.tls.require_https = true;
  http.tls.allow_insecure_localhost = true;
  return std::make_unique<relayup::HttpProvider>(std::move(http));
}

void log_verified_update(const relayup::UpdateInfo& info, bool strict) {
  log_info("relayup: 清单验签通过 version=" + info.version + " build=" +
           std::to_string(info.build) + " 平台签名=" +
           (strict ? std::string("required") : std::string("p0-unsigned")));
}

template <typename Checked>
bool check_update_result(const Checked& checked, RelayupUpdateOutcome& outcome) {
  if (!checked) {
    outcome.code = "RELAYUP_CHECK_FAILED";
    outcome.message = checked.error().message;
    return false;
  }
  if (!checked.value().available) {
    outcome.code = "NO_UPDATE";
    outcome.message = checked.value().unavailable_reason.empty()
                          ? "当前已是最新版本"
                          : checked.value().unavailable_reason;
    return false;
  }
  return true;
}

template <typename Staged>
bool stage_update_result(const Staged& staged, RelayupUpdateOutcome& outcome) {
  if (!staged) {
    outcome.code = "RELAYUP_STAGE_FAILED";
    outcome.message = staged.error().message;
    return false;
  }
  outcome.staged = true;
  outcome.update_id = staged.value().journal.update_id;
  return true;
}

template <typename Receipt>
bool apply_update_result(const Receipt& receipt, RelayupUpdateOutcome& outcome) {
  if (!receipt) {
    outcome.code = "RELAYUP_APPLY_FAILED";
    outcome.message = receipt.error().message;
    return false;
  }
  outcome.ok = true;
  outcome.updater_pid = receipt.value().updater_pid;
  return true;
}
#endif

}  // namespace

bool relayup_compiled() {
#if defined(XIAOTU_WITH_RELAYUP)
  return true;
#else
  return false;
#endif
}

RelayupDiagnostics relayup_diagnose(const std::filesystem::path& executable) {
  RelayupDiagnostics info;
  info.compiled = relayup_compiled();
#if defined(XIAOTU_RELAYUP_POLICY_STR)
  info.policy = XIAOTU_RELAYUP_POLICY_STR;
#else
  info.policy = "unknown";
#endif
  const std::filesystem::path updater = resolve_updater_path(executable);
  if (!updater.empty()) {
    info.updater_path = path_to_utf8(updater);
    std::error_code ignored;
    info.updater_present = std::filesystem::is_regular_file(updater, ignored);
  }
  return info;
}

bool relayup_load_config(const std::filesystem::path& data_dir,
                         const std::filesystem::path& executable, RelayupConfig& config,
                         std::string& error, RelayupConfigError& error_code) {
  config = RelayupConfig{};
  error.clear();
  error_code = RelayupConfigError::none;
  if (!relayup_compiled()) {
    error_code = RelayupConfigError::not_compiled;
    error =
        "当前构建未链接 relayup（构建时 XIAOTU_RELAYUP_POLICY 为 off 或未找到源码），"
        "本产物不支持自动更新；请发布携带 relayup 的完整安装包";
    return false;
  }
  if (executable.empty()) {
    error_code = RelayupConfigError::executable_unknown;
    error = "无法确定当前可执行文件路径，不能使用 relayup 更新";
    return false;
  }

  // 随包分发的默认值；环境变量只用于联调/灰度覆盖。
  constexpr const char* kDefaultFeed =
      "https://dl.xiaotu.online/xiaotu/updates/stable/relayup/manifest.json";
  config.feed = env_value("XIAOTU_RELAYUP_FEED");
  if (config.feed.empty()) {
    config.feed = kDefaultFeed;
  }
  config.public_key = env_value("XIAOTU_RELAYUP_PUBLIC_KEY");
#if defined(XIAOTU_RELAYUP_PUBKEY_BASE64)
  if (config.public_key.empty()) {
    config.public_key = XIAOTU_RELAYUP_PUBKEY_BASE64;
  }
#endif
  if (config.public_key.empty()) {
    error_code = RelayupConfigError::key_missing;
    error = "缺少 relayup 清单公钥（XIAOTU_RELAYUP_PUBLIC_KEY 或构建期 XIAOTU_RELAYUP_PUBKEY）";
    return false;
  }

  const std::filesystem::path updater = resolve_updater_path(executable);
  if (!std::filesystem::is_regular_file(updater)) {
    error_code = RelayupConfigError::updater_missing;
    error = "找不到 relayup 更新器：" + path_to_utf8(updater) +
            "（安装包应包含 relayup\\relayup_app.exe，请重新下载完整安装包）";
    return false;
  }
  config.updater_exe = updater;
  config.bootstrap_exe = path_from_utf8(env_value("XIAOTU_RELAYUP_BOOTSTRAP"));
  const std::string install_root = env_value("XIAOTU_RELAYUP_INSTALL_ROOT");
  config.install_root = install_root.empty() ? executable.parent_path()
                                             : path_from_utf8(install_root);
  config.relaunch_exe = env_value("XIAOTU_RELAYUP_RELAUNCH_EXE");
  if (config.relaunch_exe.empty()) {
    config.relaunch_exe = path_to_utf8(executable.filename());
  }
  const std::string work = env_value("XIAOTU_RELAYUP_WORK");
  config.work_root = work.empty() ? data_dir / "relayup" : path_from_utf8(work);
  config.health_timeout_ms = env_int("XIAOTU_RELAYUP_HEALTH_TIMEOUT_MS", 60000);
  config.keep_backups = env_int("XIAOTU_RELAYUP_KEEP_BACKUPS", 3);
  const bool strict = env_flag("XIAOTU_RELAYUP_STRICT_SIGNATURE");
  config.require_platform_signature = strict;
  config.require_notarization = strict;
  config.require_signing_identity = strict;
  return true;
}

PlatformSignatureInfo relayup_probe_platform_signature(
    const std::filesystem::path& payload) {
  PlatformSignatureInfo info;
#if defined(_WIN32) && defined(XIAOTU_WITH_RELAYUP)
  WINTRUST_FILE_INFO file_info{};
  file_info.cbStruct = sizeof(file_info);
  const std::wstring wide_path = payload.wstring();
  file_info.pcwszFilePath = wide_path.c_str();

  WINTRUST_DATA data{};
  data.cbStruct = sizeof(data);
  data.dwUIChoice = WTD_UI_NONE;
  data.fdwRevocationChecks = WTD_REVOKE_NONE;
  data.dwUnionChoice = WTD_CHOICE_FILE;
  data.pFile = &file_info;
  data.dwStateAction = WTD_STATEACTION_VERIFY;
  data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;

  GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
  const LONG status = ::WinVerifyTrust(nullptr, &policy, &data);
  data.dwStateAction = WTD_STATEACTION_CLOSE;
  (void)::WinVerifyTrust(nullptr, &policy, &data);

  info.status = static_cast<long>(status);
  if (status == ERROR_SUCCESS) {
    info.state = "signed";
    info.detail = "WinVerifyTrust 通过";
  } else if (status == TRUST_E_NOSIGNATURE || status == TRUST_E_SUBJECT_FORM_UNKNOWN ||
             status == TRUST_E_PROVIDER_UNKNOWN) {
    info.state = "unsigned";
    info.detail = "文件没有 Authenticode 签名（仅记录，不拒绝）";
  } else {
    info.state = "invalid";
    info.detail = "WinVerifyTrust 失败，仅记录不拒绝";
  }
#elif defined(XIAOTU_WITH_RELAYUP)
  (void)payload;
  info.state = "not_checked";
  info.detail = "非 Windows 构建，未采集 WinVerifyTrust";
#else
  (void)payload;
  info.state = "not_checked";
  info.detail = "当前构建未链接 relayup";
#endif
  return info;
}

bool relayup_handoff_active() {
#if defined(XIAOTU_WITH_RELAYUP)
  return relayup::health_handoff_active();
#else
  return false;
#endif
}

bool relayup_report_ready(int build, std::string& error) {
#if defined(XIAOTU_WITH_RELAYUP)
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

void relayup_report_failure(int build, const std::string& reason) {
#if defined(XIAOTU_WITH_RELAYUP)
  const auto reported = relayup::report_update_failure(build, reason);
  if (!reported) {
    log_warn("relayup 失败报告未送达：" + reported.error().message);
  }
#else
  (void)build;
  (void)reason;
#endif
}

RelayupUpdateOutcome relayup_run_update(const RelayupConfig& config,
                                        const RelayupPrepare& prepare) {
  RelayupUpdateOutcome outcome;
#if !defined(XIAOTU_WITH_RELAYUP)
  (void)config;
  (void)prepare;
  outcome.code = "RELAYUP_NOT_COMPILED";
  outcome.message = "当前构建未链接 relayup";
  return outcome;
#else
  const bool feed_is_http = feed_uses_http(config.feed);
  const bool strict = strict_signature(config);

  auto key = relayup::Ed25519Verifier::from_base64(config.public_key);
  if (!key) {
    outcome.code = "RELAYUP_KEY_INVALID";
    outcome.message = "relayup 清单公钥非法：" + key.error().message;
    return outcome;
  }

  relayup::UpdateOptions options = build_update_options(config);
  std::unique_ptr<relayup::UpdateProvider> provider =
      build_update_provider(config, feed_is_http);

  relayup::UpdateManager manager(
      options, std::move(provider),
      std::make_shared<relayup::Ed25519Verifier>(key.take()));

  const auto checked = manager.check(current_product_version(),
                                     static_cast<int>(current_build_number()));
  if (!check_update_result(checked, outcome)) {
    return outcome;
  }
  const relayup::UpdateInfo& info = checked.value().info;
  outcome.version = info.version;
  outcome.build = info.build;
  log_verified_update(info, strict);

  const auto staged = manager.download_and_stage(info);
  if (!stage_update_result(staged, outcome)) {
    return outcome;
  }

  std::string prepare_error;
  const bool archive = staged.value().journal.install_mode != "file";
  if (!prepare(info.version, info.build, outcome.update_id, staged.value().payload, archive,
               prepare_error)) {
    outcome.code = "RELAYUP_PREPARE_FAILED";
    outcome.message = prepare_error.empty() ? "更新准备失败" : prepare_error;
    return outcome;
  }

  const auto receipt = manager.apply_and_relaunch(staged.value());
  if (!apply_update_result(receipt, outcome)) {
    return outcome;
  }
  return outcome;
#endif
}

}  // namespace xiaotu
