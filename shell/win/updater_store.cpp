#include "updater_win_internal.h"

#include <cstdio>

#include "host_contract.h"
#include "shell_paths.h"
#include "updater_support.h"
#include "win_encoding/encoding.h"

namespace xiaotu::updater {
namespace {

const char* legacy_download_state(const nlohmann::json& j) {
  std::string download_state;
  if (j["download_state"].is_string()) download_state = j["download_state"].get<std::string>();
  if (download_state == "RUNNING") return "DOWNLOADING";
  if (download_state == "DONE") return "DONE";
  if (download_state == "FAILED") return "FAILED";
  return "IDLE";
}

void migrate_legacy_progress(nlohmann::json& j, const char* state) {
  long long done = 0;
  long long total = 0;
  if (j.contains("download_progress") && j["download_progress"].is_string()) {
#pragma warning(push)
#pragma warning(disable : 4996)  // 输入为自己读回的 JSON 字符串，sscanf 无越界风险
    sscanf(j["download_progress"].get<std::string>().c_str(), "%lld/%lld", &done, &total);
#pragma warning(pop)
  }
  std::int64_t pending_size = 0;
  if (j.contains("pending_size") && j["pending_size"].is_number_integer()) {
    pending_size = j["pending_size"].get<std::int64_t>();
  }
  if (std::string(state) == "DONE" && pending_size > 0) {
    done = pending_size;
    total = pending_size;
  }
  if (done > 0) j["bytes_done"] = done;
  if (total > 0) j["bytes_total"] = total;
}

// 旧格式判定：有 download_state、没有引擎的 state 键。迁移结果由引擎
// load() 末尾 persist；新文件不再有旧键。
void migrate_legacy_download_fields(nlohmann::json& j) {
  if (j.contains("state") || !j.contains("download_state")) return;
  const char* state = legacy_download_state(j);
  j["state"] = state;
  if (j.contains("pending_local_path") && j["pending_local_path"].is_string()) {
    j["pending_path"] = j["pending_local_path"];
  }

  // download_progress "a/b (x%)" → bytes_done / bytes_total；
  // DONE 态旧壳不落盘进度，按 pending_size 补齐（避免重启后显示 0 B）。
  migrate_legacy_progress(j, state);
  j.erase("download_state");
  j.erase("pending_local_path");
  j.erase("download_progress");
}

}  // namespace

std::wstring UpdaterWin::Impl::statusPath() {
  return xiaotu::shell::app_data_dir() + L"\\" +
         win_encoding::utf8_to_wide(xiaotu::host::kWinUpdaterStateFile);
}

std::int64_t UpdaterWin::Impl::now_epoch() const { return epochNow(); }

bool UpdaterWin::Impl::load(std::string& out_json, std::string& err) {
  FILE* f = nullptr;
  _wfopen_s(&f, statusPath().c_str(), L"rb, ccs=UTF-8");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size <= 0) {
    fclose(f);
    return false;
  }
  std::string text(static_cast<std::size_t>(size), '\0');
  const size_t got = fread(text.data(), 1, text.size(), f);
  fclose(f);
  text.resize(got);
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(text);
  } catch (...) {
    err = "STATUS_FILE_CORRUPT";
    return false;  // 损坏文件按空状态起步，下次 persist 覆盖
  }
  if (!j.is_object()) return false;
  migrate_legacy_download_fields(j);
  out_json = j.dump();
  return true;
}

bool UpdaterWin::Impl::save(const std::string& json, std::string& err) {
  FILE* f = nullptr;
  _wfopen_s(&f, statusPath().c_str(), L"wb, ccs=UTF-8");
  if (!f) {
    err = "STATUS_FILE_WRITE_FAILED";
    return false;
  }
  fwrite(json.data(), 1, json.size(), f);
  fclose(f);
  return true;
}

}  // namespace xiaotu::updater
