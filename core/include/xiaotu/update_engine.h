#pragma once

// core/update_engine：平台无关的更新编排层（「检测 + 状态」）。
//
// 职责：状态机 + 持久化 schema + 统一 status_json。判定逻辑全部复用
// core/update 的纯函数（parse_manifest / evaluate_manifest / 冷却 / 退避），
// 平台 I/O（拉清单）与时间、存储通过下面的接口注入，两壳只提供薄端口实现。
//
// 下载-校验-安装编排归壳（win 壳 update_downloader + run_install_flow；
// mac 安装走 Sparkle）。引擎原五条内置规则中与下载相关的部分已由壳等价承接，
// 承接点索引见 shell/common/update_download_core.h 头注；仍属引擎的规则：
//   1. 冷却/退避计时全部走注入的 IClock，可测；
//   2. 旧版本落盘状态文件（下载时代的 DOWNLOADING/DONE/INSTALLING 与
//      bytes_*/pending_* 残键）在 load() 收敛为 UPDATE_AVAILABLE，开关位与
//      install_id 不丢。
//
// 线程约定：check() 由壳的后台线程串行调用；status_json() 任意线程可调。

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "xiaotu/update.h"

namespace xiaotu {

// ---- 依赖注入接口（壳端口实现） ----

// 拉清单。引擎只做「检测 + 状态」：清单下载、安装包下载与安装编排归壳
//（win 壳见 update_downloader + run_install_flow；mac 安装走 Sparkle）。
class ITransport {
 public:
  virtual ~ITransport() = default;
  virtual bool fetch(const std::string& url, std::string& body, std::string& err) = 0;
};

// UTC 秒。
class IClock {
 public:
  virtual ~IClock() = default;
  virtual std::int64_t now_epoch() const = 0;
};

// 状态持久化：引擎只关心一个 JSON 字符串（schema 与 status_json 相同）。
class IStore {
 public:
  virtual ~IStore() = default;
  virtual bool load(std::string& json, std::string& err) = 0;
  virtual bool save(const std::string& json, std::string& err) = 0;
};

// ---- 状态机 ----

enum class UpdateState {
  kIdle,             // 空闲（无待更新）
  kChecking,         // 正在拉取/判定清单
  kUpdateAvailable,  // 有新版本，待下载（下载与安装编排归壳）
  kFailed,           // 检查失败，带 retry_after
};

const char* update_state_name(UpdateState state);
bool update_state_from_name(std::string_view name, UpdateState& out);

// ---- 配置 ----

struct EngineConfig {
  std::string manifest_url;
  std::string platform = "windows";  // windows / macos
  std::string channel = "stable";
  std::string install_id;            // 灰度分桶用，壳负责生成并持久化
  // 本机版本；留空/非正时回落到二进制编译值（current_product_version / current_build_number）。
  std::string current_version;
  std::int64_t current_build = 0;
  // 自动检查间隔（秒）；检查成功后 next_check_epoch = now + 该值。
  std::int64_t auto_check_interval_seconds = 6 * 3600;
  // 检查成功后 next_check_epoch 的 ±抖动（秒）；0 表示不抖动。
  std::int64_t auto_check_jitter_seconds = 0;
  // 从未检查过时的首轮延迟（秒）；<=0 表示立即可查。
  std::int64_t first_check_delay_seconds = 0;
  // 清单验签公钥（base64）；为空表示跳过验签（仅测试场景）。
  std::string public_key_base64;
  // 判定透传字段（UpdateQuery 用）。
  std::string os_version;
  int schema_version = 0;
  int api_version = 0;
  // 忽略清单 min_os 拦截：旧 win 壳 v2 路径不查系统版本，端口置 true 保持行为。
  bool ignore_min_os = false;
  // 开关位（仅随状态落盘透传给前端，引擎自身不消费）。
  // prefetch（下载开关）已随下载编排移至壳侧持久化，不再进引擎配置。
  bool enabled = true;
  bool auto_check = true;
};

// ---- 引擎 ----

class UpdateEngine {
 public:
  struct Deps {
    ITransport* transport = nullptr;
    IClock* clock = nullptr;
    IStore* store = nullptr;
  };

  UpdateEngine(Deps deps, EngineConfig cfg);
  ~UpdateEngine();  // Persisted 是不完整类型，析构必须落在 cpp

  // 启动后注入清单地址与频道（壳 start() 调用）；空值不覆盖现值。线程安全。
  void configure(const std::string& manifest_url, const std::string& channel);
  // 运行期开关（setOptions 桥调用）：写内存并立即落盘。
  // prefetch 开关由壳自管（壳下载器持久化），不进引擎。
  void set_options(bool enabled, bool auto_check);

  // 从 IStore 恢复状态；容忍旧版本落盘文件（DOWNLOADING/DONE/INSTALLING 等
  // 下载时代的状态名收敛为 UPDATE_AVAILABLE，下载残键忽略），并做
  // 「已安装覆盖的残留 manifest」清理。
  void load();

  // 检查清单。manual=true 受手动冷却约束；失败按 check_retry_delay 退避。
  // prefs 为壳侧安装通道偏好（Windows 产物选择），引擎不持有、逐次透传。
  // 返回是否得到一次有效的版本判定（false=被冷却/退避挡住或检查失败）。
  bool check(bool manual, const ArtifactPrefs& prefs = {});

  // 跳过当前待更新版本 N 天（1–30）。返回是否生效。
  bool skip_current(int days);
  // 跳过指定版本 N 天（1–30）：清掉当前待更新信息并记 SKIPPED。
  // mac 壳的 skipVersion 桥带显式版本串，用它保持旧口径。
  bool skip_version(const std::string& version, int days);
  // 清空下次检查时间，让下一次自动检查立即可跑（resume 桥用）。
  void invalidate_schedule();

  // 唯一对外状态口径（字段集合见 update_engine_smoke 的快照断言）。
  std::string status_json() const;
  nlohmann::json status() const;

  UpdateState state() const;

 private:
  struct Persisted;  // 落盘字段集合，藏在 cpp 里

  std::int64_t now() const;
  std::string cur_version() const;
  std::int64_t cur_build() const;
  UpdateQuery build_query_locked() const;
  std::string build_status_json_locked() const;
  void persist_locked();
  void clear_manifest_locked();
  void fail_check_locked(std::int64_t now_epoch, const std::string& error);
  // 统一状态迁移出口：按 update_state 的合法迁移表校验后赋值。
  // 调用方需持锁；非法迁移抛 AppError("UPDATE_STATE_INVALID")。
  void set_state_locked(UpdateState next);

  Deps deps_;
  EngineConfig cfg_;
  mutable std::mutex mutex_;
  std::shared_ptr<Persisted> st_;  // shared_ptr：const 方法里也要加锁读
};

}  // namespace xiaotu
