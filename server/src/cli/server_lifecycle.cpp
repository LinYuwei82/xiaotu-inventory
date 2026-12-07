#include "server_lifecycle.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <thread>

#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/relayup_bridge.h"
#include "xiaotu/update.h"
#include "xiaotu/update_intent.h"
#include "xiaotu/user_service.h"

#include "nlohmann/json.hpp"

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace xiaotu::cli {
namespace {

std::atomic<bool> g_stop{false};

void on_signal(int) { g_stop = true; }

unsigned long long current_pid() {
#if defined(_WIN32)
  return static_cast<unsigned long long>(GetCurrentProcessId());
#else
  return static_cast<unsigned long long>(getpid());
#endif
}

bool apply_update_handoff(xiaotu::Db& database, const RuntimeConfig& runtime) {
  if (!xiaotu::relayup_handoff_active()) return true;
  const int build = static_cast<int>(xiaotu::current_build_number());
  xiaotu::append_update_timeline(
      runtime.data_dir, "new_process_start",
      "version=" + std::string(xiaotu::current_product_version()) +
          " build=" + std::to_string(build));
  const xiaotu::UpdateProbeResult probe =
      xiaotu::run_business_probe(database, runtime.data_dir, xiaotu::target_schema_version());
  if (!probe.ok) {
    xiaotu::append_update_timeline(runtime.data_dir, "probe_failed", probe.error);
    xiaotu::log_error("更新业务探针失败：" + probe.error);
    xiaotu::relayup_report_failure(build, probe.error);
    return false;
  }
  xiaotu::append_update_timeline(
      runtime.data_dir, "probe_passed",
      "schema=v" + std::to_string(database.schema_version()));
  std::string ready_error;
  if (!xiaotu::relayup_report_ready(build, ready_error)) {
    xiaotu::append_update_timeline(runtime.data_dir, "ready_failed", ready_error);
    xiaotu::log_error("relayup ready 报告失败：" + ready_error);
    return false;
  }
  xiaotu::append_update_timeline(runtime.data_dir, "ready_ack",
                                 "build=" + std::to_string(build));
  xiaotu::UpdateIntentRecord intent;
  if (xiaotu::read_update_intent(runtime.data_dir, intent)) {
    std::string state_error;
    if (!xiaotu::update_intent_state(runtime.data_dir, "committed", "", &state_error)) {
      xiaotu::log_warn("更新意图状态写入失败：" + state_error);
    }
    xiaotu::remove_update_intent(runtime.data_dir);
  }
  xiaotu::append_update_timeline(runtime.data_dir, "committed",
                                 "build=" + std::to_string(build));
  xiaotu::log_info("更新已提交，开始对外服务 build=" + std::to_string(build));
  return true;
}

void print_endpoint(const std::string& base, int port, const std::string& url) {
  const nlohmann::json endpoint{
      {"schema", 1},
      {"version", xiaotu::current_product_version()},
      {"build", static_cast<unsigned long long>(xiaotu::current_build_number())},
      {"pid", current_pid()},
      {"port", port},
      {"base_url", base},
      {"url", url},
  };
  std::cerr << "XIAOTU_ENDPOINT " << endpoint.dump() << std::endl;
}

bool handoff_failed() {
  xiaotu::log_error("更新探针未通过，进程退出以触发 relayup 回滚");
  xiaotu::shutdown_logging();
  return false;
}

}  // namespace

void install_signal_handlers() {
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
}

void wait_for_stop(xiaotu::HttpServer& http) {
  while (!g_stop && http.serving()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
}

xiaotu::ServerInfo make_server_info(const Options& options, const RuntimeConfig& runtime,
                                    int argc, char** argv) {
  return xiaotu::ServerInfo{
      .mode = options.server ? "server" : "local",
      .app_name = "小兔进销存",
      .version = XIAOTU_VERSION,
      .data_dir_warning = runtime.data_dir_warning,
      .data_dir = runtime.data_dir.string(),
      .database_path = runtime.database_path.string(),
      .listen_host = options.server ? runtime.listen : std::string{},
      .backup_dir = runtime.backup_dir.string(),
      .backup_dir_custom =
          runtime.file_config.backup_dir.has_value() &&
          !runtime.file_config.backup_dir->empty(),
      .update_manifest_file = runtime.file_config.update_manifest_file.value_or(""),
      .update_manifest_url = runtime.file_config.update_manifest_url.value_or(""),
      .update_channel = runtime.file_config.update_channel.value_or("stable"),
      .update_min_supported_version =
          runtime.file_config.update_min_supported_version.value_or(""),
      .update_rollout_percent = runtime.file_config.update_rollout_percent.value_or(100),
      .update_public_key_file = runtime.file_config.update_public_key_file.value_or(""),
      .update_verifier_python =
          runtime.file_config.update_verifier_python.value_or("python3"),
      .update_verifier_script = runtime.file_config.update_verifier_script.value_or(""),
      .update_auto_check = runtime.file_config.update_auto_check.value_or(true),
      .update_prefetch = runtime.file_config.update_prefetch.value_or(true),
      .launch_args = capture_launch_args(argc, argv),
  };
}

bool bind_and_start_service(xiaotu::HttpServer& http, xiaotu::Db& db,
                            const std::string& host, int port, const RuntimeConfig& runtime,
                            BootTiming& timing, int& bound_port) {
  bound_port = http.bind(host, port);
  xiaotu::log_info("监听 " + host + ":" + std::to_string(bound_port));
  if (!apply_update_handoff(db, runtime)) return handoff_failed();
  http.serve_async();
  xiaotu::log_info("启动耗时 阶段=就绪可访问 elapsed=" + std::to_string(timing.elapsed_ms()) +
                   "ms");
  return true;
}

void print_local_addresses(int port, const std::string& token, std::string& url) {
  const std::string base = "http://127.0.0.1:" + std::to_string(port);
  url = local_url(base, token);
#if defined(XIAOTU_DEV_WEB)
  const char* dev = std::getenv("XIAOTU_DEV_URL");
  const std::string dev_url = dev != nullptr && *dev != '\0' ? dev : "http://127.0.0.1:5173";
  url = dev_url + "/?api=" + base + "#t=" + token;
  std::cout << "开发态前端: " << dev_url << "（修改 web/ 后刷新即可，无需重新编译）" << std::endl;
#endif
  // 一次性访问地址含 bootstrap token：走 stderr 而不是 stdout，
  // 避免服务化/launchd 场景把令牌写进日志；Windows 壳的 stdout/stderr
  // 汇入同一管道，解析 /#t= 不受影响。
  std::cout << "服务地址: " << base << std::endl;
  std::cerr << "访问地址: " << url << std::endl;
  // 机器可读握手行（单行 ASCII JSON，解析实现见 shell/common/endpoint.h）：
  // 桌面壳据 pid 确认这是自己拉起的实例，直接取 url，不再解析中文或依赖输出编码。
  // token 仍然只出现在 stderr，不写 stdout、不落盘、不进日志。
  print_endpoint(base, port, url);
}

void print_network_addresses(xiaotu::Services& services, const RuntimeConfig& runtime,
                             const char* program, int bound_port) {
  std::cout << "服务地址: http://" << runtime.listen << ":" << bound_port << "/\n"
            << "局域网访问时，把监听地址换成本机 IP；使用用户名与口令登录。" << std::endl;
  if (!services.users.has_password(1)) {
    std::cout << "警告: 内置管理员尚未设置口令。请先执行（服务可先停止）:\n"
              << "  XIAOTU_PASSWORD=<新口令> " << program
              << " --data <数据目录> --set-password admin" << std::endl;
    xiaotu::log_warn("内置管理员尚未设置口令");
  }
}

int stop_service(xiaotu::HttpServer& http, int exit_code) {
  http.stop();
  xiaotu::log_info("退出");
  xiaotu::shutdown_logging();
  return exit_code;
}

}  // namespace xiaotu::cli
