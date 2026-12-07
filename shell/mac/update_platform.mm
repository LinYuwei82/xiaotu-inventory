#import "update_platform.h"

#import <AppKit/AppKit.h>

#include <cstdint>

#include "../common/host_contract.h"
#include "update_http.h"
#include "xiaotu/log.h"

NSString* const XiaotuUpdateAutoCheckKey =
    [NSString stringWithUTF8String:xiaotu::host::kMacAutoCheckKey];

namespace {

NSString* const kEngineStateKey =
    [NSString stringWithUTF8String:xiaotu::host::kMacEngineStateKey];
NSString* const kInstallIDKey = @"XiaotuInstallID";

class MacClock : public xiaotu::IClock {
 public:
  std::int64_t now_epoch() const override {
    return static_cast<std::int64_t>([[NSDate date] timeIntervalSince1970]);
  }
};

class MacStore : public xiaotu::IStore {
 public:
  bool load(std::string& json, std::string& err) override {
    @autoreleasepool {
      NSString* value = [[NSUserDefaults standardUserDefaults] stringForKey:kEngineStateKey];
      if (value.length == 0) {
        err = "ENGINE_STATE_EMPTY";
        return false;
      }
      json = value.UTF8String;
      return true;
    }
  }

  bool save(const std::string& json, std::string& err) override {
    @autoreleasepool {
      NSString* value = @(json.c_str());
      if (value == nil) {
        err = "ENGINE_STATE_INVALID";
        return false;
      }
      [[NSUserDefaults standardUserDefaults] setObject:value forKey:kEngineStateKey];
      return true;
    }
  }
};

class MacTransport : public xiaotu::ITransport {
 public:
  bool fetch(const std::string& url, std::string& body, std::string& err) override {
    @autoreleasepool {
      NSURL* nsURL = [NSURL URLWithString:@(url.c_str())];
      if (nsURL == nil) {
        err = "清单地址无效";
        return false;
      }
      // 首次启动常见冷 DNS / CDN 首包慢，重试一次再判失败，避免误判后等一个周期。
      for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt > 0) [NSThread sleepForTimeInterval:2.0];
        if (XiaotuFetchRawBody(nsURL, body, err)) return true;
      }
      return false;
    }
  }
};

}  // namespace

NSString* XiaotuUpdateCode(const char* code) {
  return [NSString stringWithUTF8String:code];
}

NSString* XiaotuUpdateJSONString(NSDictionary* body, NSString* key) {
  id value = body[key];
  return [value isKindOfClass:[NSString class]] ? value : nil;
}

double XiaotuUpdateNowEpoch() { return [[NSDate date] timeIntervalSince1970]; }

std::int64_t XiaotuUpdateCurrentBuild() { return static_cast<std::int64_t>(XIAOTU_BUILD); }

NSString* XiaotuUpdateInstallationID() {
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  NSString* value = [defaults stringForKey:kInstallIDKey];
  if (value.length == 0) {
    value = [[NSUUID UUID] UUIDString];
    [defaults setObject:value forKey:kInstallIDKey];
  }
  return value;
}

NSString* XiaotuUpdateSystemVersion() {
  NSOperatingSystemVersion version = [[NSProcessInfo processInfo] operatingSystemVersion];
  return [NSString stringWithFormat:@"%ld.%ld.%ld", static_cast<long>(version.majorVersion),
                                    static_cast<long>(version.minorVersion),
                                    static_cast<long>(version.patchVersion)];
}

BOOL XiaotuUpdateAutoCheckEnabled() {
  return [[NSUserDefaults standardUserDefaults] boolForKey:XiaotuUpdateAutoCheckKey];
}

BOOL XiaotuUpdateAppIsTranslocated() {
  // Gatekeeper 会把从 dmg / 下载目录直接启动的应用放到只读 AppTranslocation 路径。
  return [[NSBundle mainBundle].bundlePath containsString:@"/AppTranslocation/"];
}

std::unique_ptr<xiaotu::IStore> XiaotuMakeMacStore() { return std::make_unique<MacStore>(); }
std::unique_ptr<xiaotu::ITransport> XiaotuMakeMacTransport() {
  return std::make_unique<MacTransport>();
}
std::unique_ptr<xiaotu::IClock> XiaotuMakeMacClock() { return std::make_unique<MacClock>(); }

xiaotu::EngineConfig XiaotuMakeEngineConfig() {
  xiaotu::EngineConfig cfg;
  cfg.platform = "macos";
  cfg.channel = "stable";
  cfg.install_id = XiaotuUpdateInstallationID().UTF8String ?: "";
  cfg.auto_check_interval_seconds = 86400;
  cfg.auto_check_jitter_seconds = 7200;
  cfg.first_check_delay_seconds = 30;
  cfg.os_version = XiaotuUpdateSystemVersion().UTF8String ?: "";
  cfg.ignore_min_os = false;
  cfg.enabled = true;
  cfg.auto_check = XiaotuUpdateAutoCheckEnabled();
  // mac 安装走 Sparkle，无自研预下载；prefetch 开关不再属于引擎。
  NSString* pubKey = [[NSBundle mainBundle] objectForInfoDictionaryKey:@"SUPublicEDKey"];
  if (pubKey.length > 0) {
    cfg.public_key_base64 = pubKey.UTF8String;
  } else {
    xiaotu::log_warn("更新：Info.plist 未配置 SUPublicEDKey，跳过清单验签");
  }
  return cfg;
}

std::string XiaotuUpdateJString(const nlohmann::json& j, const char* key) {
  if (j.is_object() && j.contains(key) && j[key].is_string()) return j[key].get<std::string>();
  return {};
}

std::int64_t XiaotuUpdateJInt64(const nlohmann::json& j, const char* key) {
  if (j.is_object() && j.contains(key) && j[key].is_number_integer()) {
    return j[key].get<std::int64_t>();
  }
  return 0;
}
