#pragma once

// 大导出并发闸门：报表 CSV / XLSX 导出同时在跑的数量上限。
//
// 背景：导出会长时间占用读连接与内存/临时文件，并发几个大导出就能把连接池和
// 线程池拖满，普通查询与会话校验跟着排队。这里用一个显式计数限流器把导出
// 收敛到固定并发，超出直接回 EXPORT_BUSY（HTTP 429），由前端提示稍后重试。
//
// 限流器本身不依赖 httplib，可单独单测；导出槽位用 ExportLease 管理，
// 流式导出把租约交给 content provider，等响应写完（Response 析构）再归还。

#include <memory>
#include <mutex>

namespace xiaotu {

class ExportLimiter {
 public:
  // limit <= 0 时按 1 处理，避免配置错误把导出全部堵死。
  explicit ExportLimiter(int limit);

  ExportLimiter(const ExportLimiter&) = delete;
  ExportLimiter& operator=(const ExportLimiter&) = delete;

  bool try_acquire();
  void release();

  int in_use() const;
  int limit() const;
  int rejected() const;  // 累计因超限被拒绝的次数，便于排查。

 private:
  mutable std::mutex mutex_;
  const int limit_;
  int in_use_ = 0;
  int rejected_ = 0;
};

// 一次导出的槽位租约：构造时尝试获取，held() 为 false 表示已超限；
// 析构时自动归还，release() 可提前归还且幂等。
class ExportLease {
 public:
  explicit ExportLease(ExportLimiter& limiter);
  ~ExportLease();

  ExportLease(const ExportLease&) = delete;
  ExportLease& operator=(const ExportLease&) = delete;
  ExportLease(ExportLease&& other) noexcept;
  ExportLease& operator=(ExportLease&& other) noexcept;

  bool held() const { return limiter_ != nullptr; }
  void release();

 private:
  ExportLimiter* limiter_ = nullptr;
};

// 进程内唯一的报表导出限流器（默认上限 2：读连接池默认 4，留一半给普通查询；
// 可用 XIAOTU_EXPORT_CONCURRENCY 覆盖，首次调用时读取）。
ExportLimiter& report_export_limiter();

// 获取一个导出槽位；超限时抛 AppError("EXPORT_BUSY")，由统一异常处理回 429。
ExportLease acquire_report_export_slot();

// 统一入口：优先复用请求入口（guard）预占的租约，其次复用传入租约，最后自行占槽。
// 请求入口预占确保「缓冲型导出的重查询」发生在拿到槽位之后。
std::shared_ptr<ExportLease> ensure_report_export_lease(
    std::shared_ptr<ExportLease> lease = nullptr);

// 请求级租约：guard 识别到导出请求后先占槽并挂到当前线程，处理器内的导出出口
// 通过 take_request_export_lease() 取走；处理器返回时 guard 负责清理未取走的租约。
// begin_request_export 在超限时返回 false，不抛异常，便于 guard 直接回 429。
bool begin_request_export();
void end_request_export();
void hold_request_export_lease(std::shared_ptr<ExportLease> lease);
std::shared_ptr<ExportLease> take_request_export_lease();
void clear_request_export_lease();

}  // namespace xiaotu
