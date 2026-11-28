#include "xiaotu/export_gate.h"

#include <memory>
#include <utility>

#include "xiaotu/error.h"
#include "xiaotu/runtime_tuning.h"

namespace xiaotu {
namespace {

// 当前请求预占的导出租约。httplib 每个连接由一个工作线程处理，
// 处理器返回前不会切线程，因此 thread_local 足以承载请求级状态。
thread_local std::shared_ptr<ExportLease> g_request_lease;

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
  static ExportLimiter limiter(runtime_env_int("XIAOTU_EXPORT_CONCURRENCY", 2, 1));
  return limiter;
}

ExportLease acquire_report_export_slot() {
  ExportLease lease(report_export_limiter());
  if (!lease.held()) {
    throw AppError("EXPORT_BUSY", "导出任务较多，请稍后重试");
  }
  return lease;
}

std::shared_ptr<ExportLease> ensure_report_export_lease(
    std::shared_ptr<ExportLease> lease) {
  if (std::shared_ptr<ExportLease> held = take_request_export_lease()) {
    return held;
  }
  if (lease) return lease;
  return std::make_shared<ExportLease>(acquire_report_export_slot());
}

bool begin_request_export() {
  std::shared_ptr<ExportLease> lease = std::make_shared<ExportLease>(report_export_limiter());
  if (!lease->held()) return false;
  g_request_lease = std::move(lease);
  return true;
}

void end_request_export() { clear_request_export_lease(); }

void hold_request_export_lease(std::shared_ptr<ExportLease> lease) {
  g_request_lease = std::move(lease);
}

std::shared_ptr<ExportLease> take_request_export_lease() {
  return std::exchange(g_request_lease, nullptr);
}

void clear_request_export_lease() { g_request_lease.reset(); }

}  // namespace xiaotu
