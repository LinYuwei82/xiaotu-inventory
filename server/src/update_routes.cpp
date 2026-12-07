#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include "xiaotu/audit.h"
#include "xiaotu/backup.h"
#include "xiaotu/context.h"
#include "xiaotu/error.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_server.h"
#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/platform.h"
#include "xiaotu/relayup_bridge.h"
#include "xiaotu/services.h"
#include "xiaotu/update.h"
#include "xiaotu/update_install.h"
#include "xiaotu/update_intent.h"
#include "xiaotu/update_service.h"

namespace xiaotu {
namespace {

std::uintmax_t file_size_or_zero(const std::filesystem::path& path) {
  std::error_code error;
  const auto size = std::filesystem::file_size(path, error);
  return error ? 0 : size;
}

}  // namespace

void HttpServer::register_update_routes() {
  // 更新检查：免登录，只读；不采集匿名统计。清单由部署侧同步到本地文件，
  // 服务端不在此处发起 HTTPS 请求（见 docs/进销存技术方案.md 6.8）。
  register_update_check_route();

  // 更新状态：设置页用。版本、schema 与平台全部由服务端自身给出，
  // 前端只展示「当前版本 / 最新版本 / 发布日期 / 是否已是最新 / 失败原因」。
  register_update_status_route();

  // 下载安装包：后台执行（大包会超过 15 秒写超时），下载完成后校验 sha256 与签名。
  // 校验失败不保留文件，原因写入日志与任务状态，前端轮询 /api/update/status 展示。
  register_update_download_route();

  // 取消后台下载：置位取消标志并唤醒退避等待；正在跑的 curl 会被终止，
  // 任务状态随后由下载线程改为 canceled，前端轮询 /api/update/status 获取结果。
  register_update_cancel_route();

  // 安装更新：必须显式 confirm。服务端复验安装包哈希与签名后，准备替换脚本、
  // 返回响应，然后优雅退出；脚本等进程退出后备份旧程序、覆盖新程序并按原参数重启。
  // 失败时脚本回滚旧程序，不留下无法启动的状态。
  register_update_install_route();
}

}  // namespace xiaotu
