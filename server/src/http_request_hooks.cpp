#include <httplib.h>

#include <chrono>
#include <deque>
#include <exception>
#include <mutex>
#include <string>

#include "xiaotu/audit.h"
#include "xiaotu/auth_middleware.h"
#include "xiaotu/context.h"
#include "xiaotu/error.h"
#include "xiaotu/export_gate.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/log.h"
#include "xiaotu/metrics.h"
#include "xiaotu/http_server.h"
#include "xiaotu/services.h"

namespace xiaotu {
namespace {

// 审计里保留筛选条件，便于回答「导出了哪个期间、哪个仓库」；过长的查询串截断。
std::string query_text(const httplib::Request& req) {
  std::string text;
  for (const auto& [key, value] : req.params) {
    if (!text.empty()) {
      text += "&";
    }
    text += key + "=" + value;
  }
  if (text.size() > 400) {
    text.resize(400);
    text += "…";
  }
  return text;
}

}  // namespace

void HttpServer::install_request_hooks() {
  // 访问日志只记录方法、路径、状态与请求标识；查询串、Cookie 与请求体不落盘。
  server_->set_logger([](const httplib::Request& req, const httplib::Response& res) {
    const auto& context = current_context();
    std::string line = req.method + " " + req.path + " " + std::to_string(res.status);
    if (!context.request_id.empty()) {
      line += " req=" + context.request_id;
    }
    log_message(LogLevel::Info, line);
  });

  // 导出成功的请求在响应写出之前落审计（httplib 的 post_routing 钩子在
  // 响应行/头/体之前执行）：否则浏览器先收到 200、审计稍后才入库，
  // 客户端立刻查询会数不到，进程异常退出时也可能丢掉这条审计。
  // 失败或被权限拦下的请求不记；写审计失败只记日志，不改变已确定的响应。
  server_->set_post_routing_handler(
      [this](const httplib::Request& req, httplib::Response& res) {
        // 先减在途计数（包括提前返回的分支）；drain 以它归零为准。
        if (take_inflight_counted() && inflight_.fetch_sub(1) == 1) {
          inflight_cv_.notify_all();
        }
        if (res.status != 200 || !is_export_request(req)) {
          return;
        }
        // 只记录已登录用户的导出；未登录的 /api/health 或静态资源即使带
        // format=csv 也不会产生审计写入。
        if (current_context().user.empty()) {
          return;
        }
        try {
          const std::string detail = query_text(req);
          services_.db.write([&](Conn& conn) {
            audit_write(conn, "export", "report", 0, req.path, detail);
          });
        } catch (const std::exception& error) {
          log_warn(std::string("导出审计写入失败: ") + error.what());
        }
      });

  server_->set_exception_handler([](const httplib::Request&, httplib::Response& res,
                                    std::exception_ptr ep) {
    try {
      std::rethrow_exception(ep);
    } catch (const AppError& error) {
      json_from_exception(res, error);
    } catch (const std::exception& error) {
      json_from_exception(res, error);
    } catch (...) {
      json_error(res, 500, "INTERNAL", "服务器内部错误");
    }
  });
}

namespace {

// 本机回环地址：/api/metrics 允许无管理员会话的本机访问（运维脚本/诊断页）。
bool is_loopback(const std::string& addr) {
  return addr == "127.0.0.1" || addr == "::1" || addr == "::ffff:127.0.0.1";
}

// /api/metrics 自限流：单进程每分钟最多 30 次，避免监控把指标本身打成热点。
bool metrics_rate_allow() {
  static std::mutex mutex;
  static std::deque<std::chrono::steady_clock::time_point> hits;
  const auto now = std::chrono::steady_clock::now();
  std::lock_guard<std::mutex> lock(mutex);
  while (!hits.empty() && now - hits.front() > std::chrono::minutes(1)) {
    hits.pop_front();
  }
  if (hits.size() >= 30) {
    return false;
  }
  hits.push_back(now);
  return true;
}

nlohmann::json latency_buckets_json(const RequestMetrics::Snapshot& requests) {
  nlohmann::json buckets = nlohmann::json::array();
  for (std::size_t i = 0; i < RequestMetrics::kBoundCount; ++i) {
    if (requests.bounds_ms[i] == 0) break;
    buckets.push_back({{"le_ms", requests.bounds_ms[i]}, {"count", requests.buckets[i]}});
  }
  buckets.push_back({{"over", true}, {"count", requests.buckets[RequestMetrics::kBoundCount]}});
  return buckets;
}

nlohmann::json slow_samples_json(const Db::SqlStats& sql) {
  nlohmann::json samples = nlohmann::json::array();
  for (const Db::SlowBlockSample& sample : sql.slow_samples) {
    samples.push_back({{"elapsed_ms", sample.elapsed_ms}, {"at", sample.at}});
  }
  return samples;
}

nlohmann::json top_paths_json(const RequestMetrics::Snapshot& requests) {
  nlohmann::json paths = nlohmann::json::array();
  for (const auto& [path, count] : requests.top_paths) {
    paths.push_back({{"path", path}, {"count", count}});
  }
  return paths;
}

}  // namespace

void HttpServer::register_metrics_route() {
  // 运行指标：只读进程内计数，不查业务表、不落盘，避免监控本身放大开销。
  // 访问收紧：仅管理员或本机回环地址可读，并做每分钟 30 次的自限流。
  server_->Get("/api/metrics", [this](const httplib::Request& req,
                                      httplib::Response& res) {
    const RequestContext& ctx = current_context();
    if (ctx.role != "admin" && !is_loopback(req.remote_addr)) {
      json_error(res, 403, "FORBIDDEN", "运行指标仅管理员或本机可读");
      return;
    }
    if (!metrics_rate_allow()) {
      json_error(res, 429, "RATE_LIMITED", "运行指标请求过于频繁，请稍后重试");
      return;
    }
    const RequestMetrics::Snapshot requests = RequestMetrics::instance().snapshot();
    const Db::SqlStats sql = services_.db.sql_stats();
    const ExportLimiter& exports = report_export_limiter();
    json_ok(res, nlohmann::json{
                     {"requests",
                      {{"total", requests.total},
                       {"client_errors", requests.client_errors},
                       {"server_errors", requests.server_errors},
                       {"latency_ms",
                        {{"sum", requests.total_ms},
                         {"max", requests.max_ms},
                         {"buckets", latency_buckets_json(requests)}}},
                       {"top_paths", top_paths_json(requests)}}},
                     {"sql",
                      {{"blocks", sql.blocks},
                       {"slow", sql.slow_blocks},
                       {"slow_threshold_ms", sql.slow_threshold_ms},
                       {"slow_samples", slow_samples_json(sql)}}},
                     {"export",
                      {{"in_use", exports.in_use()},
                       {"limit", exports.limit()},
                       {"rejected", exports.rejected()}}},
                 });
  });
}

}  // namespace xiaotu
