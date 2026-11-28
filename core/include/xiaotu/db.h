#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace xiaotu {

// 后端接口（定义在 core/src/db_backend.h，业务代码不直接接触）：
// 抽象层允许未来以 PostgreSQL 实现同一接口，业务层只见 Conn/Stmt/Db。
class IConn;
class IStmt;
class IDbBackend;

// 后端连接的不透明句柄，作为 Db::read/write 回调的参数传入。
// 事务由 Db 包裹（write=写事务，read=只读事务），Conn 本身不管生命周期。
class Conn {
 public:
  Conn(const Conn&) = delete;
  Conn& operator=(const Conn&) = delete;

  // 最近一次 INSERT/UPDATE/DELETE 影响的行数（替代 sqlite3_changes）。
  int changes() const;
  // 最近一次插入行的自增主键（替代 sqlite3_last_insert_rowid）。
  std::int64_t last_insert_id() const;

 private:
  friend class Db;
  friend class Stmt;
  friend void exec_sql(Conn&, std::string_view);
  explicit Conn(IConn& raw) : raw_(raw) {}
  IConn& raw_;
};

// 预编译语句的 RAII 薄封装：只做绑定、单步与取值，不含业务语义与后端类型。
class Stmt {
 public:
  Stmt(Conn& conn, std::string_view sql);
  ~Stmt();

  Stmt(const Stmt&) = delete;
  Stmt& operator=(const Stmt&) = delete;

  Stmt& bind(std::int64_t index, std::int64_t value);
  Stmt& bind(std::int64_t index, std::string_view value);

  bool step();  // 有结果行返回 true
  void run();   // 执行到完成，忽略结果行

  std::int64_t i64(int column) const;
  std::string text(int column) const;

 private:
  std::unique_ptr<IStmt> impl_;
};

// 连接管理（后端中立）：
//   - 写：单连接 + 互斥，write() 内含一个写事务
//   - 读：小连接池，read() 内含只读事务
// 单写连接是本方案「先查余额再扣减」得以原子的前提；
// PostgreSQL 后端以行锁等价语义实现（见后续阶段）。
class Db {
 public:
  // 当前仅 SQLite 后端；后续按配置选择后端时改为工厂。
  // wait_timeout：取读连接或写锁的最长等待，超时抛 AppError("DB_BUSY")。
  explicit Db(std::filesystem::path file, int read_connections = 4,
              std::chrono::milliseconds wait_timeout = std::chrono::seconds(10));
  ~Db();

  Db(const Db&) = delete;
  Db& operator=(const Db&) = delete;

  // 串行执行并包裹写事务；fn 抛异常则回滚。
  void write(const std::function<void(Conn&)>& fn);
  // 与 write 相同，但把该事务切到「落盘」档位（SQLite: synchronous=FULL），
  // 用于审核/反审核、结算等断电不可容忍的关键写入；事务结束后恢复默认档位。
  void write_durable(const std::function<void(Conn&)>& fn);
  // 串行执行但不包裹事务，供迁移脚本自行控制 BEGIN/COMMIT。
  void write_raw(const std::function<void(Conn&)>& fn);
  // 从连接池取一个读连接，包裹只读事务。
  void read(const std::function<void(Conn&)>& fn) const;

  std::int64_t schema_version() const;
  // 写连接当前的日志模式与同步档位，如 "wal/synchronous=NORMAL"，用于启动日志。
  std::string durability_text();
  // 数据库访问的轻量统计：以一次 read/write 回调为一个「块」（含事务提交），
  // 仅累加原子计数，供 /api/metrics 排查慢查询，不做采样或持久化。
  // 慢块样本只记录耗时与发生时间，不保存 SQL 文本（避免把业务数据写进日志/指标）。
  struct SlowBlockSample {
    std::uint64_t elapsed_ms = 0;
    std::string at;  // 本地时间，精确到秒
  };
  struct SqlStats {
    std::uint64_t blocks = 0;
    std::uint64_t slow_blocks = 0;
    std::uint64_t slow_threshold_ms = 0;
    std::vector<SlowBlockSample> slow_samples;  // 最近 5 条慢块
  };
  static constexpr std::uint64_t kSlowSqlThresholdMs = 200;
  // 慢块阈值（毫秒）：启动时由配置覆盖，默认 200。
  void set_slow_sql_threshold_ms(std::uint64_t threshold_ms);
  SqlStats sql_stats() const;
  // 供内部计时器在块结束时调用；记录慢块计数与最近样本。
  void note_sql_block(std::uint64_t elapsed_ms) const;
  const std::filesystem::path& file() const { return file_; }

 private:
  std::filesystem::path file_;
  std::unique_ptr<IDbBackend> backend_;

  std::timed_mutex write_mutex_;

  mutable std::mutex pool_mutex_;
  mutable std::condition_variable pool_cv_;
  std::chrono::milliseconds wait_timeout_;
  mutable std::atomic<std::uint64_t> sql_blocks_{0};
  mutable std::atomic<std::uint64_t> sql_slow_blocks_{0};
  std::atomic<std::uint64_t> slow_threshold_ms_{kSlowSqlThresholdMs};
  mutable std::mutex slow_mutex_;
  mutable std::deque<SlowBlockSample> slow_samples_;
  struct ReadSlot {
    std::unique_ptr<IConn> conn;
    bool busy = false;
  };
  mutable std::vector<ReadSlot> reads_;
};

// 执行无参数 SQL，失败抛 AppError。
void exec_sql(Conn& conn, std::string_view sql);

std::string now_text();    // 2026-11-12 10:30:00
std::string today_text();  // 2026-11-12

}  // namespace xiaotu
