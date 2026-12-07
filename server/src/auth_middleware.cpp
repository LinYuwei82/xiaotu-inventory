#include "xiaotu/auth_middleware.h"

#include <cstddef>
#include <exception>
#include <optional>
#include <string>

#include "xiaotu/context.h"
#include "xiaotu/gen/edition_caps.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_util.h"
#include "xiaotu/ids.h"
#include "xiaotu/services.h"
#include "xiaotu/session_store.h"

namespace xiaotu {
namespace {

thread_local bool t_inflight_counted = false;

using Gate = std::optional<httplib::Server::HandlerResponse>;
constexpr auto kHandled = httplib::Server::HandlerResponse::Handled;
constexpr auto kUnhandled = httplib::Server::HandlerResponse::Unhandled;

// 更新停机期间仍放行的接口：健康检查、更新状态、安装入口本身。
bool drain_allowed_path(const std::string& path) {
  return path == "/api/health" || path == "/api/update/status" ||
         path == "/api/update/install";
}

// 上一个请求若因读请求体失败而没有走 post-routing，这里补减，避免计数泄漏。
void reset_inflight(const AuthMiddlewareContext& context) {
  if (t_inflight_counted) {
    if (context.inflight_leave) {
      context.inflight_leave();
    }
    t_inflight_counted = false;
  }
}

// 取会话并回写请求上下文；服务端滑动续期后同步延长浏览器 Cookie，
// 否则 Cookie 会比会话先过期。
std::optional<Session> establish_session(const AuthMiddlewareContext& context,
                                         const httplib::Request& req, httplib::Response& res) {
  const std::string sid = cookie_value(req, "sid");
  bool renewed = false;
  const SessionPolicy policy = context.services.settings.session_policy();
  const auto session =
      context.sessions.get(sid, policy.idle_minutes, policy.absolute_hours, &renewed);
  if (renewed) {
    res.set_header("Set-Cookie",
                   "sid=" + sid + cookie_attributes(req, policy.idle_minutes * 60));
  }
  current_context() = RequestContext{session ? session->user : std::string{},
                                     session ? session->role : std::string{},
                                     random_hex(8),
                                     session ? session->csrf : std::string{},
                                     session ? session->user_id : 0,
                                     session ? session->must_change_password : false,
                                     req.remote_addr,
                                     std::string{}};
  // 请求号回写响应头：前端报错时可直接带上，便于按 req 关联访问日志与审计。
  res.set_header("X-Request-Id", current_context().request_id);
  return session;
}

// 单机版只接受来自 127.0.0.1 的请求，防御 DNS rebinding。
Gate enforce_local_host(const AuthMiddlewareContext& context, const httplib::Request& req,
                        httplib::Response& res) {
  if (context.mode != "local") return std::nullopt;
  const std::string expected = "127.0.0.1:" + std::to_string(context.port);
  if (req.get_header_value("Host") != expected) {
    json_error(res, 403, "FORBIDDEN", "仅允许本机访问");
    return kHandled;
  }
  return std::nullopt;
}

#ifdef XIAOTU_DEV_WEB
// 开发态：前端跑在本地 dev server，允许其跨端口调用 API。
Gate handle_dev_cors(const httplib::Request& req, httplib::Response& res) {
  const std::string origin = req.get_header_value("Origin");
  if (origin.rfind("http://127.0.0.1:", 0) == 0 ||
      origin.rfind("http://localhost:", 0) == 0) {
    res.set_header("Access-Control-Allow-Origin", origin);
    res.set_header("Access-Control-Allow-Credentials", "true");
    res.set_header("Access-Control-Allow-Headers", "Content-Type, X-CSRF-Token, X-API-Version");
    res.set_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS");
    res.set_header("Vary", "Origin");
  }
  if (req.method == "OPTIONS") {
    res.status = 204;
    return kHandled;
  }
  return std::nullopt;
}
#endif

// 更新停机闸门：先拒绝新业务请求，再给在途请求计数。
// 健康检查、更新状态与安装入口本身不受影响；静态资源仍可加载维护页。
Gate enforce_drain_gate(const AuthMiddlewareContext& context, const httplib::Request& req,
                        httplib::Response& res, const std::string& path, bool is_api) {
  if (!is_api || drain_allowed_path(path)) return std::nullopt;
  if (context.draining.load()) {
    json_error(res, 503, "MAINTENANCE", "服务正在更新，暂时停止接单，请稍后重试");
    return kHandled;
  }
  if (context.inflight_enter) {
    context.inflight_enter();
    t_inflight_counted = true;
  }
  return std::nullopt;
}

// 能力协商：客户端带版本时只接受当前版本与 N-1，其余回 426 让其升级。
Gate enforce_api_version(const httplib::Request& req, httplib::Response& res,
                         const std::string& path, bool is_api) {
  if (!is_api || path == "/api/health") return std::nullopt;
  const std::string client_api = req.get_header_value("X-API-Version");
  if (client_api.empty()) return std::nullopt;
  int version = -1;
  try {
    version = std::stoi(client_api);
  } catch (const std::exception&) {
    version = -1;
  }
  if (version != gen::kApiVersion && version != gen::kApiVersion - 1) {
    json_error(res, 426, "API_VERSION_UNSUPPORTED",
               "客户端 API 版本不兼容：服务端 " + std::to_string(gen::kApiVersion) +
                   "，客户端 " + client_api);
    return kHandled;
  }
  return std::nullopt;
}

// 维护态（恢复向导已提交）：读请求放行，写请求明确拒绝，避免恢复期间继续下单。
Gate enforce_maintenance(const AuthMiddlewareContext& context, const httplib::Request& req,
                         httplib::Response& res) {
  if (context.maintenance.load() && state_changing(req.method)) {
    json_error(res, 503, "MAINTENANCE_MODE", "正在进行数据库恢复，写操作已暂停，请稍后重试");
    return kHandled;
  }
  return std::nullopt;
}

// 导入走原始二进制，其余 API 的请求体仍限制在 1MB。
// pre-routing 阶段请求体尚未读取，只能按 Content-Length 预检。
Gate enforce_body_limit(const httplib::Request& req, httplib::Response& res,
                        const std::string& path) {
  const bool is_import =
      path.size() > 7 && path.compare(path.size() - 7, 7, "/import") == 0;
  if (is_import) return std::nullopt;
  const std::string declared = req.get_header_value("Content-Length");
  std::size_t length = 0;
  try {
    length = declared.empty() ? 0 : static_cast<std::size_t>(std::stoull(declared));
  } catch (const std::exception&) {
    length = 0;
  }
  if (length > (1U << 20U)) {
    json_error(res, 413, "PAYLOAD_TOO_LARGE", "请求体超过 1MB 上限");
    return kHandled;
  }
  return std::nullopt;
}

// 登录前即可访问的端点。单机版本机口令的设置与跳过必须确认请求来自本机页面，
// 否则可被跨站改写门禁。
Gate allow_pre_auth_endpoints(const AuthMiddlewareContext& context, const httplib::Request& req,
                              httplib::Response& res, const std::string& path) {
  if (path == "/api/health") return kUnhandled;
  // 更新检查在登录前也可能发生（网络版轻量握手之前），且不返回敏感数据。
  if (path == "/api/update/check") return kUnhandled;
  if (path == "/api/session" && req.method == "POST") return kUnhandled;
  if ((path == "/api/local/password" || path == "/api/local/password/skip") &&
      req.method == "POST") {
    if (!local_page_request(req, context.port, context.mode)) {
      json_error(res, 403, "FORBIDDEN", "仅允许本机页面调用");
      return kHandled;
    }
    return kUnhandled;
  }
  // 用钥匙串里的长期凭据换会话同样发生在登录之前。
  if (path == "/api/local/remember" && req.method == "POST") return kUnhandled;
  if (path == "/api/login" && req.method == "POST") return kUnhandled;
  return std::nullopt;
}

// 优雅关闭：只允许回环地址；未登录时用一次性令牌（X-Xiaotu-Shutdown-Token）
// 鉴权，具体判定在路由内完成。已登录时继续走下面的 CSRF / 强制改密检查。
Gate handle_shutdown_endpoint(const httplib::Request& req, httplib::Response& res,
                              const std::string& path, const std::optional<Session>& session) {
  if (path != "/api/system/shutdown" || req.method != "POST") return std::nullopt;
  if (!shutdown_from_local_origin(req)) {
    json_error(res, 403, "FORBIDDEN", "仅允许本机访问");
    return kHandled;
  }
  if (!session.has_value()) {
    if (req.get_header_value("X-Xiaotu-Shutdown-Token").empty()) {
      json_error(res, 401, "UNAUTHORIZED", "未登录或会话已过期");
      return kHandled;
    }
    return kUnhandled;
  }
  return std::nullopt;
}

// Cookie 会话的写操作必须带同步令牌，防止跨站表单直接调用 API。
Gate enforce_session(const httplib::Request& req, httplib::Response& res,
                     const std::optional<Session>& session) {
  if (!session.has_value()) {
    json_error(res, 401, "UNAUTHORIZED", "未登录或会话已过期");
    return kHandled;
  }
  if (state_changing(req.method) &&
      !constant_time_equals(req.get_header_value("X-CSRF-Token"), session->csrf)) {
    json_error(res, 403, "CSRF_INVALID", "请求缺少有效的 CSRF 令牌");
    return kHandled;
  }
  return std::nullopt;
}

// 强制改密：除改密、退出与查看自身信息外的接口一律拒绝，前端据此跳改密页。
Gate enforce_password_change(const httplib::Request& req, httplib::Response& res,
                             const Session& session) {
  if (session.must_change_password && req.path != "/api/password/change" &&
      req.path != "/api/session/logout" && req.path != "/api/me") {
    json_error(res, 403, "MUST_CHANGE_PASSWORD", "请先修改口令后再使用其他功能");
    return kHandled;
  }
  return std::nullopt;
}

// 传输层门禁：本机 Host → 开发态跨域 → 更新停机 → API 版本。
Gate enforce_transport_gates(const AuthMiddlewareContext& context, const httplib::Request& req,
                             httplib::Response& res, const std::string& path, bool is_api) {
  if (auto gate = enforce_local_host(context, req, res)) return gate;
#ifdef XIAOTU_DEV_WEB
  if (auto gate = handle_dev_cors(req, res)) return gate;
#endif
  if (auto gate = enforce_drain_gate(context, req, res, path, is_api)) return gate;
  return enforce_api_version(req, res, path, is_api);
}

}  // namespace

bool take_inflight_counted() {
  const bool counted = t_inflight_counted;
  t_inflight_counted = false;
  return counted;
}

void install_auth_middleware(httplib::Server& server, AuthMiddlewareContext context) {
  server.set_pre_routing_handler([context](const httplib::Request& req,
                                           httplib::Response& res) {
    reset_inflight(context);
    const std::optional<Session> session = establish_session(context, req, res);

    const std::string& path = req.path;
    const bool is_api = path.rfind("/api/", 0) == 0;
    if (auto gate = enforce_transport_gates(context, req, res, path, is_api)) {
      return *gate;
    }
    if (!is_api) {
      return kUnhandled;
    }
    if (auto gate = enforce_maintenance(context, req, res)) return *gate;
    if (auto gate = enforce_body_limit(req, res, path)) return *gate;
    if (auto gate = allow_pre_auth_endpoints(context, req, res, path)) return *gate;
    if (auto gate = handle_shutdown_endpoint(req, res, path, session)) return *gate;
    if (auto gate = enforce_session(req, res, session)) return *gate;
    if (auto gate = enforce_password_change(req, res, *session)) return *gate;
    return kUnhandled;
  });
}

}  // namespace xiaotu
