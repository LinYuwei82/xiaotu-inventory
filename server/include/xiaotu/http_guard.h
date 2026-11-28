#pragma once

#include <httplib.h>

#include <string>

namespace xiaotu {

// 导出请求识别：报表/主子表的 format=csv|xlsx，以及主数据 /export。
// guard 用它决定是否在请求入口先占导出并发槽位；审计也用它判断导出成功。
bool is_export_request(const httplib::Request& req);

// 路由声明式权限：guard("item.read", handler)。
// 未声明的权限码一律拒绝，避免「漏写校验」变成默认放行。
// 识别到导出请求时先占导出槽位（超限直接 429），再执行处理器，
// 保证缓冲型导出的重查询发生在拿槽位之后。
httplib::Server::Handler guard(std::string permission, httplib::Server::Handler handler);

}  // namespace xiaotu
