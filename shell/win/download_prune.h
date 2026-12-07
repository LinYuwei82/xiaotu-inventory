#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace xiaotu::updater {

struct DownloadPruneRequest {
  std::filesystem::path download_dir;
  int keep_history = 1;
  std::string pending_path;
};

// 下载未运行且状态文件可信时执行目录清理。pending_path 必须是 download_dir
// 的直接子项；任何路径、遍历或删除失败都只记日志并返回 false。
bool prune_download_directory(const DownloadPruneRequest& request);

// 历史安装包保留个数：默认 1，可用环境变量
// XIAOTU_SHELL_DOWNLOAD_KEEP_HISTORY 覆盖（夹在 0..20）。
int keep_history_from_env();

}  // namespace xiaotu::updater
