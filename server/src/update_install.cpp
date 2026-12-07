#include "xiaotu/update_install.h"

#include <cctype>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "xiaotu/log.h"
#include "xiaotu/process_capture.h"

namespace xiaotu {
namespace {

std::string url_file_name(const std::string& url) {
  std::string path = url;
  const std::size_t query = path.find_first_of("?#");
  if (query != std::string::npos) {
    path.resize(query);
  }
  const std::size_t slash = path.find_last_of('/');
  std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  // 只保留安全字符，避免清单里的 URL 末段带路径分隔符或控制字符。
  std::string cleaned;
  for (const char ch : name) {
    const unsigned char value = static_cast<unsigned char>(ch);
    if (std::isalnum(value) || ch == '.' || ch == '-' || ch == '_') {
      cleaned.push_back(ch);
    } else {
      cleaned.push_back('_');
    }
  }
  if (cleaned.empty() || cleaned == "." || cleaned == "..") {
    cleaned = "update-package";
  }
  return cleaned;
}

std::string package_command_error(const ProcessResult& process) {
  if (!process.started) {
    return process.error.empty() ? "程序未能启动" : process.error;
  }
  const std::string detail = compact_output(process.output);
  if (!detail.empty()) {
    return detail;
  }
  return "退出码 " + std::to_string(process.exit_code);
}

void mark_download_canceled(UpdatePackageResult& result,
                            const std::filesystem::path& path) {
  result.error_code = "UPDATE_DOWNLOAD_CANCELED";
  result.error_message = "已取消下载";
  log_info("更新下载已取消：" + path.filename().string());
}

bool ensure_download_directory(const std::filesystem::path& directory,
                               UpdatePackageResult& result) {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    result.error_code = "UPDATE_DOWNLOAD_FAILED";
    result.error_message = "无法创建下载目录：" + error.message();
    log_warn("更新下载失败：" + result.error_message);
    return false;
  }
  // 同一时间只保留一个待装包：开始下载前清掉目录里的旧包，避免版本累积占磁盘。
  remove_update_packages(directory, result.path);
  std::filesystem::remove(result.path, error);
  return true;
}

// curl 在 Windows 10 1803 以上与 macOS 均随系统提供；不引入新的网络依赖。
bool fetch_package(const UpdateManifest& manifest, const std::filesystem::path& target,
                   const std::atomic<bool>* cancel, UpdatePackageResult& result) {
  if (cancel != nullptr && cancel->load()) {
    mark_download_canceled(result, target);
    return false;
  }
  const std::vector<std::string> args = {
      "-f",          "-L",           "--silent", "--show-error",
      "--connect-timeout", "10",     "--max-time", "600",
      "--output",    target.string(),
      manifest.url};
  const ProcessResult process = run_process_capture("curl", args, cancel);
  std::error_code error;
  if (process.canceled) {
    result.error_code = "UPDATE_DOWNLOAD_CANCELED";
    result.error_message = "已取消下载";
    std::filesystem::remove(target, error);
    log_info("更新下载已取消：" + target.filename().string());
    return false;
  }
  if (!process.started) {
    result.error_code = "UPDATE_DOWNLOAD_UNAVAILABLE";
    result.error_message = "无法启动 curl 下载安装包：" + process_failure_text(process);
    log_warn("更新下载失败：" + result.error_message);
    return false;
  }
  if (!process.collected) {
    // curl 已经跑起来，但收不到退出状态：失败原因不是「启动不了」。
    result.error_code = "UPDATE_DOWNLOAD_FAILED";
    result.error_message = "下载安装包失败：" + process_failure_text(process);
    log_warn("更新下载失败：" + process_failure_text(process));
    return false;
  }
  if (process.exit_code != 0) {
    result.error_code = "UPDATE_DOWNLOAD_FAILED";
    result.error_message = "下载安装包失败：" + package_command_error(process);
    std::filesystem::remove(target, error);
    log_warn("更新下载失败（exit=" + std::to_string(process.exit_code) + "）：" +
             compact_output(process.output));
    return false;
  }
  if (!std::filesystem::exists(target)) {
    // curl 正常退出却没留下文件：失败原因与退出码无关，不要回落到「退出码 0」。
    result.error_code = "UPDATE_DOWNLOAD_FAILED";
    result.error_message = "下载安装包失败：curl 已正常退出，但未生成安装包文件";
    log_warn("更新下载失败：未生成安装包文件 " + target.string());
    return false;
  }
  return true;
}

bool check_package_size(const UpdateManifest& manifest, UpdatePackageResult& result) {
  std::error_code error;
  result.bytes = std::filesystem::file_size(result.path, error);
  if (error) {
    result.bytes = 0;
  }
  if (manifest.size > 0 && result.bytes != static_cast<std::uintmax_t>(manifest.size)) {
    result.error_code = "UPDATE_SIZE_MISMATCH";
    result.error_message = "安装包大小与清单不一致：清单 " + std::to_string(manifest.size) +
                           " 字节，实际 " + std::to_string(result.bytes) + " 字节";
    std::filesystem::remove(result.path, error);
    log_warn("更新安装包大小不符，已删除下载文件：" + result.error_message);
    return false;
  }
  return true;
}

bool verify_downloaded_package(const UpdateSettings& settings,
                               const std::string& manifest_file,
                               UpdatePackageResult& result) {
  const PackageVerifyResult verified =
      verify_package(settings, manifest_file, result.path.string());
  if (!verified.ok) {
    result.error_code = verified.error_code;
    result.error_message = verified.error_message;
    std::error_code error;
    std::filesystem::remove(result.path, error);
    log_warn("更新安装包校验失败，已删除下载文件：" + verified.error_code + " " +
             verified.error_message);
    return false;
  }
  return true;
}

}  // namespace

std::filesystem::path update_package_path(const std::filesystem::path& directory,
                                          const UpdateManifest& manifest) {
  return directory / (manifest.version + "-" + std::to_string(manifest.build) + "-" +
                      url_file_name(manifest.url));
}

void remove_update_packages(const std::filesystem::path& directory,
                            const std::filesystem::path& keep) {
  std::error_code error;
  std::filesystem::directory_iterator entry(directory, error);
  if (error) {
    return;
  }
  const std::string keep_name = keep.filename().string();
  for (const std::filesystem::directory_iterator end; entry != end; entry.increment(error)) {
    if (error) {
      return;
    }
    std::error_code type_error;
    if (!entry->is_regular_file(type_error) || type_error) {
      continue;
    }
    if (!keep_name.empty() && entry->path().filename().string() == keep_name) {
      continue;
    }
    std::error_code remove_error;
    std::filesystem::remove(entry->path(), remove_error);
  }
}

UpdatePackageResult download_update_package(const UpdateSettings& settings,
                                            const std::string& manifest_file,
                                            const UpdateManifest& manifest,
                                            const std::filesystem::path& directory,
                                            const std::atomic<bool>* cancel) {
  UpdatePackageResult result;
  result.path = update_package_path(directory, manifest);
  result.sha256 = manifest.sha256;

  if (!ensure_download_directory(directory, result)) {
    return result;
  }
  if (!fetch_package(manifest, result.path, cancel, result)) {
    return result;
  }
  if (!check_package_size(manifest, result)) {
    return result;
  }
  if (!verify_downloaded_package(settings, manifest_file, result)) {
    return result;
  }

  result.ok = true;
  log_info("更新安装包下载并校验通过：" + result.path.filename().string() + " 字节=" +
           std::to_string(result.bytes) + " sha256=" + manifest.sha256);
  return result;
}

std::filesystem::path current_executable_path() {
#if defined(_WIN32)
  std::vector<wchar_t> buffer(32768, L'\0');
  const DWORD length =
      ::GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size()) {
    return {};
  }
  return std::filesystem::path(std::wstring(buffer.data(), length));
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
    return {};
  }
  std::error_code error;
  const std::filesystem::path canonical =
      std::filesystem::weakly_canonical(std::filesystem::path(buffer.c_str()), error);
  return error ? std::filesystem::path(buffer.c_str()) : canonical;
#else
  std::error_code error;
  const std::filesystem::path target = std::filesystem::read_symlink("/proc/self/exe", error);
  return error ? std::filesystem::path{} : target;
#endif
}


}  // namespace xiaotu
