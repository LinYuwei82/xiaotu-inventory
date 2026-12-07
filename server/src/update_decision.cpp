#include "update_service_internal.h"

#include <string>

#include "xiaotu/log.h"

namespace xiaotu::update_detail {
namespace {

bool version_below_minimum(const std::string& current_text, const std::string& minimum_text) {
  ProductVersion current;
  ProductVersion minimum;
  if (!parse_product_version(current_text, current) ||
      !parse_product_version(minimum_text, minimum)) {
    return false;
  }
  return compare_product_version(current, minimum) < 0;
}

}  // namespace

void apply_min_supported_version(const UpdateSettings& settings, const UpdateQuery& query,
                                 UpdateCheckResult& result) {
  if (!result.decision.intermediate_required && !settings.min_supported_version.empty() &&
      result.manifest.rollout_percent > 0 &&
      version_below_minimum(query.version, settings.min_supported_version)) {
    result.decision.update_available = true;
    result.decision.mandatory = true;
    result.decision.reason = "MIN_SUPPORTED";
    result.decision.rollout_reason = "MANDATORY";
    result.decision.code = "UPDATE_REQUIRED";
  }
}

void log_rollout_decision(const UpdateQuery& query, const UpdateCheckResult& result) {
  const std::string install_id = query.install_id.empty() ? "-" : query.install_id;
  if (result.decision.update_available &&
      (result.manifest.rollout_percent < 100 || result.decision.rollout_reason == "WHITELIST")) {
    log_info("更新命中：install_id=" + install_id + " version=" + result.manifest.version +
             " build=" + std::to_string(result.manifest.build) +
             " bucket=" + std::to_string(result.decision.rollout_bucket) +
             " percent=" + std::to_string(result.decision.rollout_percent) +
             " reason=" + result.decision.rollout_reason);
  } else if (result.decision.code == "NOT_IN_ROLLOUT") {
    const std::string message = "更新未命中灰度：install_id=" + install_id +
                                " version=" + result.manifest.version + " build=" +
                                std::to_string(result.manifest.build) + " bucket=" +
                                std::to_string(result.decision.rollout_bucket) + " percent=" +
                                std::to_string(result.decision.rollout_percent) +
                                " reason=" + result.decision.rollout_reason;
    // 0 档是停量操作，必须能在默认日志里看到；随机桶未命中仍只记 Debug。
    if (result.decision.rollout_reason == "ROLLOUT_ZERO_BLOCKED") {
      log_info(message);
    } else {
      log_debug(message);
    }
  }
}

}  // namespace xiaotu::update_detail
