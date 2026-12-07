#include <httplib.h>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include "xiaotu/update_install.h"
#include "xiaotu/update_service.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++failures;
  }
}

// 验签替身：marker 存在时向 stderr 输出一句「哈希不符」并退出 1，
// 否则静默退出 0。真实 sha256 由 tools/package 的 Python 单测覆盖。
std::filesystem::path write_verifier_stub(const std::filesystem::path& directory,
                                          const std::filesystem::path& marker) {
#if defined(_WIN32)
  const auto path = directory / "verify-stub.bat";
  std::ofstream out(path);
  out << "@echo off\r\n"
      << "if exist \"" << marker.string() << "\" (\r\n"
      << "  echo sha256 不符：测试桩 1>&2\r\n"
      << "  exit /b 1\r\n"
      << ")\r\n"
      << "exit /b 0\r\n";
  return path;
#else
  const auto path = directory / "verify-stub.sh";
  {
    std::ofstream out(path);
    out << "#!/bin/sh\n"
        << "if [ -f '" << marker.string() << "' ]; then\n"
        << "  echo 'sha256 不符：测试桩' >&2\n"
        << "  exit 1\n"
        << "fi\n"
        << "exit 0\n";
  }
  std::filesystem::permissions(path,
                               std::filesystem::perms::owner_exec |
                                   std::filesystem::perms::group_exec |
                                   std::filesystem::perms::others_exec,
                               std::filesystem::perm_options::add);
  return path;
#endif
}

}  // namespace

struct DownloadContext {
  std::filesystem::path root = std::filesystem::temp_directory_path() /
                               "xiaotu-update-download-test";
  std::string payload = std::string(1024, 'x');
  httplib::Server server;
  std::thread serving;
  int port = 0;
  std::filesystem::path marker = root / "reject.marker";
  std::filesystem::path public_key = root / "update.pub.pem";
  std::filesystem::path script = root / "update_manifest.py";
  std::filesystem::path stub;
  xiaotu::UpdateSettings settings;
  xiaotu::UpdateManifest manifest;
  std::filesystem::path download_dir = root / "updates";
  xiaotu::UpdatePackageResult result;
};

static void start_download_server(DownloadContext& c) {
  namespace fs = std::filesystem;
  fs::remove_all(c.root);
  fs::create_directories(c.root);
  c.server.Get("/pkg.dmg", [&](const httplib::Request&, httplib::Response& res) {
    res.set_content(c.payload, "application/octet-stream");
  });
  c.server.Get("/missing.dmg", [](const httplib::Request&, httplib::Response& res) {
    res.status = 404;
  });
  c.port = c.server.bind_to_any_port("127.0.0.1");
  c.serving = std::thread([&] { c.server.listen_after_bind(); });
  std::ofstream(c.public_key) << "test-public-key";
  std::ofstream(c.script) << "# test verifier";
  c.stub = write_verifier_stub(c.root, c.marker);
  c.settings.manifest_file = (c.root / "latest.json").string();
  c.settings.public_key_file = c.public_key.string();
  c.settings.verifier_script = c.script.string();
  c.settings.verifier_python = c.stub.string();
  c.manifest.version = "9.9.9";
  c.manifest.build = 2026111301;
  c.manifest.url = "http://127.0.0.1:" + std::to_string(c.port) + "/pkg.dmg";
  c.manifest.size = static_cast<std::int64_t>(c.payload.size());
  c.manifest.sha256 = "0123456789abcdef";
  fs::create_directories(c.download_dir);
}

static void check_download_success(DownloadContext& c) {
  namespace fs = std::filesystem;
  const auto stale = c.download_dir / "1.0.0-1-old.dmg";
  std::ofstream(stale) << "stale";
  c.result = xiaotu::download_update_package(c.settings, c.settings.manifest_file,
                                             c.manifest, c.download_dir);
  check(c.result.ok, "下载并通过校验后返回成功");
  check(fs::exists(c.result.path), "成功时保留安装包");
  check(!fs::exists(stale), "下载前删除目录内的旧安装包");
  check(c.result.bytes == c.payload.size(), "成功时字节数与下载内容一致");
  check(c.result.path.filename().string().find("9.9.9-2026111301-") == 0,
        "安装包文件名带版本与构建号");
}

static void check_validation_failures(DownloadContext& c) {
  namespace fs = std::filesystem;
  std::ofstream(c.marker) << "reject";
  c.manifest.build = 2026111302;
  c.result = xiaotu::download_update_package(c.settings, c.settings.manifest_file,
                                             c.manifest, c.download_dir);
  check(!c.result.ok && c.result.error_code == "UPDATE_SIGNATURE_INVALID",
        "校验失败返回 UPDATE_SIGNATURE_INVALID");
  check(c.result.error_message.find("sha256 不符") != std::string::npos,
        "校验失败信息包含验签工具输出");
  check(!fs::exists(c.result.path), "校验失败不保留下载文件");
  fs::remove(c.marker);

  c.manifest.build = 2026111303;
  c.manifest.size = 10;
  c.result = xiaotu::download_update_package(c.settings, c.settings.manifest_file,
                                             c.manifest, c.download_dir);
  check(!c.result.ok && c.result.error_code == "UPDATE_SIZE_MISMATCH", "大小不符时拒绝");
  check(!fs::exists(c.result.path), "大小不符时不保留文件");

  c.manifest.build = 2026111304;
  c.manifest.size = static_cast<std::int64_t>(c.payload.size());
  c.manifest.url = "http://127.0.0.1:" + std::to_string(c.port) + "/missing.dmg";
  c.result = xiaotu::download_update_package(c.settings, c.settings.manifest_file,
                                             c.manifest, c.download_dir);
  check(!c.result.ok && c.result.error_code == "UPDATE_DOWNLOAD_FAILED", "HTTP 404 返回下载失败");
  check(!fs::exists(c.result.path), "下载失败不保留文件");
}

static void check_missing_curl_output(DownloadContext& c) {
#if !defined(_WIN32)
  namespace fs = std::filesystem;
  const auto fake_bin = c.root / "fake-bin";
  fs::create_directories(fake_bin);
  std::ofstream out(fake_bin / "curl");
  out << "#!/bin/sh\nexit 0\n";
  out.close();
  fs::permissions(fake_bin / "curl",
                  fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                  fs::perm_options::add);
  const char* old_path = std::getenv("PATH");
  const std::string saved = old_path != nullptr ? old_path : "";
  ::setenv("PATH", (fake_bin.string() + ":" + saved).c_str(), 1);
  c.manifest.build = 2026111305;
  c.manifest.url = "http://127.0.0.1:" + std::to_string(c.port) + "/pkg.dmg";
  c.result = xiaotu::download_update_package(c.settings, c.settings.manifest_file,
                                             c.manifest, c.download_dir);
  ::setenv("PATH", saved.c_str(), 1);
  check(!c.result.ok && c.result.error_code == "UPDATE_DOWNLOAD_FAILED",
        "退出码 0 但无文件时仍返回下载失败");
  check(c.result.error_message.find("未生成安装包文件") != std::string::npos,
        "无文件时说明真实原因");
  check(c.result.error_message.find("退出码 0") == std::string::npos,
        "不再用「退出码 0」兜底描述与退出码无关的失败");
#endif
}

static void check_canceled_download(DownloadContext& c) {
  std::atomic<bool> cancel{true};
  c.manifest.build = 2026111306;
  c.manifest.url = "http://127.0.0.1:" + std::to_string(c.port) + "/pkg.dmg";
  c.result = xiaotu::download_update_package(c.settings, c.settings.manifest_file,
                                             c.manifest, c.download_dir, &cancel);
  check(!c.result.ok && c.result.error_code == "UPDATE_DOWNLOAD_CANCELED",
        "取消标志置位时返回 UPDATE_DOWNLOAD_CANCELED");
  check(!std::filesystem::exists(c.result.path), "取消后不保留下载文件");
}

int main() {
  DownloadContext c;
  start_download_server(c);
  if (c.port <= 0) {
    std::cerr << "FAIL: 无法监听本地测试端口" << std::endl;
    return 1;
  }
  check_download_success(c);
  check_validation_failures(c);
  check_missing_curl_output(c);
  check_canceled_download(c);
  c.server.stop();
  c.serving.join();
  std::filesystem::remove_all(c.root);
  if (failures == 0) std::cout << "update_download_smoke 全部通过" << std::endl;
  return failures == 0 ? 0 : 1;
}
