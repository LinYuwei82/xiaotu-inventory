#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "xiaotu/update.h"

namespace xiaotu::update_legacy {

void set_error(ManifestError& error, std::string code, std::string message);
bool starts_with(std::string_view text, std::string_view prefix);
bool is_hex_sha256(std::string_view text);

bool read_string(const nlohmann::json& body, const char* key, std::string& out, bool required,
                 ManifestError& error);
bool read_int(const nlohmann::json& body, const char* key, std::int64_t& out, bool required,
              ManifestError& error);
bool read_bool(const nlohmann::json& body, const char* key, bool& out, ManifestError& error);
bool read_string_array(const nlohmann::json& body, const char* key, std::vector<std::string>& out,
                       ManifestError& error);

bool validate_manifest_fields(UpdateManifest& parsed, bool v2, ManifestError& error);

bool parse_manifest_v1(const nlohmann::json& body, UpdateManifest& out, ManifestError& error);
bool parse_manifest_v2(const nlohmann::json& body, std::string_view requested_platform,
                       UpdateManifest& out, ManifestError& error, const ArtifactPrefs& prefs);

std::array<std::uint8_t, 32> sha256(std::string_view input);
bool install_id_whitelisted(const std::vector<std::string>& whitelist, std::string_view install_id);

} // namespace xiaotu::update_legacy
