#pragma once

// 服务端 ↔ 桌面壳的启动握手：服务端在单机模式监听成功后，往 stderr 写一行
//   XIAOTU_ENDPOINT {"schema":1,"version":"1.0.29","build":123,"pid":4321,
//                    "port":54321,"base_url":"http://127.0.0.1:54321",
//                    "url":"http://127.0.0.1:54321/#t=<token>"}
// 整行是纯 ASCII，不含中文，壳按前缀截取整行再按 JSON 解析，不再依赖输出编码；
// 旧版服务端没有这一行时，壳仍回退到既有的 /#t= 标记解析。
//
// 这一份解析逻辑放在 shell/common，macOS / Windows 两个壳与单元测试共用：
// 纯 C++（只依赖仓库内 nlohmann/json），不含任何平台头。

#include <cstddef>
#include <string>

#include <nlohmann/json.hpp>

namespace xiaotu::host {

inline constexpr const char* kEndpointPrefix = "XIAOTU_ENDPOINT ";
inline constexpr int kEndpointSchema = 1;

struct Endpoint {
  bool ok = false;
  std::string url;       // 完整访问地址（含一次性 token）
  std::string base_url;  // http://127.0.0.1:port
  int port = 0;
  unsigned long long pid = 0;
  std::string version;
  unsigned long long build = 0;
};

// 从子进程累积输出里取握手行：
//   - 只认第一行以 '\n' 结尾的握手（没收到换行说明行还没读完，调用方继续等）；
//   - schema 不匹配或 JSON 非法时返回 ok=false，调用方走旧标记回退；
//   - pid 只解析不校验，由调用方比对子进程 pid，防止读到别的实例留下的输出。
inline Endpoint parse_endpoint(const std::string& output) {
  Endpoint endpoint;
  const std::string prefix = kEndpointPrefix;
  const std::size_t begin = output.find(prefix);
  if (begin == std::string::npos) return endpoint;
  const std::size_t line_start = begin + prefix.size();
  const std::size_t line_end = output.find('\n', line_start);
  if (line_end == std::string::npos) return endpoint;  // 行未收全
  std::string line = output.substr(line_start, line_end - line_start);
  // Windows 管道里服务端若以 \r\n 结尾，\r 会被算进行内容；JSON 解析前去掉行尾空白。
  while (!line.empty() &&
         (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
    line.pop_back();
  }
  const auto json = nlohmann::json::parse(line, nullptr, false);
  if (json.is_discarded() || !json.is_object()) return endpoint;
  if (json.value("schema", 0) != kEndpointSchema) return endpoint;
  endpoint.url = json.value("url", std::string{});
  endpoint.base_url = json.value("base_url", std::string{});
  endpoint.port = json.value("port", 0);
  endpoint.pid = json.value("pid", 0ULL);
  endpoint.version = json.value("version", std::string{});
  endpoint.build = json.value("build", 0ULL);
  endpoint.ok = !endpoint.url.empty();
  return endpoint;
}

}  // namespace xiaotu::host
