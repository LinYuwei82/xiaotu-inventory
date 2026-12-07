#include "xiaotu/platform.h"
#include "xiaotu/update_engine.h"

#include "xiaotu/update_state.h"

#include <random>
#include <utility>

#include "xiaotu/log.h"
#include "xiaotu/update_signature.h"

namespace xiaotu {
namespace {

// ---- 持久化读取小工具：字段缺失或类型不符时保持原值 ----

void get_str(const nlohmann::json& j, const char* key, std::string& out) {
  if (j.contains(key) && j[key].is_string()) out = j[key].get<std::string>();
}

void get_i64(const nlohmann::json& j, const char* key, std::int64_t& out) {
  if (j.contains(key) && j[key].is_number_integer()) out = j[key].get<std::int64_t>();
}

void get_int(const nlohmann::json& j, const char* key, int& out) {
  if (j.contains(key) && j[key].is_number_integer()) out = j[key].get<int>();
}

void get_bool(const nlohmann::json& j, const char* key, bool& out) {
  if (j.contains(key) && j[key].is_boolean()) out = j[key].get<bool>();
}

}  // namespace

// 落盘字段集合：status_json 与持久化共用同一 schema（统一口径，杜绝两套字段漂移）。
struct UpdateEngine::Persisted {
  UpdateState state = UpdateState::kIdle;
  std::string last_result;
  std::string last_error;
  std::int64_t last_check_epoch = 0;
  std::int64_t next_check_epoch = 0;
  int consecutive_failures = 0;
  std::string install_id;
  std::string channel;
  // 清单（待更新版本）
  std::string manifest_version;
  std::int64_t manifest_build = 0;
  std::string manifest_sha256;
  std::int64_t manifest_size = 0;
  std::string manifest_setup_url;
  std::string manifest_artifact_role;
  std::string notes_url;
  bool mandatory = false;
  std::string mandatory_reason;
  std::string mandatory_deadline;
  // 跳过
  std::string skipped_version;
  std::int64_t skip_until_epoch = 0;
};

const char* update_state_name(UpdateState state) {
  switch (state) {
    case UpdateState::kIdle:
      return "IDLE";
    case UpdateState::kChecking:
      return "CHECKING";
    case UpdateState::kUpdateAvailable:
      return "UPDATE_AVAILABLE";
    case UpdateState::kFailed:
      return "FAILED";
  }
  return "IDLE";
}

// 下载时代的旧状态名（DOWNLOADING/DONE/INSTALLING）不再进解析表；
// 引擎 load() 对旧落盘文件做收敛特判（见下方 kLegacyDownloadStates）。
bool update_state_from_name(std::string_view name, UpdateState& out) {
  if (name == "IDLE") out = UpdateState::kIdle;
  else if (name == "CHECKING") out = UpdateState::kChecking;
  else if (name == "UPDATE_AVAILABLE") out = UpdateState::kUpdateAvailable;
  else if (name == "FAILED") out = UpdateState::kFailed;
  else return false;
  return true;
}

namespace {

UpdatePhase phase_of(UpdateState state) {
  switch (state) {
    case UpdateState::kIdle:
      return UpdatePhase::kIdle;
    case UpdateState::kChecking:
      return UpdatePhase::kChecking;
    case UpdateState::kUpdateAvailable:
      return UpdatePhase::kUpdateAvailable;
    case UpdateState::kFailed:
      return UpdatePhase::kFailed;
  }
  return UpdatePhase::kIdle;
}

}  // namespace

void UpdateEngine::set_state_locked(UpdateState next) {
  ensure_update_phase_transition(phase_of(st_->state), phase_of(next));
  st_->state = next;
}


UpdateEngine::UpdateEngine(Deps deps, EngineConfig cfg)
    : deps_(deps), cfg_(std::move(cfg)), st_(std::make_shared<Persisted>()) {
  st_->install_id = cfg_.install_id;
  st_->channel = cfg_.channel;
}

UpdateEngine::~UpdateEngine() = default;

void UpdateEngine::configure(const std::string& manifest_url, const std::string& channel) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!manifest_url.empty()) cfg_.manifest_url = manifest_url;
  if (!channel.empty()) {
    cfg_.channel = channel;
    st_->channel = channel;
  }
}

void UpdateEngine::set_options(bool enabled, bool auto_check) {
  std::lock_guard<std::mutex> lock(mutex_);
  cfg_.enabled = enabled;
  cfg_.auto_check = auto_check;
  persist_locked();
}

std::int64_t UpdateEngine::now() const {
  return deps_.clock ? deps_.clock->now_epoch() : 0;
}

std::string UpdateEngine::cur_version() const {
  return cfg_.current_version.empty() ? std::string(current_product_version())
                                      : cfg_.current_version;
}

std::int64_t UpdateEngine::cur_build() const {
  return cfg_.current_build > 0 ? cfg_.current_build : current_build_number();
}

UpdateQuery UpdateEngine::build_query_locked() const {
  UpdateQuery q;
  q.version = cur_version();
  q.build = cur_build();
  q.channel = st_->channel;
  q.platform = cfg_.platform;
  q.schema_version = cfg_.schema_version;
  q.api_version = cfg_.api_version;
  q.os_version = cfg_.os_version;
  q.ignore_min_os = cfg_.ignore_min_os;
  q.install_id = st_->install_id;
  q.skipped_version = st_->skipped_version;
  q.skip_until_epoch = st_->skip_until_epoch;
  return q;
}

std::string UpdateEngine::build_status_json_locked() const {
  const std::int64_t t = now();
  nlohmann::json j;
  j["state"] = update_state_name(st_->state);
  j["version"] = st_->manifest_version;
  j["build"] = st_->manifest_build;
  // 兼容旧 updater_win.json 的键名：落盘用 manifest_*，前端契约用 version/build 别名。
  j["manifest_version"] = st_->manifest_version;
  j["manifest_build"] = st_->manifest_build;
  // 旧 win 壳前端契约（normalizeWinUpdateStatus）用 manifest_size 做总进度与待装大小；
  // 下载进度（bytes_*/pending_*）由壳的下载器合并补齐，引擎不再产出。
  j["manifest_size"] = st_->manifest_size;
  // retry_after：仅失败退避（手动冷却已移除），前端据此提示稍后重试。
  std::int64_t retry = 0;
  if (st_->consecutive_failures > 0) {
    retry = st_->next_check_epoch - t;
  }
  j["retry_after"] = retry > 0 ? retry : 0;
  j["last_error"] = st_->last_error;
  j["last_result"] = st_->last_result;
  j["consecutive_failures"] = st_->consecutive_failures;
  j["channel"] = st_->channel;
  j["install_id"] = st_->install_id;
  j["mandatory"] = st_->mandatory;
  j["mandatory_reason"] = st_->mandatory_reason;
  j["mandatory_deadline"] = st_->mandatory_deadline;
  j["notes_url"] = st_->notes_url;
  j["last_check_epoch"] = st_->last_check_epoch;
  j["next_check_epoch"] = st_->next_check_epoch;
  j["skipped_version"] = st_->skipped_version;
  j["skip_until_epoch"] = st_->skip_until_epoch;
  j["manifest_sha256"] = st_->manifest_sha256;
  j["manifest_setup_url"] = st_->manifest_setup_url;
  j["manifest_artifact_role"] = st_->manifest_artifact_role;
  j["enabled"] = cfg_.enabled;
  j["auto_check"] = cfg_.auto_check;
  return j.dump(2);
}

void UpdateEngine::persist_locked() {
  if (!deps_.store) return;
  std::string err;
  deps_.store->save(build_status_json_locked(), err);  // 落盘失败不影响内存状态
}

void UpdateEngine::clear_manifest_locked() {
  st_->manifest_version.clear();
  st_->manifest_build = 0;
  st_->manifest_sha256.clear();
  st_->manifest_size = 0;
  st_->manifest_setup_url.clear();
  st_->manifest_artifact_role.clear();
  st_->notes_url.clear();
  st_->mandatory = false;
  st_->mandatory_reason.clear();
  st_->mandatory_deadline.clear();
}

void UpdateEngine::fail_check_locked(std::int64_t now_epoch, const std::string& error) {
  st_->consecutive_failures++;
  st_->next_check_epoch = now_epoch + check_retry_delay(st_->consecutive_failures);
  st_->last_result = "CHECK_FAILED";
  st_->last_error = error;
  set_state_locked(UpdateState::kFailed);
  persist_locked();
}

void UpdateEngine::load() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string text;
  std::string err;
  if (deps_.store && deps_.store->load(text, err) && !text.empty()) {
    try {
      const auto j = nlohmann::json::parse(text);
      std::string state_name;
      get_str(j, "state", state_name);
      get_str(j, "last_result", st_->last_result);
      get_str(j, "last_error", st_->last_error);
      get_i64(j, "last_check_epoch", st_->last_check_epoch);
      get_i64(j, "next_check_epoch", st_->next_check_epoch);
      get_int(j, "consecutive_failures", st_->consecutive_failures);
      // 落盘的 install_id 优先（灰度分桶必须跨重启稳定）。
      std::string persisted_id;
      get_str(j, "install_id", persisted_id);
      if (!persisted_id.empty()) st_->install_id = persisted_id;
      get_str(j, "channel", st_->channel);
      get_str(j, "manifest_version", st_->manifest_version);
      get_i64(j, "manifest_build", st_->manifest_build);
      get_str(j, "manifest_sha256", st_->manifest_sha256);
      get_i64(j, "manifest_size", st_->manifest_size);
      get_str(j, "manifest_setup_url", st_->manifest_setup_url);
      get_str(j, "manifest_artifact_role", st_->manifest_artifact_role);
      get_str(j, "notes_url", st_->notes_url);
      get_bool(j, "mandatory", st_->mandatory);
      get_str(j, "mandatory_reason", st_->mandatory_reason);
      get_str(j, "mandatory_deadline", st_->mandatory_deadline);
      get_str(j, "skipped_version", st_->skipped_version);
      get_i64(j, "skip_until_epoch", st_->skip_until_epoch);
      // 状态：下载时代的旧落盘状态名（1.0.x 引擎自管下载时期写入）已不进解析表。
      // 只要有待更新 manifest，一律收敛为 UPDATE_AVAILABLE（下载中断 / 已下载 /
      // 安装中断统一回到「可下载」）；下载残键（bytes_*/pending_*）直接忽略，
      // 已下载文件由壳下载器按 download_reusable 复用判定接管（同目录同名约定，
      // 不重下）。开关位（enabled/auto_check）随状态落盘，重启后必须恢复；
      // prefetch 键已移至壳下载器（updater_download.json），这里的残键忽略。
      const bool legacy_download_state =
          state_name == "DOWNLOADING" || state_name == "DONE" || state_name == "INSTALLING";
      if (legacy_download_state) {
        st_->state = st_->manifest_version.empty() ? UpdateState::kIdle
                                                   : UpdateState::kUpdateAvailable;
      } else if (!state_name.empty()) {
        update_state_from_name(state_name, st_->state);
      }
      get_bool(j, "enabled", cfg_.enabled);
      get_bool(j, "auto_check", cfg_.auto_check);
    } catch (...) {
      // 文件损坏：按空状态起步，下次 persist 会覆盖。
    }
  }
  // 残留清理：清单版本已被本机覆盖（装完没清）→ 清掉，前端不再误报「待安装」。
  if (!st_->manifest_version.empty() &&
      !is_update_newer(st_->manifest_version, st_->manifest_build, cur_version(), cur_build())) {
    clear_manifest_locked();
    set_state_locked(UpdateState::kIdle);
  }
  // 从未检查过（新装/迁移）：first_check_delay 秒后做首轮检查，
  // 避免新装用户等满一个完整周期；<=0 表示立即可查（win 壳口径）。
  if (st_->next_check_epoch <= 0) {
    st_->next_check_epoch = now() + cfg_.first_check_delay_seconds;
  }
  persist_locked();
}

namespace {

struct FetchedManifest {
  bool ok = false;
  std::string error;
  UpdateManifest manifest;
};

FetchedManifest fetch_manifest(ITransport* transport, const std::string& url,
                               const std::string& platform, const std::string& public_key,
                               const ArtifactPrefs& prefs) {
  FetchedManifest out;
  std::string body;
  if (!transport->fetch(url, body, out.error)) {
    return out;
  }
  nlohmann::json body_json;
  try {
    body_json = nlohmann::json::parse(body);
  } catch (...) {
    out.error = "MANIFEST_JSON_INVALID";
    return out;
  }
  if (!public_key.empty() && !verify_manifest_signature(body_json, public_key)) {
    out.error = "MANIFEST_SIGNATURE_INVALID";
    return out;
  }
  ManifestError merr;
  if (!parse_manifest(body_json, platform, out.manifest, merr, prefs)) {
    out.error = merr.code.empty() ? "MANIFEST_INVALID" : merr.code;
    return out;
  }
  out.ok = true;
  return out;
}

std::int64_t schedule_next_check(std::int64_t t, const EngineConfig& cfg) {
  std::int64_t next = t + cfg.auto_check_interval_seconds;
  if (cfg.auto_check_jitter_seconds > 0) {
    // 24h±Nh 抖动（mac 壳口径）：避免全网同一时刻打 CDN。
    static thread_local std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<std::int64_t> dist(-cfg.auto_check_jitter_seconds,
                                                     cfg.auto_check_jitter_seconds);
    next += dist(rng);
  }
  return next;
}

// 灰度可观测：与 server 同一口径记录命中原因（WHITELIST / RANDOM / MANDATORY），
// 事后可从壳日志核对某台设备为什么升级。100% 且非白名单命中属于常态，不记。
void log_rollout_decision(const UpdateDecision& dec, const UpdateManifest& manifest,
                          const std::string& install_id) {
  if (dec.update_available &&
      (manifest.rollout_percent < 100 || dec.rollout_reason == "WHITELIST")) {
    log_info("更新命中：install_id=" + install_id + " version=" + manifest.version +
             " build=" + std::to_string(manifest.build) + " bucket=" +
             std::to_string(dec.rollout_bucket) + " percent=" +
             std::to_string(dec.rollout_percent) + " reason=" + dec.rollout_reason);
    return;
  }
  if (dec.code != "NOT_IN_ROLLOUT") {
    return;
  }
  const std::string message = "更新未命中灰度：install_id=" + install_id +
                              " version=" + manifest.version + " build=" +
                              std::to_string(manifest.build) + " bucket=" +
                              std::to_string(dec.rollout_bucket) + " percent=" +
                              std::to_string(dec.rollout_percent) +
                              " reason=" + dec.rollout_reason;
  // 0 档停量必须显式可见；随机桶未命中只记 Debug。
  if (dec.rollout_reason == "ROLLOUT_ZERO_BLOCKED") {
    log_info(message);
  } else {
    log_debug(message);
  }
}

}  // namespace

bool UpdateEngine::check(bool manual, const ArtifactPrefs& prefs) {
  std::int64_t t = now();
  std::string url;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!manual && t < st_->next_check_epoch) {
      // 自动检查：间隔与失败退避都收敛到 next_check_epoch 一个门槛。
      return false;
    }
    if (!deps_.transport || cfg_.manifest_url.empty()) {
      fail_check_locked(t, deps_.transport ? "MANIFEST_URL_EMPTY" : "NO_TRANSPORT");
      return false;
    }
    url = cfg_.manifest_url;
    set_state_locked(UpdateState::kChecking);
    st_->last_check_epoch = t;
    st_->last_error.clear();
    persist_locked();
  }

  // 慢 I/O 与纯判定都在锁外/锁内分两段：fetch 不持锁，判定持锁。
  const FetchedManifest fetched =
      fetch_manifest(deps_.transport, url, cfg_.platform, cfg_.public_key_base64, prefs);

  t = now();
  std::lock_guard<std::mutex> lock(mutex_);
  if (!fetched.ok) {
    fail_check_locked(t, fetched.error);
    return false;
  }
  st_->consecutive_failures = 0;
  st_->next_check_epoch = schedule_next_check(t, cfg_);

  const UpdateManifest& manifest = fetched.manifest;
  st_->manifest_version = manifest.version;
  st_->manifest_build = manifest.build;
  st_->manifest_sha256 = manifest.sha256;
  st_->manifest_size = manifest.size;
  st_->manifest_setup_url = manifest.url;
  st_->manifest_artifact_role = manifest.artifact_role;
  st_->notes_url = manifest.release_notes_url;
  st_->mandatory = manifest.mandatory;
  st_->mandatory_reason = manifest.mandatory_reason;
  st_->mandatory_deadline = manifest.mandatory_deadline;
  // 清单上的包变化（sha/地址）只体现在 manifest_* 字段里；已下载旧包的
  // 清理由壳下载器 sync_with_manifest 承接（引擎规则 1 的壳侧等价物）。

  const UpdateQuery q = build_query_locked();
  const UpdateDecision dec = evaluate_manifest(manifest, q, t);
  log_rollout_decision(dec, manifest, q.install_id.empty() ? "-" : q.install_id);
  // 两壳旧口径：可用更新一律记 UPDATE_AVAILABLE（前端只认这个码），
  // 强制与否由 mandatory 字段表达；evaluate_manifest 的 UPDATE_REQUIRED
  // 仅服务端自查使用，透传会让壳把强制更新误判成「无更新」。
  st_->last_result = dec.update_available ? "UPDATE_AVAILABLE" : dec.code;
  if (!dec.update_available) {
    // 无可用更新（含已装覆盖/跳过/不在灰度）：清掉待更新信息，保留 skipped_*。
    clear_manifest_locked();
    set_state_locked(UpdateState::kIdle);
    st_->last_error.clear();
    persist_locked();
    return true;
  }
  set_state_locked(UpdateState::kUpdateAvailable);
  st_->last_error.clear();
  persist_locked();
  return true;
}

bool UpdateEngine::skip_version(const std::string& version, int days) {
  if (!valid_skip_days(days) || version.empty()) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  st_->skipped_version = version;
  st_->skip_until_epoch = now() + static_cast<std::int64_t>(days) * 86400;
  clear_manifest_locked();
  set_state_locked(UpdateState::kIdle);
  st_->last_result = "SKIPPED";
  st_->last_error.clear();
  persist_locked();
  return true;
}

bool UpdateEngine::skip_current(int days) {
  std::string version;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (st_->manifest_version.empty()) return false;
    version = st_->manifest_version;
  }
  return skip_version(version, days);
}

void UpdateEngine::invalidate_schedule() {
  std::lock_guard<std::mutex> lock(mutex_);
  st_->next_check_epoch = 0;
  persist_locked();
}

std::string UpdateEngine::status_json() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return build_status_json_locked();
}

nlohmann::json UpdateEngine::status() const {
  return nlohmann::json::parse(status_json(), nullptr, false);
}

UpdateState UpdateEngine::state() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return st_->state;
}

}  // namespace xiaotu
