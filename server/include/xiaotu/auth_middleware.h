#pragma once

#include <httplib.h>

#include <atomic>
#include <functional>
#include <string>

namespace xiaotu {

class Services;
class SessionStore;

// 认证中间件依赖的最小上下文：只引用 HttpServer 的成员，不持有生命周期。
struct AuthMiddlewareContext {
  Services& services;
  SessionStore& sessions;
  const std::string& mode;  // "local" / "server"
  const int& port;          // bind() 之后才确定，必须按引用读取
  std::atomic<bool>& maintenance;
  // 更新停机闸门：置位后除健康检查、更新状态与安装入口外的 API 一律 503。
  std::atomic<bool>& draining;
  // 在途业务请求计数：进入时 +1，响应写出前 -1；drain 依赖它归零。
  std::function<void()> inflight_enter;
  std::function<void()> inflight_leave;
};

// pre-routing 里若已计数，post-routing 用它取走并减计数。
// 线程局部标记保证异常/提前返回时不会重复减。
bool take_inflight_counted();

// 安装 pre-routing 认证与安全校验：会话续期、本机来源、API 版本协商、
// 维护态拦截、请求体上限、登录白名单、CSRF 与强制改密。
void install_auth_middleware(httplib::Server& server, AuthMiddlewareContext context);

}  // namespace xiaotu
