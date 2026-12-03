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

}  // namespace

int main() {
  using xiaotu::shell::DownloadPhase;

  // 阶段名往返。
  for (const auto phase : {DownloadPhase::kIdle, DownloadPhase::kRunning, DownloadPhase::kDone,
                           DownloadPhase::kFailed, DownloadPhase::kCanceled}) {
    DownloadPhase back = DownloadPhase::kIdle;
    check(xiaotu::shell::download_phase_from_name(xiaotu::shell::download_phase_name(phase), back) &&
              back == phase,
          std::string("阶段名往返：") + xiaotu::shell::download_phase_name(phase));
  }
  DownloadPhase junk = DownloadPhase::kIdle;
  check(!xiaotu::shell::download_phase_from_name("NO_SUCH_PHASE", junk),
        "未知阶段名解析失败");
  check(xiaotu::shell::download_phase_from_name("DOWNLOADING", junk) &&
            junk == DownloadPhase::kRunning,
        "DOWNLOADING 解析为 kRunning（兼容引擎旧状态名）");

  // 复用判定（规则 2 等价物）。
  check(!xiaotu::shell::download_reusable(false, 100, 100, "aa", "aa"), "文件不存在不复用");
  check(xiaotu::shell::download_reusable(true, 100, 100, "aa", "aa"), "存在+大小+sha 一致 → 复用");
  check(xiaotu::shell::download_reusable(true, 100, 100, "AA", "aa"), "sha 大小写不敏感");
  check(!xiaotu::shell::download_reusable(true, 100, 100, "aa", "bb"), "sha 不一致拒绝");
  check(!xiaotu::shell::download_reusable(true, 90, 100, "aa", "aa"), "大小不一致拒绝");
  check(xiaotu::shell::download_reusable(true, 100, 0, "aa", "aa"),
        "清单未声明大小（0）时只看 sha");
  check(xiaotu::shell::download_reusable(true, 100, 100, "", ""),
        "无期望 sha 时只看大小");
  check(!xiaotu::shell::download_reusable(true, 100, 100, "", "aa"),
        "有期望 sha 但实际 sha 缺失拒绝");
  check(!xiaotu::shell::download_reusable(true, 100, 0, "", ""),
        "大小与 sha 都未知拒绝复用");

  // 残留 DONE + 包损坏（load_persisted 恢复分支）：落盘记录的大小 / sha 与磁盘
  // 文件不符时必须判为不可复用——否则 phase_ 停在 DONE，download() 因要求 IDLE
  // 直接拒绝，安装卡 FAILED，坏包与遗留 .part 也不会被清理。
  {
    const std::filesystem::path pkg =
        std::filesystem::temp_directory_path() / "xiaotu-done-corrupt.pkg";
    {
      std::ofstream out(pkg, std::ios::binary);
      out << "0123456789";  // 10 字节
    }
    const std::string recorded_sha = "0123456789abcdef";
    const auto size_of = [](const std::filesystem::path& p) {
      return static_cast<std::int64_t>(std::filesystem::file_size(p));
    };
    check(xiaotu::shell::download_done_state_valid(true, size_of(pkg), recorded_sha, 10,
                                                   recorded_sha),
          "残留 DONE + 大小与 sha 均一致 → 保留 DONE 复用");
    // 同名替换：大小一致但内容不同。
    check(!xiaotu::shell::download_done_state_valid(true, size_of(pkg), "deadbeef", 10,
                                                    recorded_sha),
          "残留 DONE + 包被替换（sha 不符）→ 判损坏");
    // 截断：大小不符。
    std::filesystem::resize_file(pkg, 9);
    check(!xiaotu::shell::download_done_state_valid(true, size_of(pkg), recorded_sha, 10,
                                                    recorded_sha),
          "残留 DONE + 包被截断（大小不符）→ 判损坏");
    check(!xiaotu::shell::download_done_state_valid(false, 0, "", 10, recorded_sha),
          "残留 DONE + 文件丢失 → 判损坏");
    std::filesystem::remove(pkg);
  }

  // 进度落盘节流：同一秒只写一次（规则 4 口径）。
  check(xiaotu::shell::should_persist_progress(1000, 0), "首轮即落盘");
  check(!xiaotu::shell::should_persist_progress(1000, 1000), "同一秒不重复落盘");
  check(xiaotu::shell::should_persist_progress(1001, 1000), "跨秒落盘");

  // URL 文件名推导（与引擎 basename_from_url 同约定）。
  const auto base = [](const std::string& url) { return xiaotu::shell::basename_from_url(url); };
  check(base("https://dl.example.com/xiaotu/xiaotu-1.2.3-win64-setup.exe") ==
            "xiaotu-1.2.3-win64-setup.exe",
        "普通 URL 取末段");
  check(base("https://dl.example.com/p.exe?token=abc#frag") == "p.exe",
        "query/fragment 去除");
  check(base("https://dl.example.com/") == "update.pkg", "末段为空兜底 update.pkg");
  check(base("not-a-url") == "not-a-url", "无斜杠整体作为文件名");
  const auto dest = xiaotu::shell::basename_from_url("https://dl.example.com/d/p.zip");
  std::filesystem::path joined = std::filesystem::temp_directory_path() / dest;
  check(joined.filename().string() == "p.zip", "推导结果可拼进目录");

  // ---- 下载目录保留策略（目录级） ----
  const auto recognized = [](const char* n) {
    return xiaotu::shell::is_recognized_install_package(n);
  };
  check(recognized("xiaotu-1.0.42-win64-setup.exe"), "识别 setup 安装包");
  check(recognized("xiaotu-1.0.42-win64-portable.zip"), "识别 portable 绿色包");
  check(recognized("xiaotu-shell-1.0.42-win64.exe"), "识别壳单文件产物");
  check(recognized("xiaotu-shell-1.0.42-win64-tree.zip"), "识别壳整树产物");
  check(recognized("xiaotu-inventory-1.0.42-win64.zip"), "识别旧命名绿色包");
  check(!recognized("notes.txt"), "不识别普通文件");
  check(!recognized("setup.exe"), "不识别无 xiaotu 前缀的文件");
  check(!recognized("xiaotu-notes-win64.exe"), "不识别非壳的 xiaotu exe");
  check(!recognized("xiaotu-1.0.42-win64-setup.exe.part"), ".part 本身按包装名判定");

  const auto entry = [](std::string name, std::int64_t mtime, bool is_dir = false) {
    xiaotu::shell::DownloadDirEntry e;
    e.name = std::move(name);
    e.mtime_epoch = mtime;
    e.is_directory = is_dir;
    return e;
  };
  const auto has = [](const std::vector<std::string>& v, const std::string& n) {
    return std::find(v.begin(), v.end(), n) != v.end();
  };

  {
    const std::string pending = "xiaotu-1.0.42-win64-setup.exe";
    std::vector<xiaotu::shell::DownloadDirEntry> entries = {
        entry(pending, 500),
        entry("xiaotu-1.0.42-win64-setup.exe.part", 500),   // pending 的同名 .part：保留
        entry("xiaotu-1.0.41-win64-setup.exe", 300),        // 最近 1 个历史包：保留
        entry("xiaotu-1.0.41-win64-setup.exe.part", 300),   // dest 仍在：不动
        entry("xiaotu-1.0.40-win64-setup.exe", 100),        // 历史包：删除
        entry("xiaotu-1.0.40-win64-portable.zip", 200),     // 历史包：删除
        entry("xiaotu-1.0.40-win64-portable.zip.part", 200),// 随被删包一并删除
        entry("xiaotu-1.0.30-win64-setup.exe.part", 50),    // 孤儿 .part：回收
        entry("notes.txt", 999),                            // 无法识别：跳过
        entry("random.part", 999),                          // 无法识别 .part：跳过
        entry("xiaotu-1.0.39-win64-setup.exe", 999, true),  // 同名目录：跳过
    };
    const auto plan = xiaotu::shell::plan_download_retention(entries, pending, 1);
    check(has(plan.keep, pending), "pending dest 保留");
    check(has(plan.keep, "xiaotu-1.0.42-win64-setup.exe.part"), "pending 的 .part 保留");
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
  }

  {
    // N=0：只保留 pending；N 很大：历史包全留。
    std::vector<xiaotu::shell::DownloadDirEntry> entries = {
        entry("xiaotu-1.0.42-win64-setup.exe", 500),
        entry("xiaotu-1.0.41-win64-setup.exe", 400),
        entry("xiaotu-1.0.40-win64-setup.exe", 300),
    };
    const auto none = xiaotu::shell::plan_download_retention(
        entries, "xiaotu-1.0.42-win64-setup.exe", 0);
    check(none.remove.size() == 2 && none.keep.size() == 1, "N=0 仅保留 pending");
    const auto all = xiaotu::shell::plan_download_retention(
        entries, "xiaotu-1.0.42-win64-setup.exe", 99);
    check(all.remove.empty() && all.keep.size() == 3, "N 足够大时全部保留");
  }

  {
    // 无 pending：孤儿 .part 仍回收；大小写不一致也按同一文件处理。
    std::vector<xiaotu::shell::DownloadDirEntry> entries = {
        entry("XIAOTU-1.0.42-WIN64-SETUP.EXE", 500),
        entry("xiaotu-1.0.41-win64-setup.exe", 400),
        entry("xiaotu-1.0.30-win64-setup.exe.part", 100),
    };
    const auto plan = xiaotu::shell::plan_download_retention(
        entries, "xiaotu-1.0.42-Win64-Setup.exe", 0);
    check(has(plan.keep, "XIAOTU-1.0.42-WIN64-SETUP.EXE"), "pending 大小写不敏感匹配");
    check(has(plan.remove, "xiaotu-1.0.41-win64-setup.exe"), "无大小写歧义的历史包正常删除");
    check(has(plan.remove, "xiaotu-1.0.30-win64-setup.exe.part"), "无 pending 时孤儿 .part 回收");
  }

  if (g_failures == 0) {
    std::printf("update_download_core_smoke: all passed\n");
    return 0;
  }
  std::printf("update_download_core_smoke: %d failure(s)\n", g_failures);
  return 1;
}
