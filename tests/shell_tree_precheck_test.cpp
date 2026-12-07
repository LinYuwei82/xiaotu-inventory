// 绿色版整树更新预检（shell/win/shell_tree_precheck.h）回归：
// 可写预检、payload 完整性、用户文件/符号链接保护。

#include "host_contract.h"
#include "shell_tree_precheck.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using xiaotu::shell::shell_tree_precheck;

namespace {

int g_failures = 0;

void check(bool condition, const std::string& name) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", name.c_str());
    ++g_failures;
  } else {
    std::printf("ok: %s\n", name.c_str());
  }
}

// 验收项 ③「交接预检失败」：只读目录 / 用户文件让预检失败后，壳不再自动回落
// 下载，而是回 OPEN_FAILED + RELAYUP_<code>:<message>，由前端提示手动更新。
// 这里断言失败码与前端拿到的详情（updater_win 的回落落点）。
void check_manual_fallback(const fs::path& install, const fs::path& payload,
                           const std::string& expected_code, const std::string& name,
                           const std::string& must_contain) {
  const auto result = shell_tree_precheck(install, payload, "xiaotu-shell.exe");
  check(!result.ok && result.code == expected_code, name + "：预检拒绝");
  const std::string detail = xiaotu::host::relayup_failure_detail(result.code, result.message);
  check(detail.rfind("RELAYUP_" + expected_code, 0) == 0,
        name + "：失败详情带 RELAYUP_ 前缀");
  check(detail.size() > std::string("RELAYUP_" + expected_code + ":").size(),
        name + "：失败详情带可读原因");
  check(detail.find(must_contain) != std::string::npos,
        name + "：失败详情含「" + must_contain + "」");
}

void write_file(const fs::path& path, const std::string& text = "x") {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out << text;
}

fs::path make_root() {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto root = fs::temp_directory_path() /
                    ("xiaotu-tree-precheck-" + std::to_string(stamp));
  fs::create_directories(root);
  return root;
}

static void check_basic_and_payload_cases(const fs::path& base, const fs::path& install, const fs::path& payload) {
  // 1) 正常：安装根文件是 payload 的子集。
  write_file(install / "xiaotu-shell.exe");
  write_file(install / "xiaotu-server.exe");
  write_file(install / "relayup" / "relayup_app.exe");
  write_file(payload / "xiaotu-shell.exe");
  write_file(payload / "xiaotu-server.exe");
  write_file(payload / "relayup" / "relayup_app.exe");
  write_file(payload / "config.toml.example");
  auto ok = shell_tree_precheck(install, payload, "xiaotu-shell.exe");
  check(ok.ok && ok.code == "OK", "可写且无额外文件时通过");

  // 2) 用户文件：安装根里多出 notes.txt 与子目录文件，必须拒绝并列出。
  write_file(install / "notes.txt", "user data");
  write_file(install / "user-data" / "a.xlsx", "user data");
  auto user_files = shell_tree_precheck(install, payload, "xiaotu-shell.exe");
  check(!user_files.ok && user_files.code == "USER_FILES", "额外用户文件触发 USER_FILES");
  check(user_files.extra_count == 2, "用户文件计数正确（含子目录）");
  check(user_files.message.find("notes.txt") != std::string::npos &&
            user_files.message.find("user-data/a.xlsx") != std::string::npos,
        "用户文件提示包含文件名（相对路径统一用 /）");
  check_manual_fallback(install, payload, "USER_FILES", "用户文件场景", "已停止整树更新");
  fs::remove(install / "notes.txt");
  fs::remove_all(install / "user-data");

  // 3) payload 根目录缺少 relaunch_exe，视为无效更新包。
  auto bad_payload = base / "bad-payload";
  write_file(bad_payload / "xiaotu-server.exe");
  auto payload_invalid = shell_tree_precheck(install, bad_payload, "xiaotu-shell.exe");
  check(!payload_invalid.ok && payload_invalid.code == "PAYLOAD_INVALID",
        "payload 缺少壳可执行文件时拒绝");

  // 4) 安装根不存在。
  auto missing = shell_tree_precheck(base / "missing", payload, "xiaotu-shell.exe");
  check(!missing.ok && missing.code == "INSTALL_ROOT_INVALID", "安装根不存在时拒绝");

  // 5) 符号链接/重解析点由 relayup 拒绝，预检提前归类为用户文件。
  std::error_code link_ec;
  fs::create_symlink(install / "xiaotu-server.exe", install / "linked.bin", link_ec);
  if (!link_ec) {
    auto linked = shell_tree_precheck(install, payload, "xiaotu-shell.exe");
    check(!linked.ok && linked.code == "USER_FILES" &&
              linked.message.find("linked.bin") != std::string::npos,
          "符号链接触发 USER_FILES");
    fs::remove(install / "linked.bin");
  } else {
    std::printf("skip: 当前环境无法创建符号链接\n");
  }

}

static void check_symlink_and_readonly(const fs::path& base, const fs::path& install, const fs::path& payload) {
  // 6) 父目录不可写：POSIX 下 chmod 0555 模拟；Windows 跳过（只读属性不阻止建文件）。
#if !defined(_WIN32)
  const auto readonly = base / "readonly";
  const auto ro_install = readonly / "app";
  const auto ro_combo = readonly / "combo";
  write_file(ro_install / "xiaotu-shell.exe");
  // 只读 + 用户文件同时存在：预检在扫描文件前就因不可写拒绝，前端应看到
  // 「目录不可写」这个可直接行动的原因，而不是被用户文件列表淹没。
  write_file(ro_combo / "xiaotu-shell.exe");
  write_file(ro_combo / "user-notes.txt");
  write_file(payload / "xiaotu-shell.exe");
  fs::permissions(readonly, fs::perms::owner_read | fs::perms::owner_exec,
                  fs::perm_options::replace);
  auto readonly_result = shell_tree_precheck(ro_install, payload, "xiaotu-shell.exe");
  check(!readonly_result.ok && readonly_result.code == "READONLY",
        "父目录不可写时拒绝");
  check_manual_fallback(ro_install, payload, "READONLY", "只读目录场景", "不可写");
  auto combo_result = shell_tree_precheck(ro_combo, payload, "xiaotu-shell.exe");
  check(!combo_result.ok && combo_result.code == "READONLY",
        "只读优先于用户文件");
  check(combo_result.extra_count == 0, "只读优先时不扫描用户文件");
  fs::permissions(readonly, fs::perms::owner_all, fs::perm_options::replace);
#endif

}

}  // namespace

int main() {
  const auto base = make_root();
  const auto install = base / "app";
  const auto payload = base / "payload";

  check_basic_and_payload_cases(base, install, payload);
  check_symlink_and_readonly(base, install, payload);
  // 7) 用户文件列表有上限：提示只列前 max_listed 个，避免安装根文件一多文案失控。
  const auto many = base / "many";
  write_file(many / "xiaotu-shell.exe");
  write_file(many / "extra-1.txt");
  write_file(many / "extra-2.txt");
  write_file(many / "extra-3.txt");
  auto many_result = shell_tree_precheck(many, payload, "xiaotu-shell.exe", 2);
  check(!many_result.ok && many_result.code == "USER_FILES", "多用户文件触发 USER_FILES");
  check(many_result.extra_count == 3, "多用户文件计数不受列表上限影响");
  check(many_result.extra_files.size() == 2, "用户文件列表按 max_listed 截断");
  check(many_result.message.find("3 个非本次发布文件") != std::string::npos,
        "多用户文件提示给出总数");
  check_manual_fallback(many, payload, "USER_FILES", "多用户文件场景", "已停止整树更新");

  std::error_code cleanup_ec;
  fs::remove_all(base, cleanup_ec);
  if (g_failures != 0) {
    std::fprintf(stderr, "%d 个用例失败\n", g_failures);
    return 1;
  }
  std::printf("shell_tree_precheck: 全部通过\n");
  return 0;
}
