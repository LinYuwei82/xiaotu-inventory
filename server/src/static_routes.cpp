#include <httplib.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "xiaotu/http_json.h"
#include "xiaotu/http_server.h"
#include "xiaotu/resources.h"

namespace xiaotu {
namespace {

// 强校验器：按内嵌资源内容做 FNV-1a 64 位哈希。
// 内嵌资源没有文件 mtime，用内容哈希而非构建号：资源跨版本不变时缓存继续有效，
// 内容一变 ETag 必然变化，不会把旧资源当成新资源。
std::string resource_etag(const resources::Resource& resource) {
  std::uint64_t hash = 1469598103934665603ULL;
  for (std::size_t i = 0; i < resource.size; ++i) {
    hash ^= resource.data[i];
    hash *= 1099511628211ULL;
  }
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "\"%016llx\"",
                static_cast<unsigned long long>(hash));
  return buffer;
}

std::string_view trim(std::string_view value) {
  while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
    value.remove_prefix(1);
  }
  while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
    value.remove_suffix(1);
  }
  return value;
}

// If-None-Match 允许逗号分隔多个校验器、也允许 W/ 弱前缀；
// 304 判定按 RFC 7232 的弱比较，前缀不影响结果。
bool etag_matches(std::string_view header, std::string_view etag) {
  std::size_t pos = 0;
  while (pos <= header.size()) {
    const std::size_t comma = header.find(',', pos);
    std::string_view item = header.substr(
        pos, comma == std::string_view::npos ? std::string_view::npos : comma - pos);
    item = trim(item);
    if (item.size() > 2 && item.substr(0, 2) == "W/") {
      item.remove_prefix(2);
    }
    if (item == "*" || item == etag) return true;
    if (comma == std::string_view::npos) break;
    pos = comma + 1;
  }
  return false;
}

// 内嵌资源统一出口：带 ETag 与 no-cache。浏览器每次回源时若命中 If-None-Match，
// 只回 304 头，不再重传整包；未命中才写正文。
void send_embedded(const httplib::Request& req, httplib::Response& res,
                   const resources::Resource& resource) {
  const std::string etag = resource_etag(resource);
  res.set_header("ETag", etag);
  res.set_header("Cache-Control", "no-cache");
  if (etag_matches(req.get_header_value("If-None-Match"), etag)) {
    res.status = 304;
    return;
  }
  res.set_content(reinterpret_cast<const char*>(resource.data), resource.size,
                  std::string(resource.content_type));
}

}  // namespace

void HttpServer::register_static_routes() {
  // 浏览器会无条件请求 /favicon.ico：返回内嵌图标，未内嵌（开发态）时保持 204。
  server_->Get("/favicon.ico", [](const httplib::Request& req, httplib::Response& res) {
    resources::Resource resource;
    if (!resources::find("/favicon.ico", resource)) {
      res.status = 204;
      return;
    }
    send_embedded(req, res, resource);
  });

  server_->Get("/", [](const httplib::Request& req, httplib::Response& res) {
    resources::Resource resource;
    if (!resources::find("/index.html", resource)) {
      json_error(res, 503, "NO_WEB_ASSET", "未内嵌前端资源（开发态请使用 dev server）");
      return;
    }
    send_embedded(req, res, resource);
  });

  server_->Get(R"(/([A-Za-z0-9_.\-/]+))",
               [](const httplib::Request& req, httplib::Response& res) {
                 resources::Resource resource;
                 if (!resources::find("/" + req.matches[1].str(), resource)) {
                   res.status = 404;
                   res.set_content("Not Found", "text/plain; charset=utf-8");
                   return;
                 }
                 send_embedded(req, res, resource);
               });
}

}  // namespace xiaotu
