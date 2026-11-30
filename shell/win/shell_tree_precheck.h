#pragma once

// 绿色版整树更新的应用前预检（P1）。
//
// relayup 的 archive 模式会把整个 payload 目录改名成安装根，旧树整体进备份。
// 这能干净地换掉所有文件，但也意味着安装根里任何“不属于本次发布”的文件都会
// 从用户视野里消失。P1 因此在 apply 之前做两件事：
//   1) 可写预检：安装根的父目录必须可写（rename 发生在父目录）。
//   2) 用户文件保护：安装根现有文件必须全部能在新 payload 中找到，否则拒绝整树
//      更新并回退到手动覆盖，避免静默删除用户放进去的文件。
// 逻辑不依赖 relayup，头文件实现，便于在非 Windows 上跑单元测试。

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace xiaotu::shell {

// Windows 的 junction 不一定被 std::filesystem::is_symlink 识别，需要看
// FILE_ATTRIBUTE_REPARSE_POINT；否则预检可能跟进安装根之外的目录。
inline bool tree_is_link(const std::filesystem::path& path) {
#if defined(_WIN32)
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  std::error_code ec;
  return std::filesystem::is_symlink(path, ec);
#endif
}

struct TreePrecheckResult {
  bool ok = false;
  // OK / READONLY / USER_FILES / PAYLOAD_INVALID / INSTALL_ROOT_INVALID
  std::string code;
  std::string message;
  std::vector<std::string> extra_files;
  std::size_t extra_count = 0;
};

inline std::string tree_relative_key(const std::filesystem::path& root,
                                     const std::filesystem::path& file) {
  // 必须用纯字典相对路径：std::filesystem::relative 会跟随符号链接解析目标，
  // 把 linked.bin 误记成它的目标文件名，用户文件提示和去重都会出错。
  auto rel = file.lexically_relative(root);
  std::string key = rel.empty() ? file.generic_string() : rel.generic_string();
  while (key.rfind("./", 0) == 0) key.erase(0, 2);
  return key;
}

// 通过“创建并删除探针文件”判断目录可写；父目录不可写时整树 rename 必然失败，
// 提前拦截可以避免下载完才报错，也能让壳回退到手动覆盖。
inline bool tree_directory_writable(const std::filesystem::path& dir, std::string& error) {
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) {
    error = "目录不存在：" + dir.string();
    return false;
  }
  static unsigned counter = 0;
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto probe = dir / (".relayup-write-probe-" + std::to_string(stamp) + "-" +
                            std::to_string(++counter));
  {
    std::ofstream out(probe, std::ios::binary);
    if (!out) {
      error = "目录不可写：" + dir.string();
      return false;
    }
    out << 'x';
    if (!out) {
      error = "目录不可写：" + dir.string();
      return false;
    }
  }
  std::filesystem::remove(probe, ec);
  if (ec) {
    // 探针写入成功但无法删除：父目录同样不可用于 rename 后的清理。
    error = "目录不可写（探针无法删除）：" + dir.string();
    return false;
  }
  return true;
}

// 收集 root 下所有普通文件的相对路径；符号链接/重解析点单独记录（relayup 不接受）。
inline bool tree_collect_files(const std::filesystem::path& root,
                               std::set<std::string>& files,
                               std::vector<std::string>* links) {
  std::error_code ec;
  if (!std::filesystem::is_directory(root, ec)) return false;
  std::filesystem::recursive_directory_iterator it(
      root, std::filesystem::directory_options::skip_permission_denied, ec);
  const std::filesystem::recursive_directory_iterator end;
  for (; it != end; it.increment(ec)) {
    if (ec) {
      ec.clear();
      continue;
    }
    const auto& entry = *it;
    if (tree_is_link(entry.path())) {
      if (links) links->push_back(tree_relative_key(root, entry.path()));
      it.disable_recursion_pending();
      continue;
    }
    std::error_code entry_ec;
    if (!entry.is_regular_file(entry_ec)) continue;
    files.insert(tree_relative_key(root, entry.path()));
  }
  return true;
}

// 整树更新前的完整预检。payload_root 是 relayup 解压后的新树（根目录即安装根内容）。
inline TreePrecheckResult shell_tree_precheck(const std::filesystem::path& install_root,
                                              const std::filesystem::path& payload_root,
                                              const std::string& relaunch_exe,
                                              std::size_t max_listed = 8) {
  TreePrecheckResult result;
  std::error_code ec;
  if (!std::filesystem::is_directory(install_root, ec)) {
    result.code = "INSTALL_ROOT_INVALID";
    result.message = "安装目录不存在：" + install_root.string();
    return result;
  }
  if (!std::filesystem::is_regular_file(payload_root / relaunch_exe, ec)) {
    result.code = "PAYLOAD_INVALID";
    result.message = "更新包根目录缺少 " + relaunch_exe;
    return result;
  }
  std::string why;
  if (!tree_directory_writable(install_root.parent_path(), why)) {
    result.code = "READONLY";
    result.message = why;
    return result;
  }

  std::set<std::string> payload_files;
  if (!tree_collect_files(payload_root, payload_files, nullptr)) {
    result.code = "PAYLOAD_INVALID";
    result.message = "无法读取更新包目录：" + payload_root.string();
    return result;
  }
  std::set<std::string> install_files;
  std::vector<std::string> links;
  if (!tree_collect_files(install_root, install_files, &links)) {
    result.code = "INSTALL_ROOT_INVALID";
    result.message = "无法读取安装目录：" + install_root.string();
    return result;
  }

  for (const auto& rel : links) {
    ++result.extra_count;
    if (result.extra_files.size() < max_listed) result.extra_files.push_back(rel);
  }
  for (const auto& rel : install_files) {
    if (payload_files.count(rel) != 0) continue;
    ++result.extra_count;
    if (result.extra_files.size() < max_listed) result.extra_files.push_back(rel);
  }
  if (result.extra_count > 0) {
    result.code = "USER_FILES";
    result.message = "安装目录内有 " + std::to_string(result.extra_count) +
                     " 个非本次发布文件，已停止整树更新以免删除用户文件";
    for (const auto& file : result.extra_files) result.message += "\n- " + file;
    return result;
  }
  result.ok = true;
  result.code = "OK";
  return result;
}

}  // namespace xiaotu::shell
