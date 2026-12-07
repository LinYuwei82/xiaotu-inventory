#include "updater_win_internal.h"

#include <windows.h>

#include <cstdint>
#include <string>

#include "shell_paths.h"
#include "updater_support.h"
#include "xiaotu/update.h"

namespace xiaotu::updater {
namespace {

std::int64_t apply_state_age_seconds(const std::wstring& path) {
  std::int64_t age = 0;
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return age;

  FILETIME write_time;
  if (GetFileTime(handle, nullptr, nullptr, &write_time)) {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER now_value, then_value;
    now_value.LowPart = now.dwLowDateTime;
    now_value.HighPart = now.dwHighDateTime;
    then_value.LowPart = write_time.dwLowDateTime;
    then_value.HighPart = write_time.dwHighDateTime;
    age = static_cast<std::int64_t>((now_value.QuadPart - then_value.QuadPart) / 10000000);
  }
  CloseHandle(handle);
  return age;
}

void merge_apply_state(nlohmann::json& out, const std::wstring& updates, bool* interrupted) {
  const std::wstring path = updates + L"\\apply-state.json";
  const std::string text = readFileUtf8(path);
  if (text.empty()) return;
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return;

  const std::int64_t age = apply_state_age_seconds(path);
  j["age_seconds"] = age;
  out["apply"] = j;
  if (j.value("state", "") == "installing" && age > 600) *interrupted = true;
}

void merge_result_state(nlohmann::json& out, const std::wstring& updates) {
  const std::string text = readFileUtf8(updates + L"\\install-result.json");
  if (text.empty()) return;
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_discarded() && j.is_object()) out["result"] = j;
}

void merge_launch_state(nlohmann::json& out) {
  const std::wstring data_dir = xiaotu::shell::app_data_dir();
  const std::string text = readFileUtf8(data_dir + L"\\update-launch.json");
  if (text.empty()) return;
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return;

  const std::string log_tail = readTailUtf8(data_dir + L"\\logs\\update-setup.log", 4000);
  if (!log_tail.empty()) j["setup_log_tail"] = log_tail;
  out["launch"] = j;
}

}  // namespace

std::string UpdaterWin::installResultJson() const {
  // 读取协助器（1.0.19–1.0.23，已随协助器链路删除）留下的
  // apply-state.json + install-result.json，仅用于旧壳升级上来后的
  // 「更新成功」一次性提示；新壳安装不再产生这两份文件。1.1 删除本读取。
  // interrupted：apply-state 停在 installing 超过 600s。
  const std::wstring updates = xiaotu::shell::app_data_dir() + L"\\updates";
  nlohmann::json out = {{"apply", nullptr}, {"result", nullptr}, {"interrupted", false}};
  bool interrupted = false;
  merge_apply_state(out, updates, &interrupted);
  out["interrupted"] = interrupted;
  merge_result_state(out, updates);
  // 新壳（mote 模式）拉起 setup 前落的标记：进程被安装器直接结束，
  // 只有这里能在下次启动判断「装成没装成」，并把 Inno 日志尾部带回给前端。
  merge_launch_state(out);
  out["current_version"] = current_product_version();
  out["current_build"] = current_build_number();
  // Inno 日志可能含非 UTF-8 字节；用 replace 策略避免 dump() 抛异常。
  return out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

void UpdaterWin::ackInstallResult() {
  // 一次性展示：删掉结果文件与本次安装标记即完成 ack。
  const std::wstring updates = xiaotu::shell::app_data_dir() + L"\\updates";
  DeleteFileW((updates + L"\\install-result.json").c_str());
  DeleteFileW((updates + L"\\apply-state.json").c_str());
  DeleteFileW((xiaotu::shell::app_data_dir() + L"\\update-launch.json").c_str());
}

}  // namespace xiaotu::updater
