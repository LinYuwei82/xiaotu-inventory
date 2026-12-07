#include "cli_options.h"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>

#include "xiaotu/error.h"

#ifndef XIAOTU_VERSION
#define XIAOTU_VERSION "0.9.0"
#endif

namespace xiaotu::cli {
namespace {

int parse_port(const std::string& value) {
  // std::stoi 会接受 "8080abc" 这种前缀数字，也可能抛 invalid_argument/out_of_range，
  // 这里统一转成可读的参数错误。
  try {
    std::size_t used = 0;
    const int port = std::stoi(value, &used);
    if (used != value.size()) throw std::invalid_argument("trailing");
    return port;
  } catch (const std::exception&) {
    throw AppError("BAD_ARGUMENT", "--port 需要 1–65535 的整数，收到: " + value);
  }
}

void apply_value_option(Options& options, const std::string& arg, const std::string& value) {
  if (arg == "--port") {
    options.port = parse_port(value);
  } else if (arg == "--listen") {
    options.listen = value;
  } else if (arg == "--config") {
    options.config_path = value;
  } else if (arg == "--data") {
    options.data_dir = value;
  } else if (arg == "--restore") {
    options.restore_from = value;
  } else if (arg == "--set-password") {
    options.set_password_user = value;
  } else if (arg == "--partner-preview-format") {
    options.partner_preview_format = value;
  }
}

bool takes_value(const std::string& arg) {
  return arg == "--port" || arg == "--listen" || arg == "--config" || arg == "--data" ||
         arg == "--restore" || arg == "--set-password" || arg == "--partner-preview-format";
}

void apply_flag(Options& options, const std::string& arg) {
  if (arg == "--server") {
    options.server = true;
  } else if (arg == "--backup") {
    options.backup = true;
  } else if (arg == "--backup-daily") {
    options.backup_daily = true;
  } else if (arg == "--partner-preview") {
    options.partner_preview = true;
  } else if (arg == "--help" || arg == "-h") {
    options.show_help = true;
  } else {
    throw AppError("BAD_ARGUMENT", "无法识别的参数: " + arg);
  }
}

void validate(const Options& options) {
  if (options.port.has_value() && (*options.port < 1 || *options.port > 65535)) {
    throw AppError("BAD_ARGUMENT", "--port 应在 1–65535 之间");
  }
  if (options.partner_preview_format != "text" && options.partner_preview_format != "json" &&
      options.partner_preview_format != "csv") {
    throw AppError("BAD_ARGUMENT", "--partner-preview-format 只支持 text/json/csv");
  }
}

}  // namespace

void print_usage(const char* program) {
  std::cout << "小兔进销存 " << XIAOTU_VERSION << "\n\n"
            << "用法: " << program << " [选项]\n\n"
            << "不带参数启动 = 单机模式（仅监听 127.0.0.1；有 WebView 壳时打开窗口，否则打印浏览器地址）\n"
            << "  --server        以网络版启动，默认监听 0.0.0.0\n"
            << "  --port <端口>   网络版监听端口，默认 8080\n"
            << "  --listen <地址> 网络版监听地址，默认 0.0.0.0\n"
            << "  --data <目录>   数据目录，默认为系统应用数据目录\n"
            << "  --config <文件> 配置文件；默认依次查找 $XIAOTU_CONFIG、<数据目录>/config.toml\n"
            << "  --backup        立即生成一次数据库备份并退出\n"
            << "  --backup-daily  今天尚未成功备份时生成每日备份并清理旧备份（供定时任务调用）\n"
            << "  --restore <文件> 用指定备份覆盖当前数据库并退出（先自动留安全备份）\n"
            << "  --set-password <用户名> 用环境变量 XIAOTU_PASSWORD 设置该用户口令并退出\n"
            << "  --partner-preview 只读预览客户/供应商重复候选并退出\n"
            << "  --partner-preview-format <text|json|csv> 预览输出格式，默认 text\n"
            << "  --version       输出版本号\n"
            << "  --help          输出本帮助\n"
            << "\n配置优先级：命令行 > 环境变量 > config.toml > 内置默认。\n";
}

Options parse_args(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--version") {
      std::cout << XIAOTU_VERSION << std::endl;
      std::exit(0);
    }
    if (takes_value(arg) && i + 1 < argc) {
      apply_value_option(options, arg, argv[++i]);
    } else {
      // 与旧解析器一致：缺少尾值时不消费后续参数，最终按未知参数报错。
      apply_flag(options, arg);
    }
  }
  validate(options);
  return options;
}

std::string local_url(const std::string& base, const std::string& token) {
  return base + "/#t=" + token;
}

bool maintenance_only(const Options& options) {
  return options.backup || options.backup_daily || options.partner_preview;
}

bool service_start(const Options& options) {
  return !maintenance_only(options) && options.restore_from.empty() &&
         options.set_password_user.empty();
}

}  // namespace xiaotu::cli
