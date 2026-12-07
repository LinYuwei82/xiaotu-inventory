// 临时工作目录与结束清理；--db-dir/--keep-db 的语义保持不变。
#pragma once

#include <string>
#include <system_error>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "common.h"
#include "options.h"

namespace db_bench {

inline long long process_id() {
#if defined(_WIN32)
  return static_cast<long long>(_getpid());
#else
  return static_cast<long long>(getpid());
#endif
}

inline fs::path make_work_dir(const Options& options) {
  if (!options.db_dir.empty()) return options.db_dir;
  return fs::temp_directory_path() / ("xiaotu-db-bench-" + std::to_string(process_id()));
}

inline void prepare_work_dir(const fs::path& work_dir, const fs::path& template_path,
                             const fs::path& probe_path) {
  std::error_code code;
  fs::create_directories(work_dir, code);
  fs::remove(template_path, code);
  fs::remove(probe_path, code);
}

inline void cleanup_work_dir(const fs::path& work_dir, const fs::path& template_path,
                             const fs::path& probe_path) {
  std::error_code code;
  fs::remove(template_path, code);
  fs::remove(probe_path, code);
  for (const auto& entry : fs::directory_iterator(work_dir, code)) {
    fs::remove_all(entry.path(), code);
  }
  fs::remove(work_dir, code);
}

}  // namespace db_bench
