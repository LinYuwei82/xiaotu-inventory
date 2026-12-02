// 壳自管下载纯逻辑回归（shell/common/update_download_core）：
// 阶段名往返、复用判定、进度落盘节流、URL 文件名推导。不依赖平台，全平台可跑。

#include "update_download_core.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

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

  if (g_failures == 0) {
    std::printf("update_download_core_smoke: all passed\n");
    return 0;
  }
  std::printf("update_download_core_smoke: %d failure(s)\n", g_failures);
  return 1;
}
