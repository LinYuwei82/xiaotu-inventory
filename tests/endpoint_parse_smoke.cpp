// 壳与服务端的启动握手行解析（shell/common/endpoint.h）。
//
// 服务端只写一行 ASCII JSON，壳必须能：等行收全、拒绝坏 JSON / 未知 schema、
// 拿到 url 与 pid；旧版服务端没有这一行时返回 ok=false 让调用方回退。

#include <iostream>
#include <string>

#include "endpoint.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++failures;
  }
}

}  // namespace

int main() {
  using xiaotu::host::parse_endpoint;

  const std::string full =
      "服务地址: http://127.0.0.1:54321\r\n"
      "XIAOTU_ENDPOINT {\"schema\":1,\"version\":\"1.0.29\",\"build\":123,\"pid\":4321,"
      "\"port\":54321,\"base_url\":\"http://127.0.0.1:54321\","
      "\"url\":\"http://127.0.0.1:54321/#t=abc123\"}\r\n";

  {
    const auto ep = parse_endpoint(full);
    check(ep.ok, "完整握手行应解析成功");
    check(ep.url == "http://127.0.0.1:54321/#t=abc123", "url 应含一次性 token");
    check(ep.base_url == "http://127.0.0.1:54321", "base_url 正确");
    check(ep.port == 54321, "port 正确");
    check(ep.pid == 4321ULL, "pid 正确");
    check(ep.version == "1.0.29", "version 正确");
    check(ep.build == 123ULL, "build 正确");
  }

  {
    // 行尾 \r\n：JSON 后面的 \r 属于行内容，必须自己容忍。
    check(parse_endpoint(full).ok, "CRLF 行尾应可解析");
  }

  {
    // 行还没收全（没有换行）：不能提前返回一个半截 URL。
    const auto cut = full.substr(full.find("XIAOTU_ENDPOINT "));
    const std::string no_newline = cut.substr(0, cut.size() - 2);  // 去掉尾部 \r\n
    check(!parse_endpoint(no_newline).ok, "缺换行的握手行不应解析");
  }

  {
    check(!parse_endpoint("").ok, "空输出不应解析");
    check(!parse_endpoint("XIAOTU_ENDPOINT {bad json}\n").ok, "坏 JSON 不应解析");
    check(!parse_endpoint("XIAOTU_ENDPOINT {\"schema\":2,\"url\":\"http://x\"}\n").ok,
          "未知 schema 不应解析");
    check(!parse_endpoint("XIAOTU_ENDPOINT {\"schema\":1}\n").ok, "缺 url 不应解析");
    check(!parse_endpoint("访问地址: http://127.0.0.1:1/#t=deadbeef\n").ok,
          "旧版只有人类可读行时应回退（ok=false）");
  }

  if (failures != 0) {
    std::cerr << failures << " 项失败" << std::endl;
    return 1;
  }
  std::cout << "endpoint_parse_smoke: OK" << std::endl;
  return 0;
}
