// 壳自管下载纯逻辑回归（shell/common/update_download_core）：
// 阶段名往返、复用判定、进度落盘节流、URL 文件名推导。不依赖平台，全平台可跑。

#include "update_download_core.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
  if (ok) {
    std::printf("  ok  %s\n", what.c_str());
  } else {
    std::printf("FAIL  %s\n", what.c_str());
    ++g_failures;
  }
}


using namespace xiaotu::shell;
using xiaotu::shell::DownloadPhase;

static void check_phase_names() {
  for (const auto phase : {DownloadPhase::kIdle, DownloadPhase::kRunning, DownloadPhase::kDone,
                           DownloadPhase::kFailed, DownloadPhase::kCanceled}) {
    DownloadPhase back = DownloadPhase::kIdle;
    check(download_phase_from_name(download_phase_name(phase), back) && back == phase,
          std::string("阶段名往返：") + download_phase_name(phase));
  }
  DownloadPhase junk = DownloadPhase::kIdle;
  check(!download_phase_from_name("NO_SUCH_PHASE", junk), "未知阶段名解析失败");
  check(download_phase_from_name("DOWNLOADING", junk) && junk == DownloadPhase::kRunning,
        "DOWNLOADING 解析为 kRunning（兼容引擎旧状态名）");
}

static void check_reuse_and_progress() {
  check(!download_reusable(false, 100, 100, "aa", "aa"), "文件不存在不复用");
  check(download_reusable(true, 100, 100, "aa", "aa"), "存在+大小+sha 一致 → 复用");
  check(download_reusable(true, 100, 100, "AA", "aa"), "sha 大小写不敏感");
  check(!download_reusable(true, 100, 100, "aa", "bb"), "sha 不一致拒绝");
  check(!download_reusable(true, 90, 100, "aa", "aa"), "大小不一致拒绝");
  check(download_reusable(true, 100, 0, "aa", "aa"), "清单未声明大小（0）时只看 sha");
  check(download_reusable(true, 100, 100, "", ""), "无期望 sha 时只看大小");
  check(!download_reusable(true, 100, 100, "", "aa"), "有期望 sha 但实际 sha 缺失拒绝");
  check(!download_reusable(true, 100, 0, "", ""), "大小与 sha 都未知拒绝复用");
  const std::filesystem::path pkg = std::filesystem::temp_directory_path() /
                                    "xiaotu-done-corrupt.pkg";
  { std::ofstream out(pkg, std::ios::binary); out << "0123456789"; }
  const std::string recorded = "0123456789abcdef";
  const auto size_of = [](const std::filesystem::path& path) {
    return static_cast<std::int64_t>(std::filesystem::file_size(path));
  };
  check(download_done_state_valid(true, size_of(pkg), recorded, 10, recorded),
        "残留 DONE + 大小与 sha 均一致 → 保留 DONE 复用");
  check(!download_done_state_valid(true, size_of(pkg), "deadbeef", 10, recorded),
        "残留 DONE + 包被替换（sha 不符）→ 判损坏");
  std::filesystem::resize_file(pkg, 9);
  check(!download_done_state_valid(true, size_of(pkg), recorded, 10, recorded),
        "残留 DONE + 包被截断（大小不符）→ 判损坏");
  check(!download_done_state_valid(false, 0, "", 10, recorded), "残留 DONE + 文件丢失 → 判损坏");
  std::filesystem::remove(pkg);
  check(should_persist_progress(1000, 0), "首轮即落盘");
  check(!should_persist_progress(1000, 1000), "同一秒不重复落盘");
  check(should_persist_progress(1001, 1000), "跨秒落盘");
}

static void check_url_names() {
  const auto base = [](const std::string& url) { return basename_from_url(url); };
  check(base("https://dl.example.com/xiaotu/xiaotu-1.2.3-win64-setup.exe") ==
            "xiaotu-1.2.3-win64-setup.exe", "普通 URL 取末段");
  check(base("https://dl.example.com/p.exe?token=abc#frag") == "p.exe", "query/fragment 去除");
  check(base("https://dl.example.com/") == "update.pkg", "末段为空兜底 update.pkg");
  check(base("not-a-url") == "not-a-url", "无斜杠整体作为文件名");
  const auto dest = basename_from_url("https://dl.example.com/d/p.zip");
  const auto joined = std::filesystem::temp_directory_path() / dest;
  check(joined.filename().string() == "p.zip", "推导结果可拼进目录");
}

static void check_package_names() {
  const auto recognized = [](const char* name) { return is_recognized_install_package(name); };
  check(recognized("xiaotu-1.0.42-win64-setup.exe"), "识别 setup 安装包");
  check(recognized("xiaotu-1.0.42-win64-portable.zip"), "识别 portable 绿色包");
  check(recognized("xiaotu-shell-1.0.42-win64.exe"), "识别壳单文件产物");
  check(recognized("xiaotu-shell-1.0.42-win64-tree.zip"), "识别壳整树产物");
  check(recognized("xiaotu-inventory-1.0.42-win64.zip"), "识别旧命名绿色包");
  check(!recognized("notes.txt"), "不识别普通文件");
  check(!recognized("setup.exe"), "不识别无 xiaotu 前缀的文件");
  check(!recognized("xiaotu-notes-win64.exe"), "不识别非壳的 xiaotu exe");
  check(!recognized("xiaotu-1.0.42-win64-setup.exe.part"), ".part 本身按包装名判定");
}

static void check_retention() {
  const auto entry = [](std::string name, std::int64_t mtime, bool is_dir = false) {
    DownloadDirEntry e;
    e.name = std::move(name);
    e.mtime_epoch = mtime;
    e.is_directory = is_dir;
    return e;
  };
  const auto has = [](const std::vector<std::string>& values, const std::string& name) {
    return std::find(values.begin(), values.end(), name) != values.end();
  };
  const std::string pending = "xiaotu-1.0.42-win64-setup.exe";
  std::vector<DownloadDirEntry> entries = {
      entry(pending, 500), entry(pending + ".part", 500),
      entry("xiaotu-1.0.41-win64-setup.exe", 300),
      entry("xiaotu-1.0.41-win64-setup.exe.part", 300),
      entry("xiaotu-1.0.40-win64-setup.exe", 100),
      entry("xiaotu-1.0.40-win64-portable.zip", 200),
      entry("xiaotu-1.0.40-win64-portable.zip.part", 200),
      entry("xiaotu-1.0.30-win64-setup.exe.part", 50), entry("notes.txt", 999),
      entry("random.part", 999), entry("xiaotu-1.0.39-win64-setup.exe", 999, true)};
  const auto plan = plan_download_retention(entries, pending, 1);
  check(has(plan.keep, pending), "pending dest 保留");
  check(has(plan.keep, pending + ".part"), "pending 的 .part 保留");
  check(has(plan.keep, "xiaotu-1.0.41-win64-setup.exe"), "最近 1 个历史包保留");
  check(!has(plan.remove, "xiaotu-1.0.41-win64-setup.exe.part"), "dest 仍在的 .part 不动");
  check(has(plan.remove, "xiaotu-1.0.40-win64-setup.exe"), "更早的历史包删除");
  check(has(plan.remove, "xiaotu-1.0.40-win64-portable.zip"), "更早的 portable 删除");
  check(has(plan.remove, "xiaotu-1.0.40-win64-portable.zip.part"), "被删包的 .part 一并删除");
  check(has(plan.remove, "xiaotu-1.0.30-win64-setup.exe.part"), "孤儿 .part 回收");
  check(!has(plan.remove, "notes.txt") && !has(plan.keep, "notes.txt"), "普通文件跳过");
  check(!has(plan.remove, "random.part") && !has(plan.keep, "random.part"),
        "无法识别的 .part 跳过");
  check(!has(plan.remove, "xiaotu-1.0.39-win64-setup.exe"), "目录跳过");

  std::vector<DownloadDirEntry> few = {
      entry("xiaotu-1.0.42-win64-setup.exe", 500),
      entry("xiaotu-1.0.41-win64-setup.exe", 400),
      entry("xiaotu-1.0.40-win64-setup.exe", 300)};
  const auto none = plan_download_retention(few, pending, 0);
  check(none.remove.size() == 2 && none.keep.size() == 1, "N=0 仅保留 pending");
  const auto all = plan_download_retention(few, pending, 99);
  check(all.remove.empty() && all.keep.size() == 3, "N 足够大时全部保留");

  std::vector<DownloadDirEntry> case_entries = {
      entry("XIAOTU-1.0.42-WIN64-SETUP.EXE", 500),
      entry("xiaotu-1.0.41-win64-setup.exe", 400),
      entry("xiaotu-1.0.30-win64-setup.exe.part", 100)};
  const auto insensitive = plan_download_retention(
      case_entries, "xiaotu-1.0.42-Win64-Setup.exe", 0);
  check(has(insensitive.keep, "XIAOTU-1.0.42-WIN64-SETUP.EXE"),
        "pending 大小写不敏感匹配");
  check(has(insensitive.remove, "xiaotu-1.0.41-win64-setup.exe"),
        "无大小写歧义的历史包正常删除");
  check(has(insensitive.remove, "xiaotu-1.0.30-win64-setup.exe.part"),
        "无 pending 时孤儿 .part 回收");
}

}  // namespace

int main() {
  check_phase_names();
  check_reuse_and_progress();
  check_url_names();
  check_package_names();
  check_retention();
  if (g_failures == 0) {
    std::printf("update_download_core_smoke: all passed\n");
    return 0;
  }
  std::printf("update_download_core_smoke: %d failure(s)\n", g_failures);
  return 1;
}
