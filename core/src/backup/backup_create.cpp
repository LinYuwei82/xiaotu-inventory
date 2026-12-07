#include "backup_internal.h"

#include <chrono>
#include <fstream>
#include <system_error>

#ifdef XIAOTU_HAS_OPENSSL
#include <openssl/evp.h>
#endif

#include "xiaotu/error.h"
#include "xiaotu/platform.h"

namespace xiaotu {

void ensure_backup_directory(const std::filesystem::path& directory) {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  const bool is_directory = std::filesystem::is_directory(directory, error);
  if (error || !is_directory) {
    const std::string detail = error ? "：" + error.message() : "：路径不是目录";
    throw AppError("BACKUP_DIR_UNWRITABLE", "备份目录不可写：" + path_to_utf8(directory) + detail);
  }
  // 临时探针确认可写（只读挂载、权限不足都会暴露），随后删除。
  const auto probe =
      directory / (".write-probe-" + backup_detail::timestamp_tag() + "-" +
                   std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  {
    std::ofstream out(probe, std::ios::binary | std::ios::trunc);
    out << "probe";
    out.flush();
    if (!out) {
      std::error_code ignored;
      std::filesystem::remove(probe, ignored);
      throw AppError("BACKUP_DIR_UNWRITABLE", "备份目录不可写：" + path_to_utf8(directory));
    }
  }
  std::error_code ignored;
  std::filesystem::remove(probe, ignored);
}

namespace {

bool open_database(sqlite3*& connection, const std::filesystem::path& path, std::string& detail) {
  if (sqlite3_open_v2(path_to_utf8(path).c_str(), &connection, SQLITE_OPEN_READONLY, nullptr) ==
      SQLITE_OK) {
    return true;
  }
  detail = connection == nullptr ? "无法打开" : sqlite3_errmsg(connection);
  if (connection != nullptr) {
    sqlite3_close(connection);
    connection = nullptr;
  }
  return false;
}

} // namespace

void verify_database(const std::filesystem::path& path) {
  if (!std::filesystem::exists(path)) {
    throw AppError("BACKUP_NOT_FOUND", "备份文件不存在：" + path.string());
  }
  sqlite3* connection = nullptr;
  std::string open_error;
  if (!open_database(connection, path, open_error)) {
    throw AppError("BACKUP_INVALID", "无法打开备份：" + open_error);
  }
  std::string result;
  try {
    backup_detail::RawStmt stmt(connection, "PRAGMA integrity_check;");
    if (stmt.ok()) {
      result = stmt.step() ? stmt.text(0) : std::string{};
    }
  } catch (const AppError& error) {
    sqlite3_close(connection);
    throw AppError("BACKUP_INVALID", "备份文件无法读取：" + std::string(error.what()));
  } catch (...) {
    sqlite3_close(connection);
    throw AppError("BACKUP_INVALID", "备份文件无法读取");
  }
  sqlite3_close(connection);
  if (result != "ok") {
    throw AppError("BACKUP_INVALID", "备份完整性检查失败：" + result);
  }
}

#ifdef XIAOTU_HAS_OPENSSL
namespace {

class DigestContext {
public:
  DigestContext() : context_(EVP_MD_CTX_new()) {}
  ~DigestContext() {
    if (context_ != nullptr) {
      EVP_MD_CTX_free(context_);
    }
  }

  DigestContext(const DigestContext&) = delete;
  DigestContext& operator=(const DigestContext&) = delete;

  EVP_MD_CTX* get() const {
    return context_;
  }

private:
  EVP_MD_CTX* context_ = nullptr;
};

std::string encode_hex(const unsigned char* digest, unsigned int length) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string hex;
  hex.reserve(static_cast<std::size_t>(length) * 2);
  for (unsigned int i = 0; i < length; ++i) {
    hex.push_back(kHex[digest[i] >> 4]);
    hex.push_back(kHex[digest[i] & 0x0F]);
  }
  return hex;
}

void update_digest(std::ifstream& input, EVP_MD_CTX* context, const std::filesystem::path& path) {
  char buffer[64 * 1024];
  while (input) {
    input.read(buffer, sizeof(buffer));
    const std::streamsize count = input.gcount();
    if (count > 0 && EVP_DigestUpdate(context, buffer, static_cast<std::size_t>(count)) != 1) {
      throw AppError("HASH_FAILED", "计算 SHA-256 失败：" + path_to_utf8(path));
    }
  }
}

} // namespace
#endif

std::string file_sha256_hex(const std::filesystem::path& path) {
#ifdef XIAOTU_HAS_OPENSSL
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    throw AppError("FILE_NOT_READABLE", "无法读取文件：" + path_to_utf8(path));
  }
  DigestContext context;
  if (context.get() == nullptr || EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1) {
    throw AppError("HASH_FAILED", "无法初始化 SHA-256");
  }
  update_digest(input, context.get(), path);
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int length = 0;
  if (!input.eof() || EVP_DigestFinal_ex(context.get(), digest, &length) != 1) {
    throw AppError("HASH_FAILED", "读取或计算 SHA-256 失败：" + path_to_utf8(path));
  }
  return encode_hex(digest, length);
#else
  (void)path;
  throw AppError("HASH_UNAVAILABLE", "当前构建没有 SHA-256 支持");
#endif
}

namespace {

void remove_incomplete_backup(const std::filesystem::path& target) {
  std::error_code ignored;
  std::filesystem::remove(target, ignored);
  std::filesystem::path sidecar = target;
  sidecar += "-wal";
  std::filesystem::remove(sidecar, ignored);
  sidecar = target;
  sidecar += "-shm";
  std::filesystem::remove(sidecar, ignored);
}

} // namespace

BackupResult backup_database(Db& db, const std::filesystem::path& directory, std::string_view tag) {
  ensure_backup_directory(directory);
  const std::string name = "app-" + backup_detail::timestamp_tag() + "-" + std::string(tag);
  const std::filesystem::path target = backup_detail::unique_path(directory, name);
  const std::string target_text = path_to_utf8(target);
  try {
    db.write_raw([&](Conn& connection) {
      Stmt stmt(connection, "VACUUM INTO ?;");
      stmt.bind(1, target_text);
      stmt.run();
    });
    verify_database(target);
    verify_backup_schema(target, db.schema_version());
  } catch (...) {
    // 半截文件会被每日任务误判为“今天已备份”，失败时必须清理。
    remove_incomplete_backup(target);
    throw;
  }
  return BackupResult{.path = target, .bytes = std::filesystem::file_size(target)};
}

} // namespace xiaotu
