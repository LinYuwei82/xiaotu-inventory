#include "xiaotu/export_gate.h"

#include <utility>

#include "xiaotu/error.h"

namespace xiaotu {
namespace {

// 报表导出的并发上限：读连接池默认 4，导出最多占 2，其余留给会话校验与普通查询。
constexpr int kReportExportConcurrency = 2;

}  // namespace

ExportLimiter::ExportLimiter(int limit) : limit_(limit > 0 ? limit : 1) {}

bool ExportLimiter::try_acquire() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (in_use_ >= limit_) {
    ++rejected_;
    return false;
  }
  ++in_use_;
  return true;
}

void ExportLimiter::release() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (in_use_ > 0) {
    --in_use_;
  }
}

int ExportLimiter::in_use() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return in_use_;
}

int ExportLimiter::limit() const { return limit_; }

int ExportLimiter::rejected() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return rejected_;
}

ExportLease::ExportLease(ExportLimiter& limiter) {
  if (limiter.try_acquire()) {
    limiter_ = &limiter;
  }
}

ExportLease::~ExportLease() { release(); }

ExportLease::ExportLease(ExportLease&& other) noexcept : limiter_(other.limiter_) {
  other.limiter_ = nullptr;
}

ExportLease& ExportLease::operator=(ExportLease&& other) noexcept {
  if (this != &other) {
    release();
    limiter_ = other.limiter_;
    other.limiter_ = nullptr;
  }
  return *this;
}

void ExportLease::release() {
  if (limiter_ != nullptr) {
    limiter_->release();
    limiter_ = nullptr;
  }
}

ExportLimiter& report_export_limiter() {
  static ExportLimiter limiter(kReportExportConcurrency);
  return limiter;
}

ExportLease acquire_report_export_slot() {
  ExportLease lease(report_export_limiter());
  if (!lease.held()) {
    throw AppError("EXPORT_BUSY", "导出任务较多，请稍后重试");
  }
  return lease;
}

}  // namespace xiaotu
