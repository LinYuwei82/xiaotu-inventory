// 命令行选项与阶段参数。
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace db_bench {

struct Options {
  int writers = 4;
  int readers = 4;
  double duration = 20.0;
  double warmup = 3.0;
  int lines = 3;
  int items = 32;
  int seed_docs = 0;
  double read_think_ms = 5.0;
  double wal_max_mb = 1024.0;
  std::vector<std::pair<int, int>> phases;
  std::string db_dir;
  bool keep_db = false;
};

struct PhaseSpec {
  int writers = 0;
  int readers = 0;
};

inline bool invalid_options(const Options& options) {
  // 保留原比较形式：NaN 不会被这些关系判定为非法。
  return options.duration <= 0 || options.warmup < 0 || options.lines < 1 ||
         options.items < 1;
}

}  // namespace db_bench
