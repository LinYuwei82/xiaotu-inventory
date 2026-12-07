#include "update_internal.h"

#include <cctype>

namespace xiaotu::update_legacy {

bool is_hex_sha256(std::string_view text) {
  if (text.size() != 64) {
    return false;
  }
  for (const char ch : text) {
    if (!std::isxdigit(static_cast<unsigned char>(ch))) {
      return false;
    }
  }
  return true;
}

bool starts_with(std::string_view text, std::string_view prefix) {
  return text.substr(0, prefix.size()) == prefix;
}

void set_error(ManifestError& error, std::string code, std::string message) {
  error.code = std::move(code);
  error.message = std::move(message);
}

bool read_string(const nlohmann::json& body, const char* key, std::string& out, bool required,
                 ManifestError& error) {
  const auto it = body.find(key);
  if (it == body.end() || it->is_null()) {
    if (required) {
      set_error(error, "MANIFEST_FIELD_MISSING", std::string("缺少字段：") + key);
      return false;
    }
    return true;
  }
  if (!it->is_string()) {
    set_error(error, "MANIFEST_FIELD_TYPE", std::string("字段类型错误：") + key);
    return false;
  }
  out = it->get<std::string>();
  return true;
}

bool read_int(const nlohmann::json& body, const char* key, std::int64_t& out, bool required,
              ManifestError& error) {
  const auto it = body.find(key);
  if (it == body.end() || it->is_null()) {
    if (required) {
      set_error(error, "MANIFEST_FIELD_MISSING", std::string("缺少字段：") + key);
      return false;
    }
    return true;
  }
  if (!it->is_number_integer()) {
    set_error(error, "MANIFEST_FIELD_TYPE", std::string("字段类型错误：") + key);
    return false;
  }
  out = it->get<std::int64_t>();
  return true;
}

bool read_bool(const nlohmann::json& body, const char* key, bool& out, ManifestError& error) {
  const auto it = body.find(key);
  if (it == body.end() || it->is_null()) {
    return true;
  }
  if (!it->is_boolean()) {
    set_error(error, "MANIFEST_FIELD_TYPE", std::string("字段类型错误：") + key);
    return false;
  }
  out = it->get<bool>();
  return true;
}

bool read_string_array(const nlohmann::json& body, const char* key, std::vector<std::string>& out,
                       ManifestError& error) {
  const auto it = body.find(key);
  if (it == body.end() || it->is_null()) {
    return true;
  }
  if (!it->is_array()) {
    set_error(error, "MANIFEST_ROLLOUT_WHITELIST_INVALID",
              std::string("字段类型错误：") + key + " 必须是字符串数组");
    return false;
  }
  std::vector<std::string> parsed;
  parsed.reserve(it->size());
  for (const auto& item : *it) {
    if (!item.is_string()) {
      set_error(error, "MANIFEST_ROLLOUT_WHITELIST_INVALID", std::string(key) + " 只能包含字符串");
      return false;
    }
    std::string id = item.get<std::string>();
    if (id.empty()) {
      set_error(error, "MANIFEST_ROLLOUT_WHITELIST_INVALID",
                std::string(key) + " 不能包含空 install_id");
      return false;
    }
    parsed.push_back(std::move(id));
  }
  out = std::move(parsed);
  return true;
}

} // namespace xiaotu::update_legacy
