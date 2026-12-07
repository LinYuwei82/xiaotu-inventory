#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace xiaotu::cli {

struct Options {
  bool server = false;
  std::optional<int> port;
  std::string listen;
  std::filesystem::path data_dir;
  std::filesystem::path config_path;
  bool backup = false;
  bool backup_daily = false;
  std::filesystem::path restore_from;
  std::string set_password_user;
  bool partner_preview = false;
  std::string partner_preview_format = "text";
  bool show_help = false;
};

void print_usage(const char* program);
Options parse_args(int argc, char** argv);
std::string local_url(const std::string& base, const std::string& token);

// 可与运行中的实例并存的只读快照/预览命令；恢复和改口令不在此列。
bool maintenance_only(const Options& options);

// 只有正常服务启动才处理更新回滚；维护命令不参与，避免误回滚。
bool service_start(const Options& options);

}  // namespace xiaotu::cli
