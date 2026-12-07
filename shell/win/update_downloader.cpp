#include "update_downloader.h"

#include <windows.h>

#include <cstdio>
#include <system_error>

#include "download_prune.h"
#include "host_contract.h"
#include "shell_paths.h"
#include "win_encoding/encoding.h"
#include "xiaotu/log.h"

namespace fs = std::filesystem;

namespace xiaotu::updater {
namespace {

void remove_quiet(const fs::path& path) {
  std::error_code ec;
  fs::remove(path, ec);
}

fs::path part_path_of(const fs::path& path) {
  fs::path out = path;
  out += ".part";
  return out;
}

void read_string_field(const nlohmann::json& j, const char* key, std::string& out) {
  const auto it = j.find(key);
  if (it != j.end() && it->is_string()) out = it->get<std::string>();
}

void read_int_field(const nlohmann::json& j, const char* key, std::int64_t& out) {
  const auto it = j.find(key);
  if (it != j.end() && it->is_number_integer()) out = it->get<std::int64_t>();
}

void read_bool_field(const nlohmann::json& j, const char* key, bool& out, bool* present = nullptr) {
  const auto it = j.find(key);
  const bool found = it != j.end() && it->is_boolean();
  if (present) *present = found;
  if (found) out = it->get<bool>();
}

}  // namespace

fs::path ShellDownloader::state_path() const {
  return fs::path(xiaotu::shell::app_data_dir()) /
         fs::path(win_encoding::utf8_to_wide(xiaotu::host::kWinUpdaterDownloadFile));
}

void ShellDownloader::persist_locked() {
  nlohmann::json j = {
      {"state", xiaotu::shell::download_phase_name(phase_.load())},
      {"bytes_done", bytes_done_},
      {"bytes_total", bytes_total_},
      {"pending_path", pending_path_},
      {"pending_size", pending_size_},
      {"downloaded_sha256", downloaded_sha256_},
      {"last_result", last_result_},
      {"last_error", last_error_},
      {"prefetch", prefetch_},
  };
  FILE* f = nullptr;
  _wfopen_s(&f, state_path().c_str(), L"wb, ccs=UTF-8");
  if (!f) return;  // 落盘失败不影响内存状态
  const std::string text = j.dump(2);
  fwrite(text.data(), 1, text.size(), f);
  fclose(f);
}

void ShellDownloader::restore_fields_locked(const nlohmann::json& j) {
  std::string state_name;
  read_string_field(j, "state", state_name);
  DownloadPhase parsed = DownloadPhase::kIdle;
  if (xiaotu::shell::download_phase_from_name(state_name, parsed)) phase_ = parsed;
  read_int_field(j, "bytes_done", bytes_done_);
  read_int_field(j, "bytes_total", bytes_total_);
  read_string_field(j, "pending_path", pending_path_);
  read_int_field(j, "pending_size", pending_size_);
  read_string_field(j, "downloaded_sha256", downloaded_sha256_);
  read_string_field(j, "last_result", last_result_);
  read_string_field(j, "last_error", last_error_);
}

bool ShellDownloader::restore_done_valid_locked(bool* existed) const {
  const fs::path pending =
      pending_path_.empty() ? fs::path() : fs::path(win_encoding::utf8_to_wide(pending_path_));
  std::error_code ec;
  const bool exists = !pending.empty() && fs::exists(pending, ec);
  *existed = exists;
  std::int64_t actual_size = 0;
  std::string actual_sha;
  if (exists) {
    const auto size = fs::file_size(pending, ec);
    if (!ec) actual_size = static_cast<std::int64_t>(size);
    // 没有记录 sha 时只用大小核对，省掉一次整包哈希。
    if (!downloaded_sha256_.empty()) actual_sha = sha256_file(pending.wstring());
  }
  return xiaotu::shell::download_done_state_valid(exists, actual_size, actual_sha,
                                                  pending_size_, downloaded_sha256_);
}

void ShellDownloader::reset_invalid_done_locked(bool existed) {
  const fs::path pending =
      pending_path_.empty() ? fs::path() : fs::path(win_encoding::utf8_to_wide(pending_path_));
  if (existed) remove_quiet(pending);
  if (!pending.empty()) remove_quiet(part_path_of(pending));
  phase_ = DownloadPhase::kIdle;
  bytes_done_ = 0;
  bytes_total_ = 0;
  pending_path_.clear();
  pending_size_ = 0;
  downloaded_sha256_.clear();
  last_result_.clear();
  persist_locked();
}

bool ShellDownloader::converge_restored_state_locked() {
  const auto phase = phase_.load();
  // 收敛：下载中被杀 → 回 IDLE 可重下（bytes 清零）；取消同样回 IDLE。
  if (phase == DownloadPhase::kRunning || phase == DownloadPhase::kCanceled) {
    phase_ = DownloadPhase::kIdle;
    bytes_done_ = 0;
    pending_path_.clear();
    pending_size_ = 0;
    persist_locked();
    return true;
  }
  // DONE 但文件已丢 / 大小或 SHA256 与落盘记录不符（被杀软隔离、截断、
  // 同名替换）→ 删掉坏包并回 IDLE。若不校验，phase_ 停在 DONE，download()
  // 要求 IDLE 会直接拒绝，安装只能卡在 FAILED，坏文件与 .part 也无人清理。
  if (phase == DownloadPhase::kDone) {
    bool existed = false;
    if (!restore_done_valid_locked(&existed)) {
      reset_invalid_done_locked(existed);
      return true;
    }
  }
  return false;
}

void ShellDownloader::migrate_prefetch_locked() {
  // 引擎收缩前 prefetch 开关落在引擎状态文件里（updater_win.json）；
  // 下载状态文件里没有这个键时迁移一次，之后以本文件为准。
  FILE* ef = nullptr;
  _wfopen_s(&ef,
            (fs::path(xiaotu::shell::app_data_dir()) /
             fs::path(win_encoding::utf8_to_wide(xiaotu::host::kWinUpdaterStateFile)))
                .c_str(),
            L"rb, ccs=UTF-8");
  if (ef) {
    fseek(ef, 0, SEEK_END);
    const long size = ftell(ef);
    fseek(ef, 0, SEEK_SET);
    if (size > 0) {
      std::string text(static_cast<std::size_t>(size), '\0');
      const size_t got = fread(text.data(), 1, text.size(), ef);
      text.resize(got);
      const auto j = nlohmann::json::parse(text, nullptr, false);
      if (!j.is_discarded() && j.is_object()) read_bool_field(j, "prefetch", prefetch_);
    }
    fclose(ef);
  }
  persist_locked();
}

void ShellDownloader::load_persisted() {
  state_corrupt_ = false;
  FILE* f = nullptr;
  _wfopen_s(&f, state_path().c_str(), L"rb, ccs=UTF-8");
  if (!f) return;
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size <= 0) {
    fclose(f);
    // 正常落盘不会写出空文件；空文件与解析失败同按损坏处理（跳过目录清理）。
    state_corrupt_ = true;
    return;
  }
  std::string text(static_cast<std::size_t>(size), '\0');
  const size_t got = fread(text.data(), 1, text.size(), f);
  fclose(f);
  text.resize(got);
  const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    state_corrupt_ = true;  // 损坏文件按空状态起步，并禁止本轮目录清理
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  restore_fields_locked(j);
  bool had_prefetch = false;
  read_bool_field(j, "prefetch", prefetch_, &had_prefetch);
  if (converge_restored_state_locked()) return;
  if (!had_prefetch) migrate_prefetch_locked();
}

void ShellDownloader::mark_reused_locked(const fs::path& dest, std::int64_t actual_size,
                                        std::int64_t expect_size,
                                        const std::string& expect_sha256) {
  phase_ = DownloadPhase::kDone;
  bytes_done_ = expect_size > 0 ? expect_size : actual_size;
  bytes_total_ = bytes_done_;
  pending_path_ = win_encoding::path_to_utf8(dest);
  pending_size_ = bytes_done_;
  downloaded_sha256_ = expect_sha256;
  last_result_ = "DOWNLOADED";
  last_error_.clear();
  persist_locked();
}

void ShellDownloader::start_transfer_locked(std::int64_t expect_size) {
  cancel_flag_ = false;
  bytes_done_ = 0;
  bytes_total_ = expect_size;
  pending_path_.clear();
  pending_size_ = 0;
  downloaded_sha256_.clear();
  last_result_ = "DOWNLOAD_STARTED";
  last_error_.clear();
  persist_locked();  // 规则 4：进入下载即落盘一次
}

bool ShellDownloader::handle_chunk(FILE* file, const std::string& chunk,
                                   std::int64_t* downloaded, std::int64_t* total,
                                   std::int64_t* last_persist_epoch) {
  if (cancel_flag_.load()) return false;
  fwrite(chunk.data(), 1, chunk.size(), file);
  *downloaded += static_cast<std::int64_t>(chunk.size());
  // 进度节流落盘：内存进度照常更新，同一秒内不重复写盘。
  const auto now_epoch = static_cast<std::int64_t>(::GetTickCount64() / 1000);
  std::lock_guard<std::mutex> lock(mutex_);
  bytes_done_ = *downloaded;
  if (*total > 0) bytes_total_ = *total;
  if (xiaotu::shell::should_persist_progress(now_epoch, *last_persist_epoch)) {
    *last_persist_epoch = now_epoch;
    persist_locked();
  }
  return true;
}

void ShellDownloader::fail_download_locked(const std::string& result,
                                           const std::string& error) {
  phase_ = DownloadPhase::kFailed;
  last_result_ = result;
  last_error_ = error;
  persist_locked();
}

void ShellDownloader::fail_network_locked(const std::string& code,
                                          const std::string& detail, bool canceled) {
  bytes_done_ = 0;
  phase_ = DownloadPhase::kFailed;
  last_result_ = canceled ? "CANCELED" : "DOWNLOAD_FAILED";
  if (!canceled) last_error_ = code + (detail.empty() ? "" : ":" + detail);
  persist_locked();
}

void ShellDownloader::mark_downloaded_locked(const fs::path& dest,
                                             std::int64_t actual_size,
                                             std::int64_t expect_size,
                                             const std::string& expect_sha256) {
  phase_ = DownloadPhase::kDone;
  pending_path_ = win_encoding::path_to_utf8(dest);
  pending_size_ = expect_size > 0 ? expect_size : actual_size;
  bytes_done_ = pending_size_;
  bytes_total_ = pending_size_;
  downloaded_sha256_ = expect_sha256;
  last_result_ = "DOWNLOADED";
  last_error_.clear();
  persist_locked();
}

bool ShellDownloader::verify_downloaded_file(const fs::path& dest,
                                              const std::wstring& dest_w,
                                              std::int64_t expect_size,
                                              const std::string& expect_sha256,
                                              std::int64_t* actual_size) {
  const std::string actual_sha = sha256_file(dest_w);
  std::error_code ec;
  const auto size = fs::file_size(dest, ec);
  *actual_size = ec ? 0 : static_cast<std::int64_t>(size);
  if (xiaotu::shell::download_reusable(true, *actual_size, expect_size, actual_sha,
                                        expect_sha256)) {
    return true;
  }
  remove_quiet(dest);
  std::lock_guard<std::mutex> lock(mutex_);
  fail_download_locked("VERIFY_FAILED",
                       expect_sha256.empty() ? "SIZE_MISMATCH" : "SHA256_MISMATCH");
  return false;
}

bool ShellDownloader::transfer_file(const std::string& url, const fs::path& dest,
                                    const std::wstring& dest_w, const std::wstring& part_w,
                                    std::int64_t expect_size,
                                    const std::string& expect_sha256) {
  // 规则 3：先清掉上次崩溃留下的 dest / dest.part。
  remove_quiet(dest);
  remove_quiet(part_path_of(dest));

  FILE* file = nullptr;
  _wfopen_s(&file, part_w.c_str(), L"wb");
  if (!file) {
    std::lock_guard<std::mutex> lock(mutex_);
    fail_download_locked("DOWNLOAD_FAILED", "FILE_OPEN");
    return false;
  }

  std::int64_t downloaded = 0;
  std::int64_t total = 0;
  std::int64_t last_persist_epoch = -1;
  std::string body_unused;  // 逐块写文件，不累积
  std::string code, detail;
  const auto on_chunk = [&](const std::string& chunk) -> bool {
    return handle_chunk(file, chunk, &downloaded, &total, &last_persist_epoch);
  };
  const bool ok = winhttp_get(url, body_unused, code, detail, &total, on_chunk);
  fclose(file);
  if (total > 0) {
    std::lock_guard<std::mutex> lock(mutex_);
    bytes_total_ = total;
  }
  if (!ok) {
    // 规则 3：失败/取消必须删掉半截文件。
    remove_quiet(part_w);
    const bool canceled = cancel_flag_.load();
    std::lock_guard<std::mutex> lock(mutex_);
    // 与旧引擎一致：取消也记 FAILED 可立即重下；kCanceled 只用于落盘恢复口径。
    fail_network_locked(code, detail, canceled);
    return false;
  }

  remove_quiet(dest);
  if (_wrename(part_w.c_str(), dest_w.c_str()) != 0) {
    remove_quiet(part_w);
    std::lock_guard<std::mutex> lock(mutex_);
    fail_download_locked("DOWNLOAD_FAILED", "RENAME_FAILED");
    return false;
  }

  // 下载完成后校验（规则 2 等价物）：存在 + 大小 + SHA256。
  std::int64_t actual_size = 0;
  if (!verify_downloaded_file(dest, dest_w, expect_size, expect_sha256, &actual_size)) {
    return false;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  mark_downloaded_locked(dest, actual_size, expect_size, expect_sha256);
  return true;
}

bool ShellDownloader::download(const std::string& url, std::int64_t expect_size,
                               const std::string& expect_sha256,
                               const fs::path& download_dir) {
  // 窄串文件名先转宽再拼路径：URL 里出现中文文件名时不走 ANSI 代码页。
  const fs::path dest =
      download_dir / fs::path(win_encoding::utf8_to_wide(xiaotu::shell::basename_from_url(url)));
  const std::wstring dest_w = dest.wstring();

  // 占位：只有 IDLE 才允许进入下载（重入直接拒绝）。phase_ 是原子量，
  // 先占位再做事，锁外完成文件检查与哈希（大文件哈希不能挡 status_patch）。
  DownloadPhase expected = DownloadPhase::kIdle;
  if (!phase_.compare_exchange_strong(expected, DownloadPhase::kRunning)) return false;

  std::error_code ec;
  const bool exists = fs::exists(dest, ec);
  std::int64_t actual_size = 0;
  if (exists) {
    const auto size = fs::file_size(dest, ec);
    if (!ec) actual_size = static_cast<std::int64_t>(size);
  }
  const std::string actual_sha =
      exists && !expect_sha256.empty() ? sha256_file(dest_w) : std::string();
  if (xiaotu::shell::download_reusable(exists, actual_size, expect_size, actual_sha,
                                       expect_sha256)) {
    std::lock_guard<std::mutex> lock(mutex_);
    mark_reused_locked(dest, actual_size, expect_size, expect_sha256);
    return true;
  }

  {
    std::lock_guard<std::mutex> lock(mutex_);
    start_transfer_locked(expect_size);
  }
  return transfer_file(url, dest, dest_w, dest_w + L".part", expect_size, expect_sha256);
}

void ShellDownloader::cancel() { cancel_flag_ = true; }

std::string ShellDownloader::last_result() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return last_result_;
}

std::string ShellDownloader::last_error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return last_error_;
}

void ShellDownloader::set_prefetch(bool value) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (prefetch_ == value) return;
  prefetch_ = value;
  persist_locked();
}

bool ShellDownloader::prefetch() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return prefetch_;
}

void ShellDownloader::sync_with_manifest(bool have_pending,
                                          const std::string& manifest_sha256) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (phase_.load() != DownloadPhase::kDone) return;
  // 规则 1 承接：清单上已没有这个待更新版本（装完/跳过/无更新），
  // 或清单 sha 变化（新包已发布）→ 删旧文件重置。
  if (!have_pending ||
      (!downloaded_sha256_.empty() && downloaded_sha256_ != manifest_sha256)) {
    if (!pending_path_.empty()) {
      remove_quiet(fs::path(win_encoding::utf8_to_wide(pending_path_)));
    }
    phase_ = DownloadPhase::kIdle;
    bytes_done_ = 0;
    bytes_total_ = 0;
    pending_path_.clear();
    pending_size_ = 0;
    downloaded_sha256_.clear();
    last_result_.clear();
    last_error_.clear();
    persist_locked();
  }
}

void ShellDownloader::status_patch(nlohmann::json& j) const {
  std::lock_guard<std::mutex> lock(mutex_);
  // prefetch 开关由壳产出（引擎不再携带）；引擎态与下载态合并后始终存在。
  j["prefetch"] = prefetch_;
  const auto phase = phase_.load();
  if (phase == DownloadPhase::kIdle) return;  // 引擎状态为准
  switch (phase) {
    case DownloadPhase::kRunning:
      j["state"] = "DOWNLOADING";
      break;
    case DownloadPhase::kDone:
      j["state"] = "DONE";
      break;
    case DownloadPhase::kFailed:
      j["state"] = "FAILED";
      break;
    default:
      return;
  }
  j["bytes_done"] = bytes_done_;
  j["bytes_total"] = bytes_total_;
  j["pending_path"] = pending_path_;
  j["pending_size"] = pending_size_;
  if (!last_result_.empty()) j["last_result"] = last_result_;
}

bool ShellDownloader::prune_downloads(const fs::path& download_dir, int keep_history) {
  std::string pending_path;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (phase_.load() == DownloadPhase::kRunning) {
      log_info("更新：下载进行中，跳过 downloads 目录清理");
      return false;
    }
    if (state_corrupt_) {
      log_warn("更新：updater_download.json 损坏，跳过 downloads 目录清理");
      return false;
    }
    pending_path = pending_path_;
  }
  return prune_download_directory({download_dir, keep_history, pending_path});
}

}  // namespace xiaotu::updater
