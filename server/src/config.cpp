#include "xiaotu/config.h"

#include <cctype>
#include <fstream>
#include <set>
#include <string>
#include <string_view>

#include "xiaotu/error.h"
#include "xiaotu/update.h"

namespace xiaotu {
namespace {

std::string trim(std::string_view text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return std::string(text.substr(begin, end - begin));
}

// 去掉行尾注释；引号内的 # 保留。
std::string strip_comment(const std::string& line) {
  bool in_string = false;
  bool escaped = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char ch = line[i];
    if (in_string) {
      if (escaped) {
        escaped = false;
      } else if (ch == '\\') {
        escaped = true;
      } else if (ch == '"') {
        in_string = false;
      }
      continue;
    }
    if (ch == '"') {
      in_string = true;
    } else if (ch == '#') {
      return line.substr(0, i);
    }
  }
  return line;
}

[[noreturn]] void fail(const std::filesystem::path& path, int line_no, const std::string& detail) {
  throw AppError("INVALID_CONFIG", path.string() + " 第 " + std::to_string(line_no) + " 行：" + detail);
}

std::string parse_string(const std::string& raw, const std::filesystem::path& path, int line_no) {
  if (raw.size() < 2 || raw.front() != '"' || raw.back() != '"') {
    fail(path, line_no, "字符串需要用双引号包裹");
  }
  std::string out;
  for (std::size_t i = 1; i + 1 < raw.size(); ++i) {
    const char ch = raw[i];
    if (ch != '\\') {
      out.push_back(ch);
      continue;
    }
    if (i + 2 >= raw.size()) {
      fail(path, line_no, "字符串以未完成的转义结尾");
    }
    const char escaped = raw[++i];
    switch (escaped) {
      case '"':
      case '\\':
        out.push_back(escaped);
        break;
      case 'n':
        out.push_back('\n');
        break;
      case 't':
        out.push_back('\t');
        break;
      default:
        fail(path, line_no, std::string("不支持的转义：\\") + escaped);
    }
  }
  return out;
}

std::int64_t parse_int(const std::string& raw, const std::filesystem::path& path, int line_no) {
  if (raw.empty()) {
    fail(path, line_no, "缺少数值");
  }
  std::size_t consumed = 0;
  long long value = 0;
  try {
    value = std::stoll(raw, &consumed, 10);
  } catch (const std::exception&) {
    fail(path, line_no, "不是合法整数：" + raw);
  }
  if (consumed != raw.size()) {
    fail(path, line_no, "不是合法整数：" + raw);
  }
  return value;
}

bool parse_bool(const std::string& raw, const std::filesystem::path& path, int line_no) {
  if (raw == "true") {
    return true;
  }
  if (raw == "false") {
    return false;
  }
  fail(path, line_no, "布尔值只能是 true 或 false：" + raw);
}

std::string ascii_lowercase(std::string value) {
  for (char& ch : value) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return value;
}

bool assign_server(ConfigValues& values, const std::string& key, const std::string& raw,
                   const std::filesystem::path& path, int line_no) {
  if (key == "listen") {
    const std::string value = parse_string(raw, path, line_no);
    if (value.empty()) {
      fail(path, line_no, "server.listen 不能为空");
    }
    values.listen = value;
    return true;
  }
  if (key == "port") {
    const std::int64_t value = parse_int(raw, path, line_no);
    if (value < 1 || value > 65535) {
      fail(path, line_no, "server.port 应在 1–65535 之间");
    }
    values.port = static_cast<int>(value);
    return true;
  }
  return false;
}

bool assign_storage(ConfigValues& values, const std::string& key, const std::string& raw,
                    const std::filesystem::path& path, int line_no) {
  if (key == "data_dir") {
    const std::string value = parse_string(raw, path, line_no);
    if (value.empty()) {
      fail(path, line_no, "storage.data_dir 不能为空");
    }
    values.data_dir = value;
    return true;
  }
  if (key == "backup_dir") {
    // 空串合法：表示沿用 <data_dir>/backups。相对路径在解析阶段按数据目录展开。
    values.backup_dir = parse_string(raw, path, line_no);
    return true;
  }
  return false;
}

bool assign_log(ConfigValues& values, const std::string& key, const std::string& raw,
                const std::filesystem::path& path, int line_no) {
  if (key == "level") {
    std::string value = ascii_lowercase(parse_string(raw, path, line_no));
    if (value != "debug" && value != "info" && value != "warn" && value != "error") {
      fail(path, line_no, "log.level 只能是 debug / info / warn / error");
    }
    values.log_level = value;
    return true;
  }
  if (key == "dir") {
    const std::string value = parse_string(raw, path, line_no);
    if (value.empty()) {
      fail(path, line_no, "log.dir 不能为空");
    }
    values.log_dir = value;
    return true;
  }
  return false;
}

bool assign_sales(ConfigValues& values, const std::string& key, const std::string& raw,
                  const std::filesystem::path& path, int line_no) {
  if (key == "credit_limit_mode") {
    std::string value = ascii_lowercase(parse_string(raw, path, line_no));
    if (value != "warn" && value != "reject") {
      fail(path, line_no, "sales.credit_limit_mode 只能是 warn / reject");
    }
    values.credit_limit_mode = value;
    return true;
  }
  return false;
}

// 更新源与灰度字段组。
bool assign_update_source(ConfigValues& values, const std::string& key, const std::string& raw,
                          const std::filesystem::path& path, int line_no) {
  if (key == "manifest_file") {
    const std::string value = parse_string(raw, path, line_no);
    if (value.empty()) {
      fail(path, line_no, "update.manifest_file 不能为空");
    }
    values.update_manifest_file = value;
    return true;
  }
  if (key == "manifest_url") {
    const std::string value = parse_string(raw, path, line_no);
    if (value.empty()) {
      fail(path, line_no, "update.manifest_url 不能为空");
    }
    // 清单签名能防篡改，但传输仍必须走 HTTPS，避免被降级或替换成旧清单。
    if (value.rfind("https://", 0) != 0) {
      fail(path, line_no, "update.manifest_url 必须以 https:// 开头");
    }
    values.update_manifest_url = value;
    return true;
  }
  if (key == "channel") {
    std::string value = ascii_lowercase(parse_string(raw, path, line_no));
    if (value != "stable" && value != "beta") {
      fail(path, line_no, "update.channel 只能是 stable / beta");
    }
    values.update_channel = value;
    return true;
  }
  if (key == "min_supported_version") {
    const std::string value = parse_string(raw, path, line_no);
    ProductVersion ignored;
    if (!parse_product_version(value, ignored)) {
      fail(path, line_no, "update.min_supported_version 必须形如 1.2.3");
    }
    values.update_min_supported_version = value;
    return true;
  }
  if (key == "rollout_percent") {
    const std::int64_t value = parse_int(raw, path, line_no);
    if (value < 0 || value > 100) {
      fail(path, line_no, "update.rollout_percent 应在 0–100 之间（0 表示停量，仅白名单放行）");
    }
    values.update_rollout_percent = static_cast<int>(value);
    return true;
  }
  return false;
}

// 验签相关字段组。
bool assign_update_verifier(ConfigValues& values, const std::string& key, const std::string& raw,
                            const std::filesystem::path& path, int line_no) {
  if (key == "public_key_file") {
    values.update_public_key_file = parse_string(raw, path, line_no);
    return true;
  }
  if (key == "verifier_python") {
    values.update_verifier_python = parse_string(raw, path, line_no);
    return true;
  }
  if (key == "verifier_script") {
    values.update_verifier_script = parse_string(raw, path, line_no);
    return true;
  }
  return false;
}

// 开关与兼容字段组。
bool assign_update_behavior(ConfigValues& values, const std::string& key, const std::string& raw,
                            const std::filesystem::path& path, int line_no) {
  if (key == "auto_check") {
    values.update_auto_check = parse_bool(raw, path, line_no);
    return true;
  }
  if (key == "prefetch") {
    values.update_prefetch = parse_bool(raw, path, line_no);
    return true;
  }
  if (key == "engine") {
    // 1.0.34 允许用 engine="legacy" 切回旧替换路径；1.0.35 起固定 relayup。
    // 兼容旧配置：该键不再生效，但必须忽略而不是报未知配置项，避免升级后无法启动。
    (void)raw;
    values.warnings.push_back(
        "配置项 update.engine 已废弃并被忽略（1.0.35 起更新固定走 relayup）；"
        "请从 " + path.string() + " 第 " + std::to_string(line_no) + " 行删除该配置");
    return true;
  }
  return false;
}

void assign(ConfigValues& values, const std::string& section, const std::string& key,
            const std::string& raw, const std::filesystem::path& path, int line_no,
            std::set<std::string>& seen) {
  const std::string qualified = section + "." + key;
  if (!seen.insert(qualified).second) {
    fail(path, line_no, "重复的配置项：" + qualified);
  }

  if (section == "server") {
    if (assign_server(values, key, raw, path, line_no)) return;
  } else if (section == "storage") {
    if (assign_storage(values, key, raw, path, line_no)) return;
  } else if (section == "log") {
    if (assign_log(values, key, raw, path, line_no)) return;
  } else if (section == "sales") {
    if (assign_sales(values, key, raw, path, line_no)) return;
  } else if (section == "update") {
    if (assign_update_source(values, key, raw, path, line_no) ||
        assign_update_verifier(values, key, raw, path, line_no) ||
        assign_update_behavior(values, key, raw, path, line_no)) {
      return;
    }
  }
  fail(path, line_no, "未知配置项：" + qualified);
}

}  // namespace

ConfigValues load_config_file(const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input) {
    throw AppError("NOT_FOUND", "无法读取配置文件：" + path.string());
  }

  ConfigValues values;
  std::set<std::string> seen;
  std::string section;
  std::string line;
  int line_no = 0;
  while (std::getline(input, line)) {
    ++line_no;
    const std::string content = trim(strip_comment(line));
    if (content.empty()) {
      continue;
    }
    if (content.front() == '[') {
      if (content.back() != ']') {
        fail(path, line_no, "段名缺少右方括号");
      }
      section = trim(std::string_view(content).substr(1, content.size() - 2));
      if (section != "server" && section != "storage" && section != "log" &&
          section != "sales" && section != "update") {
        fail(path, line_no, "未知配置段：[" + section + "]");
      }
      continue;
    }
    const std::size_t equal = content.find('=');
    if (equal == std::string::npos) {
      fail(path, line_no, "配置行缺少 =");
    }
    if (section.empty()) {
      fail(path, line_no, "配置项必须写在 [server]、[storage]、[log]、[sales]、[update] 段内");
    }
    assign(values, section, trim(content.substr(0, equal)), trim(content.substr(equal + 1)), path,
           line_no, seen);
  }
  return values;
}

}  // namespace xiaotu
