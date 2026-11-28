#include "xiaotu/db.h"

#include <algorithm>
#include <atomic>
#include <ctime>
#include <utility>

#include "db_sqlite.h"
#include "xiaotu/error.h"
#include "xiaotu/platform.h"

namespace xiaotu {
namespace {

// 统计一次 Db 访问块（可能含多条语句，含事务提交）的耗时。
// 只在块结束时做两次原子累加，避免给热路径加锁；慢块样本由 Db 侧限长保存。
class SqlBlockTimer {
 public:
  explicit SqlBlockTimer(const Db& db) : db_(db), start_(std::chrono::steady_clock::now()) {}

  ~SqlBlockTimer() {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start_)
                             .count();
    db_.note_sql_block(static_cast<std::uint64_t>(elapsed));
  }

 private:
  const Db& db_;
  std::chrono::steady_clock::time_point start_;
};

}  // namespace

// ---- Conn ----

int Conn::changes() const { return raw_.changes(); }

std::int64_t Conn::last_insert_id() const { return raw_.last_insert_id(); }

// ---- Stmt ----

Stmt::Stmt(Conn& conn, std::string_view sql) : impl_(conn.raw_.prepare(sql)) {}

Stmt::~Stmt() = default;

Stmt& Stmt::bind(std::int64_t index, std::int64_t value) {
  impl_->bind_i64(static_cast<int>(index), value);
  return *this;
}

Stmt& Stmt::bind(std::int64_t index, std::string_view value) {
  impl_->bind_text(static_cast<int>(index), value);
  return *this;
}

bool Stmt::step() { return impl_->step(); }

void Stmt::run() {
  while (step()) {
  }
}

std::int64_t Stmt::i64(int column) const { return impl_->i64(column); }

std::string Stmt::text(int column) const { return impl_->text(column); }

// ---- Db ----

Db::Db(std::filesystem::path file, int read_connections, std::chrono::milliseconds wait_timeout)
    : file_(std::move(file)), wait_timeout_(wait_timeout) {
  if (file_.has_parent_path()) {
    std::filesystem::create_directories(file_.parent_path());
  }
  // 当前唯一后端是 SQLite；接入 PostgreSQL 时改为按配置选择工厂。
  backend_ = make_sqlite_backend(file_, read_connections);

  const int count = std::max(1, read_connections);
  for (auto& conn : backend_->create_read_conns(count)) {
    reads_.push_back(ReadSlot{std::move(conn), false});
  }
}

Db::~Db() = default;

void Db::write(const std::function<void(Conn&)>& fn) {
  const SqlBlockTimer block_timer{*this};
  // 写锁不能无限等：一次大导入占住写连接时，其他写请求（保存单据、记审计）
  // 会全部堆在这里，客户端也拿不到任何反馈。超时让调用方回 503 重试。
  std::unique_lock<std::timed_mutex> lock(write_mutex_, std::defer_lock);
  if (!lock.try_lock_for(wait_timeout_)) {
    throw AppError("DB_BUSY", "数据库繁忙，请稍后重试");
  }
  Conn conn{backend_->write_conn()};
  conn.raw_.begin_write();
  try {
    fn(conn);
    conn.raw_.commit();
  } catch (...) {
    conn.raw_.rollback();
    throw;
  }
}

void Db::write_durable(const std::function<void(Conn&)>& fn) {
  const SqlBlockTimer block_timer{*this};
  std::unique_lock<std::timed_mutex> lock(write_mutex_, std::defer_lock);
  if (!lock.try_lock_for(wait_timeout_)) {
    throw AppError("DB_BUSY", "数据库繁忙，请稍后重试");
  }
  Conn conn{backend_->write_conn()};
  // 事务外切换到落盘档位；用守卫保证异常路径也恢复默认档位。
  conn.raw_.set_durability(true);
  struct Restore {
    IConn& raw;
    ~Restore() {
      try {
        raw.set_durability(false);
      } catch (...) {
      }
    }
  } restore{conn.raw_};
  conn.raw_.begin_write();
  try {
    fn(conn);
    conn.raw_.commit();
  } catch (...) {
    conn.raw_.rollback();
    throw;
  }
}

void Db::write_raw(const std::function<void(Conn&)>& fn) {
  const SqlBlockTimer block_timer{*this};
  std::unique_lock<std::timed_mutex> lock(write_mutex_, std::defer_lock);
  if (!lock.try_lock_for(wait_timeout_)) {
    throw AppError("DB_BUSY", "数据库繁忙，请稍后重试");
  }
  Conn conn{backend_->write_conn()};
  fn(conn);
}

void Db::read(const std::function<void(Conn&)>& fn) const {
  const SqlBlockTimer block_timer{*this};
  std::size_t index = reads_.size();
  {
    std::unique_lock<std::mutex> lock(pool_mutex_);
    // 不能无限等：读连接被长导出占满时，包括会话校验在内的所有读请求都会挂住，
    // 整个服务失去响应。超时后让调用方回 503，由前端重试。
    const bool acquired =
        pool_cv_.wait_for(lock, wait_timeout_, [this] {
          return std::any_of(reads_.begin(), reads_.end(),
                             [](const ReadSlot& slot) { return !slot.busy; });
        });
    if (!acquired) {
      throw AppError("DB_BUSY", "数据库繁忙，请稍后重试");
    }
    for (std::size_t i = 0; i < reads_.size(); ++i) {
      if (!reads_[i].busy) {
        reads_[i].busy = true;
        index = i;
        break;
      }
    }
  }

  auto release = [&] {
    {
      std::lock_guard<std::mutex> lock(pool_mutex_);
      reads_[index].busy = false;
    }
    pool_cv_.notify_one();
  };

  IConn& raw = *reads_[index].conn;
  Conn conn{raw};
  try {
    raw.begin_read();
    fn(conn);
    raw.commit();
  } catch (...) {
    raw.rollback();
    release();
    throw;
  }
  release();
}

std::int64_t Db::schema_version() const {
  std::int64_t version = 0;
  read([&](Conn& conn) { version = conn.raw_.schema_version(); });
  return version;
}

std::string Db::durability_text() {
  std::string text;
  write_raw([&](Conn& conn) {
    std::string journal = "?";
    {
      Stmt stmt(conn, "PRAGMA journal_mode;");
      if (stmt.step()) {
        journal = stmt.text(0);
      }
    }
    text = journal + "/synchronous=" + (conn.raw_.durable() ? "FULL" : "NORMAL");
  });
  return text;
}

void Db::set_slow_sql_threshold_ms(std::uint64_t threshold_ms) {
  // 0/非法值回落默认阈值，避免配置错误把所有块都当成慢块。
  slow_threshold_ms_.store(threshold_ms == 0 ? kSlowSqlThresholdMs : threshold_ms,
                           std::memory_order_relaxed);
}

void Db::note_sql_block(std::uint64_t elapsed_ms) const {
  sql_blocks_.fetch_add(1, std::memory_order_relaxed);
  const std::uint64_t threshold = slow_threshold_ms_.load(std::memory_order_relaxed);
  if (elapsed_ms < threshold) {
    return;
  }
  sql_slow_blocks_.fetch_add(1, std::memory_order_relaxed);
  // 只保留耗时与时间，不保存 SQL 文本；固定保留最近 5 条。
  std::lock_guard<std::mutex> lock(slow_mutex_);
  slow_samples_.push_back(SlowBlockSample{.elapsed_ms = elapsed_ms, .at = now_text()});
  while (slow_samples_.size() > 5) {
    slow_samples_.pop_front();
  }
}

Db::SqlStats Db::sql_stats() const {
  SqlStats stats;
  stats.blocks = sql_blocks_.load(std::memory_order_relaxed);
  stats.slow_blocks = sql_slow_blocks_.load(std::memory_order_relaxed);
  stats.slow_threshold_ms = slow_threshold_ms_.load(std::memory_order_relaxed);
  {
    std::lock_guard<std::mutex> lock(slow_mutex_);
    stats.slow_samples.assign(slow_samples_.begin(), slow_samples_.end());
  }
  return stats;
}

void exec_sql(Conn& conn, std::string_view sql) { conn.raw_.exec(sql); }

std::string now_text() {
  std::time_t now = std::time(nullptr);
  const std::tm local = local_time(now);
  char buffer[32];
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &local);
  return std::string(buffer);
}

std::string today_text() {
  std::time_t now = std::time(nullptr);
  const std::tm local = local_time(now);
  char buffer[16];
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", &local);
  return std::string(buffer);
}

}  // namespace xiaotu
