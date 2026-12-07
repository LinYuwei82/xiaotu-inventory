#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace xiaotu::win {

struct DialogResult {
  bool ok = false;
  std::wstring path;
};

// 模态文件对话框；owner 为当前主窗口。COM 初始化规则与旧实现一致。
DialogResult show_save_dialog(const std::wstring& default_name);
DialogResult show_open_dialog(const std::wstring& filter_name,
                              const std::wstring& filter_spec);

bool is_base64_text(const std::string& text);
std::vector<uint8_t> base64_decode(const std::string& encoded, bool* ok);
std::string base64_encode(const uint8_t* data, size_t len);

enum class FileReadError { none, read_failed, file_too_large };
struct FileReadResult {
  std::vector<uint8_t> bytes;
  FileReadError error = FileReadError::none;
};

FileReadResult read_file_bytes(const std::wstring& path);
bool write_file_bytes(const std::wstring& path, const uint8_t* data, size_t len);

// Windows 路径大小写不敏感；结果仅用于同一资源的任务串行 key。
std::string normalize_resource_key(const std::wstring& path);

}  // namespace xiaotu::win
