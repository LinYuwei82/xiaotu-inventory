#include "update_test_support.h"

namespace xiaotu::test_update {

void stage_retry_version() {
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
}

void stage_intermediate() {
    xiaotu::ManifestError error;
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
}

void stage_v2_parse(V2Context& context) {
    auto& error = context.error;
      // ---- v2 统一清单：按平台拍平 + 版本优先判定 ----
      auto& mac_manifest = context.mac_manifest;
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

      auto& win_manifest = context.win_manifest;
      check(xiaotu::parse_manifest(v2_base_manifest(), "windows", win_manifest, error),
            "v2 Windows 段应通过");
      check(win_manifest.platform == "windows" && win_manifest.build == 2026111801 &&
                win_manifest.rollout_percent == 50,
            "v2 Windows 段字段正确");
      check(win_manifest.url.find("win64-setup.exe") != std::string::npos,
            "v2 Windows 优先取 setup");
}

void stage_v2_artifacts(V2Context& context) {
    auto& error = context.error;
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
}

}  // namespace xiaotu::test_update
