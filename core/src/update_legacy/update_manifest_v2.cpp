#include "update_internal.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace xiaotu::update_legacy {
namespace {

struct ArtifactAvailability {
  bool setup = false;
  bool portable = false;
  bool shell = false;
  bool shell_tree = false;
};

bool read_platform_fields(const nlohmann::json& section, UpdateManifest& parsed,
                          ManifestError& error) {
  std::int64_t build = 0;
  std::int64_t rollout = 100;
  if (!read_string(section, "version", parsed.version, true, error) ||
      !read_int(section, "build", build, true, error) ||
      !read_string(section, "min_os", parsed.min_os, false, error) ||
      !read_string(section, "notes_url", parsed.release_notes_url, false, error) ||
      !read_int(section, "rollout_percent", rollout, false, error) ||
      !read_string_array(section, "rollout_whitelist", parsed.rollout_whitelist, error) ||
      !read_bool(section, "mandatory", parsed.mandatory, error) ||
      !read_string(section, "mandatory_reason", parsed.mandatory_reason, false, error) ||
      !read_string(section, "mandatory_deadline", parsed.mandatory_deadline, false, error)) {
    return false;
  }
  parsed.build = build;
  parsed.rollout_percent = static_cast<int>(rollout);
  return true;
}

ArtifactAvailability artifact_availability(const nlohmann::json& artifacts) {
  ArtifactAvailability available;
  for (const auto& [name, value] : artifacts.items()) {
    if (!value.is_object()) {
      continue;
    }
    if (name == "setup") {
      available.setup = true;
    } else if (name == "portable") {
      available.portable = true;
    } else if (name == "shell") {
      available.shell = true;
    } else if (name == "shell-tree") {
      available.shell_tree = true;
    }
  }
  return available;
}

const char* preferred_windows_role(const ArtifactAvailability& available,
                                   const ArtifactPrefs& prefs) {
  if (prefs.shell_tree && available.shell_tree) {
    return "shell-tree";
  }
  if (prefs.shell && available.shell) {
    return "shell";
  }
  if (prefs.portable && available.portable) {
    return "portable";
  }
  return nullptr;
}

const char* fallback_windows_role(const ArtifactAvailability& available) {
  if (available.setup) {
    return "setup";
  }
  if (available.portable) {
    return "portable";
  }
  if (available.shell) {
    return "shell";
  }
  if (available.shell_tree) {
    return "shell-tree";
  }
  return "setup"; // 触发 ARTIFACT_MISSING，错误信息带角色名。
}

const char* select_windows_role(const ArtifactAvailability& available, const ArtifactPrefs& prefs) {
  if (const char* preferred = preferred_windows_role(available, prefs)) {
    return preferred;
  }
  return fallback_windows_role(available);
}

bool read_artifact(const nlohmann::json& artifacts, const char* role, UpdateManifest& parsed,
                   ManifestError& error) {
  const auto entry = artifacts.find(role);
  if (entry == artifacts.end() || !entry->is_object()) {
    set_error(error, "MANIFEST_ARTIFACT_MISSING",
              "platforms." + parsed.platform + ".artifacts 缺少 " + role);
    return false;
  }
  if (!read_string(*entry, "url", parsed.url, true, error) ||
      !read_string(*entry, "sha256", parsed.sha256, true, error) ||
      !read_int(*entry, "size", parsed.size, true, error)) {
    error.message = std::string("artifacts.") + role + "：" + error.message;
    return false;
  }
  parsed.artifact_role = role;
  return true;
}

bool parse_v2_section(const nlohmann::json& section, const std::string& platform,
                      UpdateManifest& parsed, ManifestError& error, const ArtifactPrefs& prefs) {
  if (!section.is_object()) {
    set_error(error, "MANIFEST_PLATFORM_INVALID", "platforms." + platform + " 必须是对象");
    return false;
  }
  parsed.platform = platform;
  if (!read_platform_fields(section, parsed, error)) {
    return false;
  }

  const auto artifacts = section.find("artifacts");
  if (artifacts == section.end() || !artifacts->is_object()) {
    set_error(error, "MANIFEST_ARTIFACT_MISSING", "platforms." + platform + " 缺少 artifacts");
    return false;
  }
  const char* role =
      platform == "macos" ? "dmg" : select_windows_role(artifact_availability(*artifacts), prefs);
  return read_artifact(*artifacts, role, parsed, error);
}

std::vector<std::string> platform_candidates(const nlohmann::json& platforms,
                                             std::string_view requested_platform) {
  std::vector<std::string> candidates;
  if (!requested_platform.empty()) {
    candidates.emplace_back(requested_platform);
    return candidates;
  }
  for (const char* name : {"macos", "windows"}) {
    if (platforms.find(name) != platforms.end()) {
      candidates.emplace_back(name);
    }
  }
  return candidates;
}

bool read_v2_base(const nlohmann::json& body, UpdateManifest& base, ManifestError& error) {
  std::string product;
  return read_string(body, "product", product, true, error) &&
         read_string(body, "channel", base.channel, true, error) &&
         read_string(body, "key_id", base.key_id, true, error) &&
         read_string(body, "updated_at", base.published_at, true, error) &&
         read_string(body, "signature", base.signature, true, error);
}

} // namespace

bool parse_manifest_v2(const nlohmann::json& body, std::string_view requested_platform,
                       UpdateManifest& out, ManifestError& error, const ArtifactPrefs& prefs) {
  UpdateManifest base;
  base.manifest_version = 2;
  if (!read_v2_base(body, base, error)) {
    return false;
  }
  const auto platforms = body.find("platforms");
  if (platforms == body.end() || !platforms->is_object()) {
    set_error(error, "MANIFEST_PLATFORM_MISSING", "清单缺少 platforms 对象");
    return false;
  }

  const auto candidates = platform_candidates(*platforms, requested_platform);
  if (candidates.empty()) {
    set_error(error, "MANIFEST_PLATFORM_MISSING", "platforms 中没有 macos / windows");
    return false;
  }

  UpdateManifest chosen;
  bool have = false;
  for (const auto& name : candidates) {
    const auto section = platforms->find(name);
    if (section == platforms->end()) {
      set_error(error, "MANIFEST_PLATFORM_MISSING", "清单缺少 platforms." + name);
      return false;
    }
    UpdateManifest part = base;
    if (!parse_v2_section(*section, name, part, error, prefs) ||
        !validate_manifest_fields(part, true, error)) {
      return false;
    }
    if (!have) {
      chosen = std::move(part);
      have = true;
    }
  }
  out = std::move(chosen);
  return true;
}

} // namespace xiaotu::update_legacy
