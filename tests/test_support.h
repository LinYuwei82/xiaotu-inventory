#pragma once

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "xiaotu/db.h"
#include "xiaotu/migrations.h"

namespace xiaotu::test_support {

inline int& failure_count() {
  static int failures = 0;
  return failures;
}

inline void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failure_count();
  }
}

inline std::int64_t q(std::int64_t units) { return units * 10000; }

inline std::string today() { return xiaotu::today_text(); }
inline std::string month_start() { return today().substr(0, 8) + "01"; }
inline std::string today_ymd() {
  const std::string value = today();
  return value.substr(0, 4) + value.substr(5, 2) + value.substr(8, 2);
}

inline std::filesystem::path process_temp_dir(const std::string& prefix) {
#if defined(_WIN32)
  const long process_id = _getpid();
#else
  const long process_id = ::getpid();
#endif
  return std::filesystem::temp_directory_path() /
         (prefix + "-" + std::to_string(process_id));
}

// 每个阶段使用独立数据库；目录只由当前测试进程清理，避免并行 CTest 互相删除。
class TempDir {
 public:
  explicit TempDir(std::string prefix) : path_(process_temp_dir(std::move(prefix))) {
    std::filesystem::remove_all(path_);
    std::filesystem::create_directories(path_);
  }
  ~TempDir() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  const std::filesystem::path& path() const { return path_; }
  std::filesystem::path operator/(const std::filesystem::path& child) const {
    return path_ / child;
  }

 private:
  std::filesystem::path path_;
};

// 已迁移的最小数据库夹具。需要保留同一库跨阶段状态的测试共享 CoreFixture；
// 独立场景则创建自己的 CoreFixture，杜绝用例之间隐式依赖。
struct CoreFixture {
  explicit CoreFixture(std::filesystem::path directory, int read_connections = 4)
      : dir(std::move(directory)), db(dir / "app.db", read_connections) {
    std::filesystem::create_directories(dir);
    xiaotu::migrate(db);
  }

  std::filesystem::path dir;
  xiaotu::Db db;
};

inline std::int64_t scalar_i64(xiaotu::Db& db, const std::string& sql) {
  std::int64_t value = 0;
  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(conn, sql);
    if (stmt.step()) value = stmt.i64(0);
  });
  return value;
}

inline std::string scalar_text(xiaotu::Db& db, const std::string& sql) {
  std::string value;
  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(conn, sql);
    if (stmt.step()) value = stmt.text(0);
  });
  return value;
}

}  // namespace xiaotu::test_support
