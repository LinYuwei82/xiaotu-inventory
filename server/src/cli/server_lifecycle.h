#pragma once

#include <string>

#include "cli_options.h"
#include "server_runtime.h"
#include "xiaotu/http_server.h"

namespace xiaotu::cli {

// 必须在 HttpServer 构造之后、bind 之前安装，保持原信号处理时序。
void install_signal_handlers();
void wait_for_stop(xiaotu::HttpServer& http);

xiaotu::ServerInfo make_server_info(const Options& options, const RuntimeConfig& runtime,
                                    int argc, char** argv);

// 成功时 bound_port 为实际端口；relayup 失败时已关闭日志并返回 false。
bool bind_and_start_service(xiaotu::HttpServer& http, xiaotu::Db& db,
                            const std::string& host, int port, const RuntimeConfig& runtime,
                            BootTiming& timing, int& bound_port);

void print_local_addresses(int port, const std::string& token, std::string& url);
void print_network_addresses(xiaotu::Services& services, const RuntimeConfig& runtime,
                             const char* program, int bound_port);

// 正常退出路径统一 stop + 日志关闭，并保留 WebView 返回码。
int stop_service(xiaotu::HttpServer& http, int exit_code = 0);

}  // namespace xiaotu::cli
