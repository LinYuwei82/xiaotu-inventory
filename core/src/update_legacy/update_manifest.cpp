#include "update_internal.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace xiaotu {
namespace update_legacy {
namespace {

bool validate_ranges(const UpdateManifest& parsed, bool v2, ManifestError& error) {
  if (v2) {
    return true;
  }
  if (parsed.schema_min <= 0 || parsed.schema_max < parsed.schema_min) {
    set_error(error, "MANIFEST_SCHEMA_RANGE_INVALID", "schema 范围非法");
    return false;
  }
  if (parsed.api_min <= 0 || parsed.api_max < parsed.api_min) {
    set_error(error, "MANIFEST_API_RANGE_INVALID", "API 范围非法");
    return false;
  }
  return true;
}

bool validate_mandatory(UpdateManifest& parsed, ManifestError& error) {
  if (!parsed.mandatory) {
    parsed.mandatory_reason.clear();
    parsed.mandatory_deadline.clear();
    return true;
  }
  const bool known =
      parsed.mandatory_reason == "SECURITY" || parsed.mandatory_reason == "PROTOCOL" ||
      parsed.mandatory_reason == "REGULATORY" || parsed.mandatory_reason == "MIN_SUPPORTED";
  if (!known) {
    set_error(error, "MANIFEST_MANDATORY_REASON_INVALID", "mandatory_reason 必须是四类之一");
    return false;
  }
  return true;
}

} // namespace

bool validate_identity_and_version(const UpdateManifest& parsed, bool v2, ManifestError& error) {
  if (parsed.key_id.empty()) {
    set_error(error, "MANIFEST_KEY_ID_EMPTY", "key_id 不能为空");
    return false;
  }
  if (!v2 && parsed.platform != "macos" && parsed.platform != "windows") {
    set_error(error, "MANIFEST_PLATFORM_INVALID", "platform 只能是 macos 或 windows");
    return false;
  }
  if (parsed.channel != "stable" && parsed.channel != "beta") {
    set_error(error, "MANIFEST_CHANNEL_INVALID", "channel 只能是 stable 或 beta");
    return false;
  }
  ProductVersion version;
  if (!parse_product_version(parsed.version, version)) {
    set_error(error, "MANIFEST_VERSION_INVALID", "version 不符合 MAJOR.MINOR.PATCH");
    return false;
  }
  if (v2 ? parsed.build < 0 : parsed.build <= 0) {
    set_error(error, "MANIFEST_BUILD_INVALID", "build 非法");
    return false;
  }
  return true;
}

bool validate_download_and_time(const UpdateManifest& parsed, ManifestError& error) {
  if (!starts_with(parsed.url, "https://")) {
    set_error(error, "MANIFEST_URL_INSECURE", "url 必须是 https");
    return false;
  }
  if (!is_hex_sha256(parsed.sha256)) {
    set_error(error, "MANIFEST_SHA256_INVALID", "sha256 必须是 64 位十六进制");
    return false;
  }
  if (parsed.size <= 0) {
    set_error(error, "MANIFEST_SIZE_INVALID", "size 必须为正数");
    return false;
  }
  if (!parse_iso8601_utc(parsed.published_at).has_value()) {
    set_error(error, "MANIFEST_TIME_INVALID", "published_at 必须是 UTC ISO 8601");
    return false;
  }
  if (!parsed.mandatory_deadline.empty() &&
      !parse_iso8601_utc(parsed.mandatory_deadline).has_value()) {
    set_error(error, "MANIFEST_TIME_INVALID", "mandatory_deadline 格式错误");
    return false;
  }
  return true;
}

// v1 / v2 共用校验。v2 没有 schema/api 区间，构建号允许 0，但不得为负。
bool validate_manifest_fields(UpdateManifest& parsed, bool v2, ManifestError& error) {
  if (!validate_identity_and_version(parsed, v2, error) ||
      !validate_download_and_time(parsed, error) || !validate_ranges(parsed, v2, error)) {
    return false;
  }
  // 0 是停量档：关闭随机灰度，只放行白名单；1–100 为正常比例。
  if (parsed.rollout_percent < 0 || parsed.rollout_percent > 100) {
    set_error(error, "MANIFEST_ROLLOUT_INVALID", "rollout_percent 必须在 0–100");
    return false;
  }
  if (!validate_mandatory(parsed, error)) {
    return false;
  }
  if (parsed.signature.empty()) {
    set_error(error, "MANIFEST_SIGNATURE_MISSING", "signature 不能为空");
    return false;
  }
  return true;
}

} // namespace update_legacy

using update_legacy::read_bool;
using update_legacy::read_int;
using update_legacy::read_string;
using update_legacy::read_string_array;
using update_legacy::set_error;
using update_legacy::validate_manifest_fields;

bool parse_upgrade_path(const nlohmann::json& path, std::vector<UpgradeStep>& out,
                        ManifestError& error) {
  if (!path.is_array()) {
    set_error(error, "MANIFEST_UPGRADE_PATH_INVALID", "upgrade_path 必须是数组");
    return false;
  }
  for (const auto& item : path) {
    if (!item.is_object()) {
      set_error(error, "MANIFEST_UPGRADE_PATH_INVALID", "upgrade_path 元素必须是对象");
      return false;
    }
    UpgradeStep step;
    std::int64_t step_schema = 0;
    std::int64_t step_build = 0;
    if (!read_int(item, "schema", step_schema, true, error) ||
        !read_string(item, "version", step.version, true, error) ||
        !read_int(item, "build", step_build, true, error)) {
      return false;
    }
    ProductVersion step_version;
    if (step_schema <= 0 || step_build <= 0 || !parse_product_version(step.version, step_version)) {
      set_error(error, "MANIFEST_UPGRADE_PATH_INVALID", "upgrade_path 字段值非法");
      return false;
    }
    step.schema = static_cast<int>(step_schema);
    step.build = step_build;
    out.push_back(std::move(step));
  }
  std::sort(out.begin(), out.end(),
            [](const UpgradeStep& a, const UpgradeStep& b) { return a.schema < b.schema; });
  return true;
}

std::optional<UpgradeStep> select_intermediate_step(const std::vector<UpgradeStep>& path,
                                                    int local_schema) {
  const UpgradeStep* chosen = nullptr;
  for (const auto& step : path) {
    if (step.schema > local_schema && (chosen == nullptr || step.schema < chosen->schema)) {
      chosen = &step;
    }
  }
  if (chosen == nullptr) {
    return std::nullopt;
  }
  return *chosen;
}

namespace {

bool parse_v1_identity_and_files(const nlohmann::json& body, UpdateManifest& parsed,
                                 ManifestError& error) {
  return read_string(body, "key_id", parsed.key_id, true, error) &&
         read_string(body, "platform", parsed.platform, true, error) &&
         read_string(body, "channel", parsed.channel, true, error) &&
         read_string(body, "version", parsed.version, true, error) &&
         read_int(body, "build", parsed.build, true, error) &&
         read_string(body, "url", parsed.url, true, error) &&
         read_string(body, "sha256", parsed.sha256, true, error) &&
         read_int(body, "size", parsed.size, true, error) &&
         read_string(body, "published_at", parsed.published_at, true, error) &&
         read_bool(body, "mandatory", parsed.mandatory, error);
}

bool parse_v1_optional_fields(const nlohmann::json& body, UpdateManifest& parsed,
                              ManifestError& error) {
  read_string(body, "min_os", parsed.min_os, false, error);
  read_string(body, "release_notes_url", parsed.release_notes_url, false, error);
  read_string(body, "mandatory_reason", parsed.mandatory_reason, false, error);
  read_string(body, "mandatory_deadline", parsed.mandatory_deadline, false, error);
  read_string(body, "signature", parsed.signature, true, error);
  if (error.code.empty() &&
      !read_string_array(body, "rollout_whitelist", parsed.rollout_whitelist, error)) {
    return false;
  }
  return error.code.empty();
}

bool parse_v1_ranges(const nlohmann::json& body, UpdateManifest& parsed, ManifestError& error) {
  std::int64_t schema_min = 0;
  std::int64_t schema_max = 0;
  std::int64_t api_min = 0;
  std::int64_t api_max = 0;
  std::int64_t rollout = 100;
  if (!read_int(body, "schema_min", schema_min, true, error) ||
      !read_int(body, "schema_max", schema_max, true, error) ||
      !read_int(body, "api_min", api_min, true, error) ||
      !read_int(body, "api_max", api_max, true, error) ||
      !read_int(body, "rollout_percent", rollout, false, error)) {
    return false;
  }
  parsed.schema_min = static_cast<int>(schema_min);
  parsed.schema_max = static_cast<int>(schema_max);
  parsed.api_min = static_cast<int>(api_min);
  parsed.api_max = static_cast<int>(api_max);
  parsed.rollout_percent = static_cast<int>(rollout);

  if (const auto it = body.find("upgrade_path"); it != body.end() && !it->is_null()) {
    if (!parse_upgrade_path(*it, parsed.upgrade_path, error)) {
      return false;
    }
  }
  return true;
}

} // namespace

namespace update_legacy {

bool parse_manifest_v1(const nlohmann::json& body, UpdateManifest& out, ManifestError& error) {
  UpdateManifest parsed;
  parsed.manifest_version = 1;
  if (!parse_v1_identity_and_files(body, parsed, error) ||
      !parse_v1_optional_fields(body, parsed, error) || !parse_v1_ranges(body, parsed, error) ||
      !validate_manifest_fields(parsed, false, error)) {
    return false;
  }
  out = std::move(parsed);
  return true;
}

} // namespace update_legacy
} // namespace xiaotu

namespace xiaotu {

bool parse_manifest(const nlohmann::json& body, UpdateManifest& out, ManifestError& error) {
  return parse_manifest(body, std::string_view{}, out, error);
}

bool parse_manifest(const nlohmann::json& body, std::string_view platform, UpdateManifest& out,
                    ManifestError& error, const ArtifactPrefs& prefs) {
  error = {};
  if (!body.is_object()) {
    update_legacy::set_error(error, "MANIFEST_NOT_OBJECT", "清单必须是 JSON 对象");
    return false;
  }

  std::int64_t number = 0;
  if (!update_legacy::read_int(body, "manifest_version", number, true, error)) {
    return false;
  }
  const int manifest_version = static_cast<int>(number);
  if (manifest_version == 2) {
    return update_legacy::parse_manifest_v2(body, platform, out, error, prefs);
  }
  if (manifest_version != 1) {
    update_legacy::set_error(error, "MANIFEST_VERSION_UNSUPPORTED", "不支持的清单版本");
    return false;
  }
  return update_legacy::parse_manifest_v1(body, out, error);
}

} // namespace xiaotu
