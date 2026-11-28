#pragma once

#include <cstdint>
#include <string>

namespace xiaotu {

// 一次请求的上下文。由 HTTP 中间件在每个请求进入时填充，
// 供审计字段、权限校验等横切逻辑读取，业务代码无需层层传参。
// 默认角色为空：没有会话的调用方不会被当成任何一个角色，权限校验一律拒绝，
// 避免漏填上下文时隐式拿到管理员权限。后台任务用 set_system_context() 显式声明身份。
struct RequestContext {
  std::string user = "system";
  std::string role;
  std::string request_id;
  std::string csrf;
  std::int64_t user_id = 0;
  // 管理员重置口令后为 true：除改密与退出外的接口一律拒绝。
  bool must_change_password = false;
  // 审计来源：HTTP 请求的客户端地址；CLI / 无请求上下文时为空。
  std::string client_ip;
  // 审计请求号：客户端显式提供时才写入（如单据的幂等键），没有就留空。
  std::string audit_request_id;
};

RequestContext& current_context();

std::string current_user();

// 后台线程/CLI 入口显式声明系统身份：审计记 system，不授予任何角色权限。
void set_system_context();

}  // namespace xiaotu
