#include "xiaotu/http_server.h"

#include <httplib.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include "xiaotu/auth_middleware.h"
#include "xiaotu/error.h"
#include "xiaotu/export_gate.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/ids.h"
#include "xiaotu/log.h"
#include "xiaotu/masterdata_io.h"
#include "xiaotu/metrics.h"
#include "xiaotu/routes.h"
#include "xiaotu/runtime_tuning.h"

namespace xiaotu {

HttpServer::HttpServer(Services& services, ServerInfo info, std::string bootstrap_token)
    : services_(services),
      info_(std::move(info)),
      bootstrap_token_(std::move(bootstrap_token)),
      bootstrap_expire_(std::chrono::steady_clock::now() + std::chrono::minutes(10)),
      sessions_(services.db),
      server_(std::make_unique<httplib::Server>()) {
  // 优雅关闭的一次性令牌：写入数据目录下的隐藏文件（0600），成功后删除。
  // 日志只打印路径，绝不打印令牌本身。
  if (!info_.data_dir.empty()) {
    const std::filesystem::path token_file =
        std::filesystem::path(info_.data_dir) / ".shutdown-token";
    if (shutdown_token_.issue(token_file)) {
      log_info("关闭令牌已写入 " + token_file.string());
    } else {
      log_warn("关闭令牌写入失败，本次仅管理员会话可触发关闭: " + token_file.string());
    }
  }

  configure_transport();
  install_request_hooks();
  install_auth_middleware(
      *server_,
      AuthMiddlewareContext{services_, sessions_, info_.mode, port_, maintenance_, draining_,
                            [this] { inflight_.fetch_add(1); },
                            [this] {
                              if (inflight_.fetch_sub(1) == 1) {
                                inflight_cv_.notify_all();
                              }
                            }});

  // 路由按职责分文件注册：构造只负责传输层配置与装配顺序。
  register_health_routes();
  register_update_routes();
  register_restore_routes();
  register_auth_routes();
  register_local_auth_routes();
  register_system_routes();
  // 先注册全部 API 业务路由，再注册静态资源兜底路由，避免正则把 /api/* 吞掉。
  register_routes();
  register_metrics_route();
  register_static_routes();
}

HttpServer::~HttpServer() { stop(); }

void HttpServer::configure_transport() {
  // 主数据导入按原始二进制上传，只给导入路径放宽到 5MB；
  // 其它接口仍在 pre-routing 里按 1MB 拦截，避免整体放大请求体上限。
  server_->set_payload_max_length(kImportMaxBytes);
  server_->set_read_timeout(15, 0);
  server_->set_write_timeout(15, 0);
  // 每个连接只处理一个请求（httplib 的计数为 0 表示一个都不处理，所以用 1）：
  // httplib 的线程池按连接占用线程，空闲长连接会把工作线程占到 keep-alive 超时
  // （默认 5s）为止；浏览器每个页面会开多条连接，用户一多新请求就要排队数秒。
  // 关掉复用后线程只在处理请求时被占用，局域网新建连接的开销远小于排队等待。
  server_->set_keep_alive_max_count(1);
  // 显式固定线程池：不依赖 httplib 的硬件并发默认值，避免不同机器上
  // 工作线程数漂移导致导出/慢查询的排队行为不可预期。
  // 规模与读连接池/导出闸门一起由启动参数决定（默认 8，可用 XIAOTU_HTTP_WORKERS 覆盖）。
  const RuntimeTuning tuning = load_runtime_tuning();
  server_->new_task_queue = [workers = tuning.http_workers] {
    return new httplib::ThreadPool(static_cast<std::size_t>(workers));
  };
  // 延迟桶上界随启动参数生效；空列表保持默认 10/50/100/300/1000/3000。
  std::vector<std::uint64_t> latency_bounds;
  latency_bounds.reserve(tuning.latency_buckets.size());
  for (const int bound : tuning.latency_buckets) {
    latency_bounds.push_back(static_cast<std::uint64_t>(bound));
  }
  RequestMetrics::instance().configure_latency_bounds(latency_bounds);
}

int HttpServer::bind(const std::string& host, int port) {
  int actual = -1;
  if (port == 0) {
    actual = server_->bind_to_any_port(host);
  } else if (server_->bind_to_port(host, port)) {
    actual = port;
  }
  if (actual <= 0) {
    throw AppError("BIND_FAILED", "无法监听 " + host + ":" + std::to_string(port));
  }
  port_ = actual;
  return actual;
}

void HttpServer::serve_async() {
  serving_ = true;
  start_update_scheduler();
  thread_ = std::thread([this] {
    server_->listen_after_bind();
    serving_ = false;
  });
}

void HttpServer::serve_blocking() {
  serving_ = true;
  server_->listen_after_bind();
  serving_ = false;
}

void HttpServer::stop() {
  // 先唤醒定时等待与下载退避等待，并中止正在跑的下载，避免退出时等满 10 分钟。
  stopping_ = true;
  update_job_cancel_ = true;
  update_job_cv_.notify_all();
  update_scheduler_cv_.notify_all();
  if (shutdown_thread_.joinable()) {
    shutdown_thread_.join();
  }
  // 先停调度线程：它可能在退出瞬间再拉起一次下载，必须先确保不会再新增任务。
  if (update_scheduler_thread_.joinable()) {
    update_scheduler_thread_.join();
  }
  // 下载线程可能仍在跑 curl；停止监听后等它收尾，避免析构时访问已释放的成员。
  if (update_job_thread_.joinable()) {
    update_job_thread_.join();
  }
  // 关闭线程已经 stop 过监听套接字，这里不再重复调用，避免并发断言。
  if (!shutdown_started_.load() && server_) {
    server_->stop();
  }
  if (thread_.joinable()) {
    thread_.join();
  }
}

bool HttpServer::begin_update_drain(std::chrono::milliseconds timeout, std::string& error) {
  // 收敛条件：已计入 inflight_ 的业务请求全部处理完（inflight_ == 0）。
  // timeout 只是上限；超时说明存在超过该时长的请求，此时恢复接单并中止更新，
  // 不强杀请求、不带着未完成的写在途请求继续 checkpoint/备份。
  draining_.store(true);
  std::unique_lock<std::mutex> lock(inflight_mutex_);
  if (!inflight_cv_.wait_for(lock, timeout, [this] { return inflight_.load() == 0; })) {
    error = "在途请求未在超时内归零（剩余 " + std::to_string(inflight_.load()) + "）";
    lock.unlock();
    draining_.store(false);
    return false;
  }
  return true;
}

void HttpServer::end_update_drain() { draining_.store(false); }

void HttpServer::register_routes() { register_all_routes(*server_, services_); }

bool HttpServer::consume_bootstrap_token(const std::string& token) {
  std::lock_guard<std::mutex> lock(bootstrap_mutex_);
  if (bootstrap_used_ || token.empty()) {
    return false;
  }
  if (std::chrono::steady_clock::now() > bootstrap_expire_) {
    return false;
  }
  if (!constant_time_equals(token, bootstrap_token_)) {
    return false;
  }
  bootstrap_used_ = true;
  return true;
}

}  // namespace xiaotu
