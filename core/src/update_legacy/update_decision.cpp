#include "update_internal.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace xiaotu {
namespace {

bool platform_and_channel_match(const UpdateManifest& manifest, const UpdateQuery& query,
                                UpdateDecision& decision) {
  if (manifest.platform != query.platform) {
    decision.code = "PLATFORM_MISMATCH";
    return false;
  }
  if (manifest.channel != query.channel) {
    decision.code = "CHANNEL_MISMATCH";
    return false;
  }
  return true;
}

bool os_supported(const UpdateManifest& manifest, const UpdateQuery& query,
                  UpdateDecision& decision) {
  if (!manifest.min_os.empty() && !query.ignore_min_os &&
      compare_dotted_version(query.os_version, manifest.min_os) < 0) {
    decision.code = "OS_UNSUPPORTED";
    return false;
  }
  return true;
}

bool v1_compatible_and_newer(const UpdateManifest& manifest, const UpdateQuery& query,
                             UpdateDecision& decision) {
  if (query.schema_version < manifest.schema_min) {
    // 旧库无法直接迁移到最新版：优先给出 upgrade_path 中的中间版本。
    if (const auto chosen = select_intermediate_step(manifest.upgrade_path, query.schema_version)) {
      decision.code = "INTERMEDIATE_REQUIRED";
      decision.intermediate_required = true;
      decision.intermediate = *chosen;
      return false;
    }
    decision.code = "INCOMPATIBLE_SCHEMA";
    return false;
  }
  if (query.schema_version > manifest.schema_max) {
    decision.code = "INCOMPATIBLE_SCHEMA";
    return false;
  }
  if (query.api_version > 0 &&
      (query.api_version < manifest.api_min || query.api_version > manifest.api_max)) {
    decision.code = "INCOMPATIBLE_API";
    return false;
  }
  if (manifest.build <= query.build) {
    decision.code = "NO_UPDATE";
    return false;
  }
  return true;
}

bool v2_newer(const UpdateManifest& manifest, const UpdateQuery& query, UpdateDecision& decision) {
  // v2 的兼容性由客户端与服务端握手把关；先比 version，同版本再比 build。
  ProductVersion remote{};
  ProductVersion local{};
  if (!parse_product_version(manifest.version, remote) ||
      !parse_product_version(query.version, local)) {
    decision.code = "VERSION_INVALID";
    return false;
  }
  const int order = compare_product_version(remote, local);
  if (order < 0) {
    decision.code = "NO_UPDATE";
    return false;
  }
  if (order == 0 && manifest.build <= query.build) {
    decision.code = "NO_UPDATE";
    return false;
  }
  return true;
}

bool passes_compatibility_and_version(const UpdateManifest& manifest, const UpdateQuery& query,
                                      UpdateDecision& decision) {
  if (!platform_and_channel_match(manifest, query, decision) ||
      !os_supported(manifest, query, decision)) {
    return false;
  }
  return manifest.manifest_version < 2 ? v1_compatible_and_newer(manifest, query, decision)
                                       : v2_newer(manifest, query, decision);
}

std::string rollout_reason(bool whitelisted, bool mandatory) {
  return whitelisted ? "WHITELIST" : (mandatory ? "MANDATORY" : "RANDOM");
}

bool passes_rollout(const UpdateManifest& manifest, bool whitelisted, UpdateDecision& decision) {
  if (whitelisted) {
    return true;
  }
  // 0 档是停量硬闸，强制更新也不能绕过；1–100 保持强制更新绕过随机灰度。
  if (manifest.rollout_percent <= 0) {
    decision.code = "NOT_IN_ROLLOUT";
    decision.rollout_reason = "ROLLOUT_ZERO_BLOCKED";
    return false;
  }
  if (!manifest.mandatory && !rollout_allows(manifest.rollout_percent, decision.rollout_bucket)) {
    decision.code = "NOT_IN_ROLLOUT";
    decision.rollout_reason = "RANDOM_MISS";
    return false;
  }
  return true;
}

bool skipped(const UpdateManifest& manifest, const UpdateQuery& query, std::int64_t now_epoch,
             bool whitelisted, UpdateDecision& decision) {
  if (manifest.mandatory || query.skipped_version.empty() ||
      query.skipped_version != manifest.version || now_epoch >= query.skip_until_epoch) {
    return false;
  }
  decision.code = "SKIPPED";
  decision.rollout_reason = rollout_reason(whitelisted, manifest.mandatory);
  return true;
}

} // namespace

UpdateDecision evaluate_manifest(const UpdateManifest& manifest, const UpdateQuery& query,
                                 std::int64_t now_epoch) {
  UpdateDecision decision;
  // 未走到灰度判定时也回填当前档位，便于 API/日志观察。
  decision.rollout_percent = manifest.rollout_percent;
  if (!passes_compatibility_and_version(manifest, query, decision)) {
    return decision;
  }

  decision.rollout_bucket = rollout_bucket(query.install_id, manifest.build);
  const bool whitelisted =
      update_legacy::install_id_whitelisted(manifest.rollout_whitelist, query.install_id);
  if (!passes_rollout(manifest, whitelisted, decision) ||
      skipped(manifest, query, now_epoch, whitelisted, decision)) {
    return decision;
  }

  decision.update_available = true;
  decision.mandatory = manifest.mandatory;
  decision.reason = manifest.mandatory_reason;
  decision.rollout_reason = rollout_reason(whitelisted, manifest.mandatory);
  decision.code = manifest.mandatory ? "UPDATE_REQUIRED" : "UPDATE_AVAILABLE";
  return decision;
}

bool valid_skip_days(int days) {
  return days >= 1 && days <= 30;
}

std::int64_t check_retry_delay(int failures) {
  if (failures <= 1) {
    return 60;
  }
  if (failures == 2) {
    return 600;
  }
  return 3600;
}

ResumeDecision decide_resume(bool paused) {
  return paused ? ResumeDecision::kResumed : ResumeDecision::kNotPaused;
}

} // namespace xiaotu
