#pragma once

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "xiaotu/error.h"
#include "xiaotu/update.h"
#include "xiaotu/update_state.h"

namespace xiaotu::test_update {

inline int& failures() {
  static int value = 0;
  return value;
}

inline void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++failures();
  }
}

inline nlohmann::json base_manifest() {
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
inline nlohmann::json v2_base_manifest() {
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

inline xiaotu::UpdateQuery query() {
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

struct V2Context {
  xiaotu::ManifestError error;
  xiaotu::UpdateManifest mac_manifest;
  xiaotu::UpdateManifest win_manifest;
  xiaotu::UpdateQuery wl_query = query();
};

void stage_version();
void stage_manifest();
void stage_evaluate();
void stage_mandatory();
void stage_rollout();
void stage_retry_version();
void stage_intermediate();
void stage_v2_parse(V2Context& context);
void stage_v2_artifacts(V2Context& context);
void stage_v2_evaluate(V2Context& context);
void stage_v2_zero(V2Context& context);
void stage_v2_whitelist(V2Context& context);
void stage_v2_rollout_modes(V2Context& context);
void stage_state_machine();

}  // namespace xiaotu::test_update
