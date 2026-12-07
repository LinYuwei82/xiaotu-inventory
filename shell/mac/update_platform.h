#pragma once

#import <Foundation/Foundation.h>

#include <cstdint>
#include <memory>
#include <string>

#include <nlohmann/json.hpp>

#include "xiaotu/update_engine.h"

NSString* XiaotuUpdateCode(const char* code);
NSString* XiaotuUpdateJSONString(NSDictionary* body, NSString* key);
double XiaotuUpdateNowEpoch();
std::int64_t XiaotuUpdateCurrentBuild();

NSString* XiaotuUpdateInstallationID();
NSString* XiaotuUpdateSystemVersion();
BOOL XiaotuUpdateAutoCheckEnabled();
BOOL XiaotuUpdateAppIsTranslocated();

std::unique_ptr<xiaotu::IStore> XiaotuMakeMacStore();
std::unique_ptr<xiaotu::ITransport> XiaotuMakeMacTransport();
std::unique_ptr<xiaotu::IClock> XiaotuMakeMacClock();
xiaotu::EngineConfig XiaotuMakeEngineConfig();

std::string XiaotuUpdateJString(const nlohmann::json& j, const char* key);
std::int64_t XiaotuUpdateJInt64(const nlohmann::json& j, const char* key);

extern NSString* const XiaotuUpdateAutoCheckKey;
