#pragma once

// 报表查询参数的声明式读取：缺省值、整数 id、开关统一从这里取，
// 避免每个路由重复写 has_param / get_param_value / 手工缺省。
// 整数解析仍走 parse_id 的 400 语义，非法输入不会冒泡成 500。

#include <cstdint>
#include <string>
#include <utility>

#include "xiaotu/http_json.h"

namespace xiaotu {
namespace report_common {

class ReportParams {
 public:
  explicit ReportParams(const httplib::Request& req) : req_(req) {}

  bool has(const char* name) const { return req_.has_param(name); }

  std::string text(const char* name, std::string fallback = {}) const {
    return has(name) ? req_.get_param_value(name) : std::move(fallback);
  }

  std::int64_t id(const char* name, std::int64_t fallback = 0) const {
    return has(name) ? parse_id(req_.get_param_value(name)) : fallback;
  }

  // 开关：存在且不等于 "0" 即视为真（与前端口径一致）。
  bool flag(const char* name) const {
    return has(name) && req_.get_param_value(name) != "0";
  }

 private:
  const httplib::Request& req_;
};

}  // namespace report_common
}  // namespace xiaotu
