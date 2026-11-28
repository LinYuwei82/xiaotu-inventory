#include "xiaotu/http_guard.h"

#include <chrono>
#include <utility>

#include "xiaotu/context.h"
#include "xiaotu/http_json.h"
#include "xiaotu/metrics.h"
#include "xiaotu/permissions.h"

namespace xiaotu {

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
      handler(req, res);
    } catch (...) {
      RequestMetrics::instance().record(req.path, 500, elapsed_ms());
      throw;
    }
    RequestMetrics::instance().record(req.path, res.status, elapsed_ms());
  };
}

}  // namespace xiaotu

