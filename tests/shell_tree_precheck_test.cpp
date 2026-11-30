// 绿色版整树更新预检（shell/win/shell_tree_precheck.h）回归：
// 可写预检、payload 完整性、用户文件/符号链接保护。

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

}  // namespace

int main() {
  const auto base = make_root();
  const auto install = base / "app";
  const auto payload = base / "payload";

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

  // 2) 用户文件：安装根里多出 notes.txt，必须拒绝并列出。
  write_file(install / "notes.txt", "user data");
  auto user_files = shell_tree_precheck(install, payload, "xiaotu-shell.exe");
  check(!user_files.ok && user_files.code == "USER_FILES", "额外用户文件触发 USER_FILES");
  check(user_files.extra_count == 1, "用户文件计数正确");
  check(user_files.message.find("notes.txt") != std::string::npos,
        "用户文件提示包含文件名");
  fs::remove(install / "notes.txt");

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

  // 6) 父目录不可写：POSIX 下 chmod 0555 模拟；Windows 跳过（只读属性不阻止建文件）。
#if !defined(_WIN32)
  const auto readonly = base / "readonly";
  const auto ro_install = readonly / "app";
  write_file(ro_install / "xiaotu-shell.exe");
  write_file(payload / "xiaotu-shell.exe");
  fs::permissions(readonly, fs::perms::owner_read | fs::perms::owner_exec,
                  fs::perm_options::replace);
  auto readonly_result = shell_tree_precheck(ro_install, payload, "xiaotu-shell.exe");
  check(!readonly_result.ok && readonly_result.code == "READONLY",
        "父目录不可写时拒绝");
  fs::permissions(readonly, fs::perms::owner_all, fs::perm_options::replace);
#endif

  std::error_code cleanup_ec;
  fs::remove_all(base, cleanup_ec);
  if (g_failures != 0) {
    std::fprintf(stderr, "%d 个用例失败\n", g_failures);
    return 1;
  }
  std::printf("shell_tree_precheck: 全部通过\n");
  return 0;
}
