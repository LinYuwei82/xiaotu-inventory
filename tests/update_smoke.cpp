#include <iostream>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "xiaotu/update.h"
#include "xiaotu/update_state.h"

#include "xiaotu/error.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++failures;
  }
}

nlohmann::json base_manifest() {
  return nlohmann::json{
      {"manifest_version", 1},
      {"key_id", "2026-01"},
      {"platform", "macos"},
      {"channel", "stable"},
      {"version", "1.4.2"},
      {"build", 2026111301},
      {"min_os", "12.0"},
      {"url", "https://cdn.example.com/releases/macos/1.4.2/xiaotu-1.4.2.dmg"},
      {"sha256",
       "9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c9f2c"},
      {"size", 48234496},
      {"published_at", "2026-11-13T08:00:00Z"},
      {"release_notes_url", "https://example.com/releases/1.4.2"},
      {"mandatory", false},
      {"mandatory_reason", nullptr},
      {"mandatory_deadline", nullptr},
      {"schema_min", 28},
      {"schema_max", 32},
      {"api_min", 1},
      {"api_max", 2},
      {"rollout_percent", 100},
      {"signature", "c2lnbmF0dXJl"}};
}

// v2 统一清单（manifest.json）：macOS 只带 version、build 固定 0；
// Windows 带构建号，且 setup 与 portable 两个产物同时存在。
nlohmann::json v2_base_manifest() {
  const std::string mac_sha(64, '9');
  const std::string win_sha(64, '8');
  const std::string zip_sha(64, '7');
  nlohmann::json body{
      {"manifest_version", 2},
      {"product", "xiaotu"},
      {"channel", "stable"},
      {"key_id", "2026-11"},
      {"updated_at", "2026-11-18T04:48:54Z"},
      {"signature", "c2lnbmF0dXJl"}};
  body["platforms"]["macos"] = {
      {"version", "1.4.2"},
      {"build", 0},
      {"min_os", "12.0"},
      {"artifacts",
       {{"dmg",
         {{"url", "https://dl.xiaotu.online/xiaotu/xiaotu-1.4.2-macos-arm64.dmg"},
          {"size", 48234496},
          {"sha256", mac_sha}}}}}};
  body["platforms"]["windows"] = {
      {"version", "1.4.3"},
      {"build", 2026111801},
      {"min_os", "10.0"},
      {"rollout_percent", 50},
      {"artifacts",
       {{"setup",
         {{"url", "https://dl.xiaotu.online/xiaotu/xiaotu-1.4.3-win64-setup.exe"},
          {"size", 2655925},
          {"sha256", win_sha}}},
        {"portable",
         {{"url", "https://dl.xiaotu.online/xiaotu/xiaotu-1.4.3-win64-portable.zip"},
          {"size", 702247},
          {"sha256", zip_sha}}}}}};
  return body;
}

xiaotu::UpdateQuery query() {
  xiaotu::UpdateQuery value;
  value.version = "1.3.0";
  value.build = 2026100101;
  value.channel = "stable";
  value.platform = "macos";
  value.schema_version = 30;
  value.api_version = 1;
  value.os_version = "13.0";
  value.install_id = "11111111-2222-3333-4444-555555555555";
  return value;
}

}  // namespace

int main() {
  xiaotu::ProductVersion version;
  check(xiaotu::parse_product_version("1.4.2", version), "解析 1.4.2");
  check(version.major == 1 && version.minor == 4 && version.patch == 2, "版本分量正确");
  check(!xiaotu::parse_product_version("1.4", version), "两位版本应拒绝");
  check(!xiaotu::parse_product_version("1.4.2.1", version), "四位版本应拒绝");
  check(!xiaotu::parse_product_version("v1.4.2", version), "带前缀应拒绝");

  xiaotu::ProductVersion lower{1, 3, 9};
  xiaotu::ProductVersion higher{1, 4, 0};
  check(xiaotu::compare_product_version(lower, higher) < 0, "版本大小比较");
  check(xiaotu::compare_product_version(higher, higher) == 0, "版本相等比较");

  xiaotu::ProductVersion zero_nine{0, 9, 0};
  xiaotu::ProductVersion zero_ten{0, 10, 0};
  check(xiaotu::compare_product_version(zero_nine, zero_ten) < 0,
        "0.9.0 应小于 0.10.0（不能按字符串比较）");

  const auto day = xiaotu::parse_iso8601_utc("2026-11-13T00:00:00Z");
  const auto previous = xiaotu::parse_iso8601_utc("2026-11-12T00:00:00Z");
  check(day.has_value() && previous.has_value(), "ISO 时间解析");
  check(day.value() - previous.value() == 86400, "ISO 时间相差一天");
  check(!xiaotu::parse_iso8601_utc("2026-11-13 00:00:00").has_value(), "非严格 ISO 应拒绝");

  check(xiaotu::compare_dotted_version("12.0", "13.1") < 0, "系统版本比较");
  check(xiaotu::compare_dotted_version("13.0", "13.0.0") == 0, "系统版本补零比较");

  auto body = base_manifest();
  xiaotu::UpdateManifest manifest;
  xiaotu::ManifestError error;
  check(xiaotu::parse_manifest(body, manifest, error), "合法清单应通过");
  check(manifest.build == 2026111301 && manifest.schema_max == 32, "清单字段解析正确");
  check(error.code.empty(), "合法清单无错误码");

  auto missing = base_manifest();
  missing.erase("sha256");
  check(!xiaotu::parse_manifest(missing, manifest, error) &&
            error.code == "MANIFEST_FIELD_MISSING",
        "缺少字段应拒绝");

  auto bad_sha = base_manifest();
  bad_sha["sha256"] = "xyz";
  check(!xiaotu::parse_manifest(bad_sha, manifest, error) &&
            error.code == "MANIFEST_SHA256_INVALID",
        "非法 sha256 应拒绝");

  auto insecure = base_manifest();
  insecure["url"] = "http://cdn.example.com/a.dmg";
  check(!xiaotu::parse_manifest(insecure, manifest, error) &&
            error.code == "MANIFEST_URL_INSECURE",
        "非 HTTPS 应拒绝");

  auto bad_reason = base_manifest();
  bad_reason["mandatory"] = true;
  bad_reason["mandatory_reason"] = "WHATEVER";
  check(!xiaotu::parse_manifest(bad_reason, manifest, error) &&
            error.code == "MANIFEST_MANDATORY_REASON_INVALID",
        "未知强制理由应拒绝");

  auto bad_range = base_manifest();
  bad_range["schema_min"] = 33;
  bad_range["schema_max"] = 32;
  check(!xiaotu::parse_manifest(bad_range, manifest, error) &&
            error.code == "MANIFEST_SCHEMA_RANGE_INVALID",
        "schema 范围倒置应拒绝");

  xiaotu::parse_manifest(base_manifest(), manifest, error);
  auto decision = xiaotu::evaluate_manifest(manifest, query(), 0);
  check(decision.update_available && !decision.mandatory, "新构建应可用");
  check(decision.code == "UPDATE_AVAILABLE", "普通更新状态码");

  auto same = query();
  same.build = manifest.build;
  check(xiaotu::evaluate_manifest(manifest, same, 0).code == "NO_UPDATE", "同构建无更新");

  auto wrong_platform = query();
  wrong_platform.platform = "windows";
  check(xiaotu::evaluate_manifest(manifest, wrong_platform, 0).code == "PLATFORM_MISMATCH",
        "平台不匹配");

  auto old_schema = query();
  old_schema.schema_version = 20;
  auto path_body = base_manifest();
  path_body["upgrade_path"] = nlohmann::json::array(
      {{{"schema", 28}, {"version", "1.3.8"}, {"build", 2026100101}},
       {{"schema", 25}, {"version", "1.3.5"}, {"build", 2026040101}}});
  xiaotu::UpdateManifest with_path;
  check(xiaotu::parse_manifest(path_body, with_path, error), "含升级路径的清单应通过");
  check(with_path.upgrade_path.size() == 2 && with_path.upgrade_path[0].schema == 25,
        "升级路径按 schema 排序");
  auto intermediate = xiaotu::evaluate_manifest(with_path, old_schema, 0);
  check(intermediate.code == "INTERMEDIATE_REQUIRED" && intermediate.intermediate_required,
        "旧 schema 应要求先装中间版本");
  check(intermediate.intermediate.version == "1.3.5" && intermediate.intermediate.schema == 25,
        "中间版本取最接近的更大 schema");

  auto bad_path = base_manifest();
  bad_path["upgrade_path"] = nlohmann::json::array({{{"schema", 0}, {"version", "1.3.5"},
                                                     {"build", 1}}});
  check(!xiaotu::parse_manifest(bad_path, with_path, error) &&
            error.code == "MANIFEST_UPGRADE_PATH_INVALID",
        "非法升级路径应拒绝");

  auto wrong_schema = query();
  wrong_schema.schema_version = 27;
  check(xiaotu::evaluate_manifest(manifest, wrong_schema, 0).code == "INCOMPATIBLE_SCHEMA",
        "schema 超出范围应拒绝更新");

  auto old_os = query();
  old_os.os_version = "11.6";
  check(xiaotu::evaluate_manifest(manifest, old_os, 0).code == "OS_UNSUPPORTED",
        "低于最低系统版本应拒绝");

  auto skipped = query();
  skipped.skipped_version = manifest.version;
  skipped.skip_until_epoch = 1000;
  check(xiaotu::evaluate_manifest(manifest, skipped, 500).code == "SKIPPED",
        "跳过期内应跳过");
  check(xiaotu::evaluate_manifest(manifest, skipped, 1000).update_available,
        "跳过到期后恢复提示");

  auto mandatory_body = base_manifest();
  mandatory_body["mandatory"] = true;
  mandatory_body["mandatory_reason"] = "SECURITY";
  xiaotu::UpdateManifest mandatory;
  check(xiaotu::parse_manifest(mandatory_body, mandatory, error), "强制清单应通过");
  auto mandatory_skip = query();
  mandatory_skip.skipped_version = mandatory.version;
  mandatory_skip.skip_until_epoch = 99999;
  auto mandatory_decision = xiaotu::evaluate_manifest(mandatory, mandatory_skip, 0);
  check(mandatory_decision.update_available && mandatory_decision.mandatory,
        "强制更新不受跳过限制");
  check(mandatory_decision.reason == "SECURITY", "强制原因保留");

  // 强制更新绕过灰度：percent 取该设备桶号，bucket >= percent 即未命中
  xiaotu::UpdateQuery blocked_query = query();
  int blocked_bucket = xiaotu::rollout_bucket(blocked_query.install_id, 2026111301);
  for (int i = 0; blocked_bucket == 0 && i < 1000; ++i) {
    blocked_query.install_id = "blocked-device-" + std::to_string(i);
    blocked_bucket = xiaotu::rollout_bucket(blocked_query.install_id, 2026111301);
  }
  check(blocked_bucket >= 1 && !xiaotu::rollout_allows(blocked_bucket, blocked_bucket),
        "构造出的设备应落在灰度外");

  auto mandatory_rollout_body = base_manifest();
  mandatory_rollout_body["rollout_percent"] = blocked_bucket;
  mandatory_rollout_body["mandatory"] = true;
  mandatory_rollout_body["mandatory_reason"] = "SECURITY";
  xiaotu::UpdateManifest mandatory_rollout;
  check(xiaotu::parse_manifest(mandatory_rollout_body, mandatory_rollout, error),
        "强制 + 灰度外清单应通过");
  auto mandatory_rollout_decision =
      xiaotu::evaluate_manifest(mandatory_rollout, blocked_query, 0);
  check(mandatory_rollout_decision.update_available && mandatory_rollout_decision.mandatory &&
            mandatory_rollout_decision.code == "UPDATE_REQUIRED",
        "强制更新绕过灰度且状态码为 UPDATE_REQUIRED");

  auto staged_outside_body = base_manifest();
  staged_outside_body["rollout_percent"] = blocked_bucket;
  xiaotu::UpdateManifest staged_outside;
  check(xiaotu::parse_manifest(staged_outside_body, staged_outside, error),
        "灰度外清单应通过");
  check(xiaotu::evaluate_manifest(staged_outside, blocked_query, 0).code == "NOT_IN_ROLLOUT",
        "非强制灰度外不应命中");

  auto bad_deadline = base_manifest();
  bad_deadline["mandatory"] = true;
  bad_deadline["mandatory_reason"] = "SECURITY";
  bad_deadline["mandatory_deadline"] = "2026-12-01";
  check(!xiaotu::parse_manifest(bad_deadline, manifest, error) &&
            error.code == "MANIFEST_TIME_INVALID",
        "非法 mandatory_deadline 应拒绝");

  auto stale_mandatory_body = base_manifest();
  stale_mandatory_body["mandatory"] = false;
  stale_mandatory_body["mandatory_reason"] = "SECURITY";
  stale_mandatory_body["mandatory_deadline"] = "2026-12-01T00:00:00Z";
  xiaotu::UpdateManifest stale_mandatory;
  check(xiaotu::parse_manifest(stale_mandatory_body, stale_mandatory, error),
        "非强制清单应通过");
  check(!stale_mandatory.mandatory && stale_mandatory.mandatory_reason.empty() &&
            stale_mandatory.mandatory_deadline.empty(),
        "非强制时应清空 reason/deadline");

  const int bucket_a = xiaotu::rollout_bucket("device-a", 2026111301);
  const int bucket_b = xiaotu::rollout_bucket("device-a", 2026111301);
  check(bucket_a == bucket_b, "分桶稳定");
  check(bucket_a >= 0 && bucket_a < 100, "分桶范围 0-99");
  check(xiaotu::rollout_allows(bucket_a + 1, bucket_a), "桶号小于比例时放行");
  check(!xiaotu::rollout_allows(bucket_a, bucket_a), "桶号等于比例时不放行");

  auto staged_body = base_manifest();
  // 找一个桶号 > 0 的 install_id，使 rollout_percent = bucket 时必然不放行。
  int staged_bucket = 0;
  std::string staged_id = "device-a";
  for (int i = 0; i < 200 && staged_bucket == 0; ++i) {
    staged_id = "device-" + std::to_string(i);
    staged_bucket = xiaotu::rollout_bucket(staged_id, 2026111301);
  }
  staged_body["rollout_percent"] = staged_bucket;
  xiaotu::UpdateManifest staged;
  check(xiaotu::parse_manifest(staged_body, staged, error), "灰度清单应通过");
  auto staged_query = query();
  staged_query.install_id = staged_id;
  const auto staged_decision = xiaotu::evaluate_manifest(staged, staged_query, 0);
  check(!staged_decision.update_available &&
            staged_decision.rollout_reason == "RANDOM_MISS",
        "未命中灰度桶不下发，原因记为 RANDOM_MISS");

  // 跳过天数范围：1–30 的整数。
  check(xiaotu::valid_skip_days(1) && xiaotu::valid_skip_days(30), "1 与 30 天应合法");
  check(!xiaotu::valid_skip_days(0) && !xiaotu::valid_skip_days(31) &&
            !xiaotu::valid_skip_days(-7),
        "0、31、负数应拒绝");

  // 检查失败退避：1 分钟 / 10 分钟 / 1 小时，之后保持 1 小时。
  check(xiaotu::check_retry_delay(1) == 60, "首次失败退避 1 分钟");
  check(xiaotu::check_retry_delay(2) == 600, "第二次失败退避 10 分钟");
  check(xiaotu::check_retry_delay(3) == 3600, "第三次失败退避 1 小时");
  check(xiaotu::check_retry_delay(9) == 3600, "后续失败保持 1 小时");

  // install 判定已随安装编排移至壳侧（decide_install 已删除）。

  // macOS 也按 build 判定（三仓统一口径）；向量表由 sync_guard 同步。
  check(xiaotu::is_newer_product_version("1.0.3", "1.0.2"), "更高版本视为有待更新");
  check(!xiaotu::is_newer_product_version("1.0.2", "1.0.2"), "同版本不提示更新");
  check(!xiaotu::is_newer_product_version("1.0.1", "1.0.2"), "更低版本不提示更新");
  check(!xiaotu::is_newer_product_version("", "1.0.2"), "缺失版本不提示更新");
  check(!xiaotu::is_newer_product_version("bad", "1.0.2"), "非法版本不提示更新");
  check(xiaotu::is_same_product_version("1.0.2", "1.0.2"), "版本号相等");
  check(!xiaotu::is_same_product_version("1.0.2", "1.0.3"), "版本号不等");
  check(!xiaotu::is_same_product_version("", ""), "空版本不算相等");

  check(xiaotu::is_update_newer("1.0.3", 1, "1.0.2", 999),
        "版本更高时忽略 build");
  check(xiaotu::is_update_newer("1.0.2", 2026112002, "1.0.2", 2026112001),
        "同版本 build 更大视为更新");
  check(!xiaotu::is_update_newer("1.0.2", 2026112001, "1.0.2", 2026112001),
        "同版本 build 相同不更新");
  check(!xiaotu::is_update_newer("1.0.2", 1, "1.0.2", 0),
        "本机 build 未知时同版本不比 build");
#ifdef XIAOTU_UPDATE_VECTORS
  {
    std::ifstream in(XIAOTU_UPDATE_VECTORS);
    check(in.good(), "无法打开共享判定向量表");
    if (in.good()) {
      const nlohmann::json vectors = nlohmann::json::parse(in, nullptr, false);
      check(!vectors.is_discarded() && vectors.contains("cases"), "向量表格式非法");
      for (const auto& item : vectors["cases"]) {
        const bool expected = item.value("newer", false);
        const bool actual = xiaotu::is_update_newer(
            item.value("remote_version", std::string()),
            item.value("remote_build", std::int64_t{0}),
            item.value("local_version", std::string()),
            item.value("local_build", std::int64_t{0}));
        check(actual == expected, ("共享向量不符：" + item.dump()).c_str());
      }
    }
  }
#endif

  // 中间版本选择：原生桥与服务端 evaluate_manifest 共用同一条规则。
  const std::vector<xiaotu::UpgradeStep> upgrade_path{
      {28, "1.4.0", 2026100101},
      {25, "1.3.5", 2026040101},
      {30, "1.4.2", 2026111301}};
  const auto pick_low = xiaotu::select_intermediate_step(upgrade_path, 20);
  check(pick_low.has_value() && pick_low->schema == 25, "中间版本取最接近的更大 schema");
  const auto pick_exact = xiaotu::select_intermediate_step(upgrade_path, 25);
  check(pick_exact.has_value() && pick_exact->schema == 28, "schema 相等时跳过该步");
  check(!xiaotu::select_intermediate_step(upgrade_path, 30).has_value(),
        "没有更大的 schema 时返回空");
  check(!xiaotu::select_intermediate_step({}, 20).has_value(), "空路径返回空");

  auto consistent_body = base_manifest();
  consistent_body["upgrade_path"] = nlohmann::json::array(
      {{{"schema", 28}, {"version", "1.4.0"}, {"build", 2026100101}},
       {{"schema", 25}, {"version", "1.3.5"}, {"build", 2026040101}},
       {{"schema", 30}, {"version", "1.4.2"}, {"build", 2026111301}}});
  xiaotu::UpdateManifest consistent;
  check(xiaotu::parse_manifest(consistent_body, consistent, error), "带 upgrade_path 的清单解析通过");
  for (const int local : {20, 25}) {
    auto q = query();
    q.schema_version = local;
    const auto decision = xiaotu::evaluate_manifest(consistent, q, 0);
    const auto expected = xiaotu::select_intermediate_step(consistent.upgrade_path, local);
    check(expected.has_value() && decision.code == "INTERMEDIATE_REQUIRED" &&
              decision.intermediate.schema == expected->schema &&
              decision.intermediate.version == expected->version &&
              decision.intermediate.build == expected->build,
          "evaluate_manifest 与 select_intermediate_step 选出同一中间版本");
  }
  auto above_min = query();
  above_min.schema_version = 30;
  check(xiaotu::evaluate_manifest(consistent, above_min, 0).code == "UPDATE_AVAILABLE",
        "schema 达到最低要求时不再要求中间版本");

  // resume：暂停时可恢复，未暂停时给出可识别状态而不是错误。
  using xiaotu::ResumeDecision;
  check(xiaotu::decide_resume(true) == ResumeDecision::kResumed, "暂停时恢复自动更新");
  check(xiaotu::decide_resume(false) == ResumeDecision::kNotPaused,
        "未暂停时返回 NOT_PAUSED 语义");

  // ---- v2 统一清单：按平台拍平 + 版本优先判定 ----
  xiaotu::UpdateManifest mac_manifest;
  check(xiaotu::parse_manifest(v2_base_manifest(), "macos", mac_manifest, error),
        "v2 macOS 段应通过");
  check(mac_manifest.manifest_version == 2 && mac_manifest.platform == "macos" &&
            mac_manifest.version == "1.4.2" && mac_manifest.build == 0 &&
            mac_manifest.rollout_percent == 100,
        "v2 macOS 段拍平正确");
  check(mac_manifest.url.find("xiaotu-1.4.2-macos-arm64.dmg") != std::string::npos,
        "v2 macOS 取 dmg 产物");
  check(mac_manifest.published_at == "2026-11-18T04:48:54Z",
        "v2 updated_at 映射为 published_at");

  xiaotu::UpdateManifest win_manifest;
  check(xiaotu::parse_manifest(v2_base_manifest(), "windows", win_manifest, error),
        "v2 Windows 段应通过");
  check(win_manifest.platform == "windows" && win_manifest.build == 2026111801 &&
            win_manifest.rollout_percent == 50,
        "v2 Windows 段字段正确");
  check(win_manifest.url.find("win64-setup.exe") != std::string::npos,
        "v2 Windows 优先取 setup");

  // 绿色版包偏好（原 apply_update_smoke 迁移）：prefs.portable 选 zip、缺省回落 setup。
  xiaotu::UpdateManifest win_portable;
  check(xiaotu::parse_manifest(v2_base_manifest(), "windows", win_portable, error,
                               {.portable = true}) &&
            win_portable.url.find("portable.zip") != std::string::npos,
        "prefs.portable（绿色版）优先 portable");
  auto win_no_portable = v2_base_manifest();
  win_no_portable["platforms"]["windows"]["artifacts"].erase("portable");
  check(xiaotu::parse_manifest(win_no_portable, "windows", win_portable, error,
                               {.portable = true}) &&
            win_portable.url.find("win64-setup.exe") != std::string::npos,
        "缺 portable 回落 setup");
  auto win_no_setup = v2_base_manifest();
  win_no_setup["platforms"]["windows"]["artifacts"].erase("setup");
  check(xiaotu::parse_manifest(win_no_setup, "windows", win_portable, error, {}) &&
            win_portable.url.find("portable.zip") != std::string::npos,
        "缺 setup 选 portable");
  auto win_no_artifacts = v2_base_manifest();
  win_no_artifacts["platforms"]["windows"]["artifacts"] = nlohmann::json::object();
  check(!xiaotu::parse_manifest(win_no_artifacts, "windows", win_portable, error),
        "setup 与 portable 都缺应拒绝");

  // 桌面壳单文件：prefs.shell=true 优先 shell；不偏好时仍取 setup。
  auto win_shell = v2_base_manifest();
  win_shell["platforms"]["windows"]["artifacts"]["shell"] = {
      {"url", "https://dl.xiaotu.online/xiaotu/xiaotu-shell-1.4.3-win64.exe"},
      {"size", 781000},
      {"sha256", std::string(64, '6')}};
  xiaotu::UpdateManifest win_shell_manifest;
  check(xiaotu::parse_manifest(win_shell, "windows", win_shell_manifest, error,
                               {.shell = true}) &&
            win_shell_manifest.artifact_role == "shell" &&
            win_shell_manifest.url.find("xiaotu-shell-") != std::string::npos,
        "prefs.shell（桌面壳）优先 shell 单文件");
  check(xiaotu::parse_manifest(win_shell, "windows", win_shell_manifest, error, {}) &&
            win_shell_manifest.artifact_role == "setup",
        "未偏好 shell 时仍取 setup（Inno 通道）");

  // 绿色版整树归档：prefs.shell_tree=true 优先 shell-tree；否则仍按 shell 单文件。
  auto win_tree = win_shell;
  win_tree["platforms"]["windows"]["artifacts"]["shell-tree"] = {
      {"url", "https://dl.xiaotu.online/xiaotu/xiaotu-shell-1.4.3-win64-tree.zip"},
      {"size", 5400000},
      {"sha256", std::string(64, '7')}};
  xiaotu::UpdateManifest win_tree_manifest;
  check(xiaotu::parse_manifest(win_tree, "windows", win_tree_manifest, error,
                               {.portable = true, .shell = true, .shell_tree = true}) &&
            win_tree_manifest.artifact_role == "shell-tree" &&
            win_tree_manifest.url.find("-tree.zip") != std::string::npos,
        "prefs.shell_tree（绿色版）优先整树归档");
  check(xiaotu::parse_manifest(win_tree, "windows", win_tree_manifest, error,
                               {.shell = true}) &&
            win_tree_manifest.artifact_role == "shell",
        "未偏好整树时仍取 shell 单文件（安装版）");

  // 全量发布：壳清单写 setup + shell-tree、不写 shell。安装版缺 shell 时必须回落
  // setup 走 Inno 全量（壳与 server 一起换），否则 server 会永远停在旧版；
  // 绿色版仍取 shell-tree 整树。
  auto win_full = win_tree;
  win_full["platforms"]["windows"]["artifacts"].erase("shell");
  xiaotu::UpdateManifest win_full_manifest;
  check(xiaotu::parse_manifest(win_full, "windows", win_full_manifest, error,
                               {.shell = true}) &&
            win_full_manifest.artifact_role == "setup" &&
            win_full_manifest.url.find("win64-setup.exe") != std::string::npos,
        "安装版缺 shell 时回落 setup（Inno 全量，server 随壳更新）");
  check(xiaotu::parse_manifest(win_full, "windows", win_full_manifest, error,
                               {.portable = true, .shell = true, .shell_tree = true}) &&
            win_full_manifest.artifact_role == "shell-tree",
        "绿色版在全量清单仍取 shell-tree");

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

  auto wl_query = query();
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

  // 更新状态机：合法迁移与非法迁移表驱动覆盖，非法迁移必须抛 UPDATE_STATE_INVALID。
  {
    using xiaotu::UpdatePhase;
    struct TransitionCase {
      UpdatePhase from;
      UpdatePhase to;
      bool allowed;
    };
    // 引擎收缩为「检测 + 状态」后迁移表只剩四态，且检测态之间两两可达
    //（失败可重查、待下载可跳过/被覆盖清理）；下载/安装阶段在壳侧
    //（win 壳 DownloadPhase），不在引擎迁移表里。
    const UpdatePhase all4[] = {
        UpdatePhase::kIdle,        UpdatePhase::kChecking,
        UpdatePhase::kUpdateAvailable, UpdatePhase::kFailed,
    };
    for (const UpdatePhase from : all4) {
      for (const UpdatePhase to : all4) {
        const std::string label = std::string("状态迁移判定错误: ") +
                                  xiaotu::update_phase_name(from) + " -> " +
                                  xiaotu::update_phase_name(to);
        check(xiaotu::update_phase_transition_allowed(from, to), label.c_str());
        bool threw = false;
        try {
          xiaotu::ensure_update_phase_transition(from, to);
        } catch (const xiaotu::AppError& error) {
          threw = error.code() == "UPDATE_STATE_INVALID";
        }
        check(!threw, "ensure_update_phase_transition 误抛");
      }
    }
    // 下载时代旧名不再解析（引擎 load() 特判收敛）。
    UpdatePhase junk_phase = UpdatePhase::kIdle;
    check(!xiaotu::parse_update_phase("DOWNLOADING", junk_phase),
          "DOWNLOADING 不再解析");
    check(!xiaotu::parse_update_phase("INSTALLING", junk_phase),
          "INSTALLING 不再解析");

    for (const UpdatePhase phase : all4) {
      UpdatePhase parsed = UpdatePhase::kIdle;
      check(xiaotu::parse_update_phase(xiaotu::update_phase_name(phase), parsed) &&
                parsed == phase,
            "状态名称往返失败");
    }
  }

  if (failures == 0) {
    std::cout << "update_smoke 全部通过" << std::endl;
  }
  return failures == 0 ? 0 : 1;
}
