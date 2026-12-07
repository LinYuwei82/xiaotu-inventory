#pragma once

#include "xiaotu/update_service.h"

namespace xiaotu::update_detail {

// 服务端最低支持版本优先于清单判定：即使没有更高构建，也要求升级。
// 但旧 schema 必须逐级迁移时，保持 INTERMEDIATE_REQUIRED，避免直接跳最新版。
// 停量档（rollout=0）优先于最低支持版本：否则坏版本仍会被强制下发。
// 低版本阻塞页由启动握手链路按 min_supported_version 单独处理。
void apply_min_supported_version(const UpdateSettings& settings, const UpdateQuery& query,
                                 UpdateCheckResult& result);

// 灰度可观测：命中/未命中时记录 install_id / 桶号 / 比例 / 原因。
void log_rollout_decision(const UpdateQuery& query, const UpdateCheckResult& result);

}  // namespace xiaotu::update_detail
