#include "update_test_support.h"

namespace xiaotu::test_update {

void stage_v2_evaluate(V2Context& context) {
    auto& error = context.error;
    auto& mac_manifest = context.mac_manifest;
    auto& win_manifest = context.win_manifest;
      xiaotu::UpdateManifest first_manifest;
      check(xiaotu::parse_manifest(v2_base_manifest(), first_manifest, error) &&
                first_manifest.platform == "macos",
            "不带平台的 v2 解析校验全部平台并取第一个");

      xiaotu::UpdateManifest unknown_manifest;
      check(!xiaotu::parse_manifest(v2_base_manifest(), "linux", unknown_manifest, error) &&
                error.code == "MANIFEST_PLATFORM_MISSING",
            "v2 请求不存在的平台应拒绝");

      // v2 不再携带 schema/api 区间：旧 schema 客户端也不再被拦截。
      auto v2_query = query();
      v2_query.version = "1.4.1";
      v2_query.build = 2026100101;
      v2_query.schema_version = 3;
      check(xiaotu::evaluate_manifest(mac_manifest, v2_query, 0).code == "UPDATE_AVAILABLE",
            "v2 版本更高应下发更新（忽略 schema/api 区间）");

      auto v2_same = v2_query;
      v2_same.version = "1.4.2";
      check(xiaotu::evaluate_manifest(mac_manifest, v2_same, 0).code == "NO_UPDATE",
            "v2 macOS 版本相同时无更新（build 固定 0）");

      auto v2_win_query = v2_query;
      v2_win_query.platform = "windows";
      v2_win_query.version = "1.4.3";
      v2_win_query.build = 2026111800;
      check(xiaotu::evaluate_manifest(win_manifest, v2_win_query, 0).code == "UPDATE_AVAILABLE",
            "v2 Windows 同版本更高构建号应下发");
      v2_win_query.build = 2026111801;
      check(xiaotu::evaluate_manifest(win_manifest, v2_win_query, 0).code == "NO_UPDATE",
            "v2 Windows 同版本同构建号无更新");

      auto v2_newer_local = v2_query;
      v2_newer_local.version = "1.5.0";
      check(xiaotu::evaluate_manifest(mac_manifest, v2_newer_local, 0).code == "NO_UPDATE",
            "v2 本地版本更高时无更新");

      auto v2_missing_dmg = v2_base_manifest();
      v2_missing_dmg["platforms"]["macos"]["artifacts"].erase("dmg");
      check(!xiaotu::parse_manifest(v2_missing_dmg, "macos", mac_manifest, error) &&
                error.code == "MANIFEST_ARTIFACT_MISSING",
            "v2 macOS 缺少 dmg 应拒绝");
}

void stage_v2_zero(V2Context& context) {
    auto& error = context.error;
    auto& mac_manifest = context.mac_manifest;
    auto& win_manifest = context.win_manifest;
      // rollout 0 是停量档（只放行白名单），1–100 是正常比例；越界仍拒绝。
      auto v2_zero_rollout = v2_base_manifest();
      v2_zero_rollout["platforms"]["windows"]["rollout_percent"] = 0;
      check(xiaotu::parse_manifest(v2_zero_rollout, "windows", win_manifest, error) &&
                win_manifest.rollout_percent == 0,
            "v2 rollout 0 应允许（停量档）");
      auto v2_bad_rollout = v2_base_manifest();
      v2_bad_rollout["platforms"]["windows"]["rollout_percent"] = -1;
      check(!xiaotu::parse_manifest(v2_bad_rollout, "windows", win_manifest, error) &&
                error.code == "MANIFEST_ROLLOUT_INVALID",
            "v2 rollout 越界应拒绝");
}

void stage_v2_whitelist(V2Context& context) {
    auto& error = context.error;
    auto& mac_manifest = context.mac_manifest;
    auto& win_manifest = context.win_manifest;
      // 白名单：命中即放行，不受分桶限制；未命中仍按原比例分桶。
      auto v2_whitelist_body = v2_base_manifest();
      v2_whitelist_body["platforms"]["windows"]["rollout_percent"] = 0;
      v2_whitelist_body["platforms"]["windows"]["rollout_whitelist"] =
          nlohmann::json::array({"F631A7E4-F568-4A15-A40C-82309F229C28",
                                 "46BF5ECF-30BA-42D1-8799-84FBE5704317"});
      xiaotu::UpdateManifest v2_whitelist;
      check(xiaotu::parse_manifest(v2_whitelist_body, "windows", v2_whitelist, error) &&
                v2_whitelist.rollout_whitelist.size() == 2,
            "v2 白名单解析");

      auto& wl_query = context.wl_query;
      wl_query.platform = "windows";
      wl_query.version = "1.4.2";
      wl_query.build = 2026111800;
      wl_query.install_id = "f631a7e4-f568-4a15-a40c-82309f229c28";  // 小写，清单内大写
      auto wl_decision = xiaotu::evaluate_manifest(v2_whitelist, wl_query, 0);
      check(wl_decision.update_available && wl_decision.rollout_reason == "WHITELIST",
            "白名单命中即使 rollout=0 也放行（大小写不敏感）");
      check(wl_decision.rollout_percent == 0 && wl_decision.rollout_bucket >= 0,
            "命中结果带比例与桶号，便于事后核对");

      auto outside = wl_query;
      outside.install_id = "11111111-2222-3333-4444-555555555555";
      auto outside_decision = xiaotu::evaluate_manifest(v2_whitelist, outside, 0);
      check(!outside_decision.update_available && outside_decision.code == "NOT_IN_ROLLOUT" &&
                outside_decision.rollout_reason == "ROLLOUT_ZERO_BLOCKED",
            "rollout=0 时白名单外不下发，原因记为 ROLLOUT_ZERO_BLOCKED");

      auto zero_mandatory_body = v2_whitelist_body;
      zero_mandatory_body["platforms"]["windows"]["mandatory"] = true;
      zero_mandatory_body["platforms"]["windows"]["mandatory_reason"] = "SECURITY";
      xiaotu::UpdateManifest zero_mandatory;
      check(xiaotu::parse_manifest(zero_mandatory_body, "windows", zero_mandatory, error),
            "白名单+强制清单解析");
      check(!xiaotu::evaluate_manifest(zero_mandatory, outside, 0).update_available,
            "rollout=0 是止血档：白名单外强制更新也不下发");
      check(xiaotu::evaluate_manifest(zero_mandatory, wl_query, 0).update_available,
            "rollout=0 时白名单仍可收到强制更新");
}

void stage_v2_rollout_modes(V2Context& context) {
    auto& error = context.error;
    auto& win_manifest = context.win_manifest;
    auto& wl_query = context.wl_query;
      // 非 0 比例：白名单外继续按原分桶规则；命中原因区分 WHITELIST / RANDOM / MANDATORY。
      auto v2_pct_body = v2_base_manifest();
      v2_pct_body["platforms"]["windows"]["rollout_percent"] = 100;
      v2_pct_body["platforms"]["windows"]["rollout_whitelist"] =
          nlohmann::json::array({"46BF5ECF-30BA-42D1-8799-84FBE5704317"});
      xiaotu::UpdateManifest v2_pct;
      check(xiaotu::parse_manifest(v2_pct_body, "windows", v2_pct, error), "白名单+100% 清单解析");
      check(xiaotu::evaluate_manifest(v2_pct, wl_query, 0).rollout_reason == "RANDOM",
            "白名单外 100% 命中记为 RANDOM");

      auto mandatory_pct_body = v2_base_manifest();
      mandatory_pct_body["platforms"]["windows"]["rollout_percent"] = 100;
      mandatory_pct_body["platforms"]["windows"]["mandatory"] = true;
      mandatory_pct_body["platforms"]["windows"]["mandatory_reason"] = "SECURITY";
      xiaotu::UpdateManifest mandatory_pct;
      check(xiaotu::parse_manifest(mandatory_pct_body, "windows", mandatory_pct, error),
            "强制 100% 清单解析");
      check(xiaotu::evaluate_manifest(mandatory_pct, wl_query, 0).rollout_reason == "MANDATORY",
            "强制更新命中记为 MANDATORY");

      // v1 清单同样支持顶层 rollout_whitelist，且缺失时行为不变。
      auto v1_wl_body = base_manifest();
      v1_wl_body["rollout_percent"] = 0;
      v1_wl_body["rollout_whitelist"] =
          nlohmann::json::array({"11111111-2222-3333-4444-555555555555"});
      xiaotu::UpdateManifest v1_wl;
      check(xiaotu::parse_manifest(v1_wl_body, v1_wl, error) && v1_wl.rollout_whitelist.size() == 1,
            "v1 白名单解析");
      check(xiaotu::evaluate_manifest(v1_wl, query(), 0).update_available,
            "v1 白名单命中放行");
      auto v1_outside = query();
      v1_outside.install_id = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
      check(xiaotu::evaluate_manifest(v1_wl, v1_outside, 0).code == "NOT_IN_ROLLOUT",
            "v1 rollout=0 时白名单外不下发");

      auto bad_whitelist = v2_base_manifest();
      bad_whitelist["platforms"]["windows"]["rollout_whitelist"] = "not-an-array";
      check(!xiaotu::parse_manifest(bad_whitelist, "windows", win_manifest, error) &&
                error.code == "MANIFEST_ROLLOUT_WHITELIST_INVALID",
            "白名单非数组应拒绝");
      bad_whitelist["platforms"]["windows"]["rollout_whitelist"] = nlohmann::json::array({1});
      check(!xiaotu::parse_manifest(bad_whitelist, "windows", win_manifest, error) &&
                error.code == "MANIFEST_ROLLOUT_WHITELIST_INVALID",
            "白名单含非字符串应拒绝");
      bad_whitelist["platforms"]["windows"]["rollout_whitelist"] = nlohmann::json::array({""});
      check(!xiaotu::parse_manifest(bad_whitelist, "windows", win_manifest, error) &&
                error.code == "MANIFEST_ROLLOUT_WHITELIST_INVALID",
            "白名单含空 install_id 应拒绝");
}

}  // namespace xiaotu::test_update
