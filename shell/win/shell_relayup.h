#pragma once

// 壳侧 relayup 桥（P0）。
//
// 与 server/src/relayup_bridge.cpp 同源但职责更窄：
//   检查 → 下载/暂存 → apply_and_relaunch → 由 relayup 更新器在壳退出后替换
//   install_root/xiaotu-shell.exe 并重启；新壳用 ready/failure 上报健康结果。
// 公开头不包含 relayup 头（relayup 公开头要求 C++23 std::expected），
// 实现文件单独编译为 C++23，与 server 的隔离方式一致。

#include <cstdint>
#include <filesystem>
#include <string>

namespace xiaotu::shell {

struct ShellRelayupConfig {
  std::string feed_url;                 // 壳单文件 feed（安装版）
  std::string tree_feed_url;            // 壳整树 feed（绿色版）
  std::string public_key;               // 清单 Ed25519 公钥（base64，32 字节）
  std::filesystem::path install_root;   // 壳可执行文件所在目录
  std::filesystem::path updater_exe;    // <install_root>/relayup/relayup_app.exe
  std::filesystem::path work_root;      // <数据目录>/relayup-shell
  std::string relaunch_exe = "xiaotu-shell.exe";
  int health_timeout_ms = 60000;
  int keep_backups = 1;
};

struct ShellRelayupOutcome {
  bool ok = false;                      // 更新器已拉起，调用方必须立刻退出
  bool staged = false;                  // 已下载并暂存，进入交接准备
  std::string code;                     // NO_UPDATE / RELAYUP_* / ...
  std::string message;
  std::string version;
  int build = 0;
  std::string update_id;
  std::uint64_t updater_pid = 0;
};

// 当前构建是否链接了 relayup。未链接时 configure() 直接返回 false，
// 壳按清单里的 setup/portable 通道回落（Inno / 绿色包手动覆盖）。
bool shell_relayup_compiled();

// 读取随包默认值与环境变量覆盖：
//   XIAOTU_SHELL_RELAYUP_FEED / XIAOTU_SHELL_RELAYUP_PUBLIC_KEY /
//   XIAOTU_SHELL_RELAYUP_UPDATER / XIAOTU_SHELL_RELAYUP_WORK
// app_dir 是壳可执行文件所在目录（relayup/ 就在其下）。更新器不存在
// （绿色包未带 relayup/）时返回 false，附带可读原因。
bool shell_relayup_configure(const std::filesystem::path& app_dir,
                             const std::filesystem::path& data_dir,
                             ShellRelayupConfig& config, std::string& error);

// 检查对应 feed → 下载/暂存 → apply_and_relaunch。成功时更新器已接管，
// 调用方必须尽快退出（壳走 WM_CLOSE，shutdown_child 先停 server）。
// tree_mode=true 走整树 archive feed；在此之前会做父目录可写与用户文件预检。
ShellRelayupOutcome shell_relayup_run_update(const ShellRelayupConfig& config,
                                             const std::string& current_version,
                                             int current_build, bool tree_mode = false);

// 以下三个只在 relayup 健康交接环境存在时才有意义（新壳启动后）。
bool shell_relayup_handoff_active();
bool shell_relayup_report_ready(int build, std::string& error);
void shell_relayup_report_failure(int build, const std::string& reason);

}  // namespace xiaotu::shell
