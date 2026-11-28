#include "xiaotu/http_guard.h"

#include <chrono>
#include <memory>
#include <string>
#include <utility>

#include "xiaotu/context.h"
#include "xiaotu/export_gate.h"
#include "xiaotu/http_json.h"
#include "xiaotu/metrics.h"
#include "xiaotu/permissions.h"

namespace xiaotu {
namespace {

// 请求级租约绑定：guard 作用域结束时清掉当前线程的预占槽位。
// 导出函数会把它取走交给 provider（流式响应在处理器返回后仍需持槽）。
struct RequestLeaseBinding {
  bool bound = false;
  ~RequestLeaseBinding() {
    if (bound) clear_request_export_lease();
  }
};

}  // namespace

bool is_export_request(const httplib::Request& req) {
  if (req.method != "GET") {
    return false;
  }
  constexpr std::size_t kExportSuffix = 7;  // "/export"
  if (req.path.size() >= kExportSuffix &&
      req.path.compare(req.path.size() - kExportSuffix, kExportSuffix, "/export") == 0) {
    return true;
  }
  if (!req.has_param("format")) {
    return false;
  }
  const std::string format = req.get_param_value("format");
  return format == "csv" || format == "xlsx";
}

httplib::Server::Handler guard(std::string permission, httplib::Server::Handler handler) {
  return [permission = std::move(permission), handler = std::move(handler)](
             const httplib::Request& req, httplib::Response& res) {
    if (!role_has_permission(current_context().role, permission)) {
      json_error(res, 403, "FORBIDDEN", "没有权限执行该操作: " + permission);
      return;
    }
    // 所有走 guard 的 API 都在这一个出口计时：请求计数、状态码与延迟桶。
    // 处理器抛异常时也记一次 500，再交给统一异常处理生成响应。
    const auto started = std::chrono::steady_clock::now();
    const auto elapsed_ms = [&started] {
      return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
          .count();
    };
    try {
      // 导出请求在入口先占槽：重查询/序列化都发生在拿到槽位之后，
      // 超限时直接 429，不再让大查询先跑完才发现没位置。
      RequestLeaseBinding binding;
      if (is_export_request(req)) {
        if (!begin_request_export()) {
          RequestMetrics::instance().record(req.path, 429, elapsed_ms());
          json_error(res, 429, "EXPORT_BUSY", "导出任务较多，请稍后重试");
          return;
        }
        binding.bound = true;
      }
      handler(req, res);
    } catch (...) {
      RequestMetrics::instance().record(req.path, 500, elapsed_ms());
      throw;
    }
    RequestMetrics::instance().record(req.path, res.status, elapsed_ms());
  };
}

}  // namespace xiaotu
