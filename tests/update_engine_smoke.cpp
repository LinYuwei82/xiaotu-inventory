// core/update_engine 编排层回归（引擎收缩为「检测 + 状态」后）：
// 假依赖驱动检测/调度/持久化全路径 + 旧落盘文件收敛 + 1.0.15 线上 bug 的
// 相关回归点（已装覆盖残留清理）。下载/校验/安装编排归壳，其规则由
// update_download_core_smoke 与 Windows 真机验收覆盖。
// 不触网、不依赖真实哈希/安装器，全平台可跑。

#include <cstdint>
#include <iostream>
#include <memory>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

#include "xiaotu/update_engine.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++failures;
  }
}

constexpr const char* kSetupUrl = "https://dl.example.com/xiaotu/xiaotu-setup.exe";
constexpr const char* kSha =
    "8888888888888888888888888888888888888888888888888888888888888888";
constexpr const char* kSha2 =
    "7777777777777777777777777777777777777777777777777777777777777777";
constexpr std::int64_t kPayloadSize = 4096;

// v2 统一清单：windows/setup 段是引擎要拍平的字段。
std::string make_manifest(std::string_view version, std::int64_t build, std::string_view sha,
                          std::int64_t size) {
  nlohmann::json body{
      {"manifest_version", 2}, {"product", "xiaotu"}, {"channel", "stable"},
      {"key_id", "2026-11"},   {"updated_at", "2026-11-20T00:00:00Z"},
      {"signature", "c2lnbmF0dXJl"}};
  body["platforms"]["windows"] = {
      {"version", std::string(version)},
      {"build", build},
      {"min_os", "10.0"},
      {"rollout_percent", 100},
      {"artifacts",
       {{"setup",
         {{"url", kSetupUrl}, {"size", size}, {"sha256", std::string(sha)}}}}}};
  return body.dump();
}

// ---- 假依赖 ----

struct FakeClock : xiaotu::IClock {
  std::int64_t epoch = 1700000000;
  std::int64_t now_epoch() const override { return epoch; }
};

struct FakeStore : xiaotu::IStore {
  std::string data;
  int saves = 0;
  bool load(std::string& out, std::string&) override {
    out = data;
    return !data.empty();
  }
  bool save(const std::string& json, std::string&) override {
    data = json;
    ++saves;
    return true;
  }
};

struct FakeTransport : xiaotu::ITransport {
  std::string manifest_body;
  bool fetch_ok = true;
  std::string fetch_err = "NETWORK";
  int fetch_count = 0;

  bool fetch(const std::string&, std::string& body, std::string& err) override {
    ++fetch_count;
    if (!fetch_ok) {
      err = fetch_err;
      return false;
    }
    body = manifest_body;
    return true;
  }
};

// 一套假依赖 + 引擎。current=1.4.2/100，清单=1.4.3/2026111801。
struct Harness {
  FakeClock clock;
  FakeStore store;
  FakeTransport transport;
  xiaotu::EngineConfig cfg;
  std::unique_ptr<xiaotu::UpdateEngine> engine;

  Harness() {
    cfg.manifest_url = "https://dl.example.com/xiaotu/manifest.json";
    cfg.platform = "windows";
    cfg.channel = "stable";
    cfg.install_id = "install-id-fixed";
    cfg.current_version = "1.4.2";
    cfg.current_build = 100;
    cfg.auto_check_interval_seconds = 3600;
    cfg.os_version = "11.0";
    transport.manifest_body = make_manifest("1.4.3", 2026111801, kSha, kPayloadSize);
    engine = std::make_unique<xiaotu::UpdateEngine>(deps(), cfg);
    engine->load();
  }

  xiaotu::UpdateEngine::Deps deps() { return {&transport, &clock, &store}; }

  // 换一个引擎实例读同一份 store，模拟进程重启。
  std::unique_ptr<xiaotu::UpdateEngine> restart() {
    auto e = std::make_unique<xiaotu::UpdateEngine>(deps(), cfg);
    e->load();
    return e;
  }

  nlohmann::json status() const { return engine->status(); }
};

// ---- 用例 ----

// 检测路径：IDLE → CHECKING → UPDATE_AVAILABLE；manifest_* 拍平进状态。
void test_check_happy_path() {
  Harness h;
  check(h.status()["state"] == "IDLE", "happy: 初始 IDLE");

  check(h.engine->check(false), "happy: check 返回判定");
  const auto s = h.status();
  check(s["state"] == "UPDATE_AVAILABLE", "happy: 检查后 UPDATE_AVAILABLE");
  check(s["version"] == "1.4.3", "happy: version 拍平");
  check(s["build"] == 2026111801, "happy: build 拍平");
  check(s["manifest_setup_url"] == kSetupUrl, "happy: manifest_setup_url 拍平");
  check(s["manifest_sha256"] == kSha, "happy: manifest_sha256 拍平");
  check(s["manifest_size"] == kPayloadSize, "happy: manifest_size 拍平");
  check(s["manifest_artifact_role"] == "setup", "happy: artifact_role 拍平");
  check(s["last_result"] == "UPDATE_AVAILABLE", "happy: last_result");

  // 无下载/安装状态机：引擎不再产出 bytes_*/pending_*。
  check(s.find("bytes_done") == s.end(), "happy: 引擎不再产出 bytes_done");
  check(s.find("pending_path") == s.end(), "happy: 引擎不再产出 pending_path");
}

// 清单换包（同版本号、sha 变化）→ manifest_* 直接反映新包，由壳下载器
// sync_with_manifest 承接旧包清理（引擎规则 1 的壳侧等价物）。
void test_manifest_sha_change_reflected() {
  Harness h;
  check(h.engine->check(false), "sha: check ok");
  h.transport.manifest_body = make_manifest("1.4.3", 2026111801, kSha2, kPayloadSize);
  h.clock.epoch += 3601;
  check(h.engine->check(false), "sha: 重查成功");
  const auto s = h.status();
  check(s["manifest_sha256"] == kSha2, "sha: 清单换包后新 sha 拍平");
  check(s["state"] == "UPDATE_AVAILABLE", "sha: 保持 UPDATE_AVAILABLE");
}

// 手动检查无冷却 + 失败退避（全部走注入时钟）。
void test_backoff_and_manual_check() {
  Harness h;
  check(h.engine->check(true), "manual: 首次手动检查放行");
  check(h.transport.fetch_count == 1, "manual: 拉了一次清单");

  h.clock.epoch += 10;
  check(h.engine->check(true), "manual: 冷却已移除，连续手动检查放行");
  check(h.transport.fetch_count == 2, "manual: 第二次真正拉清单");

  // 失败退避：1→60s，2→600s，3→3600s（check_retry_delay 口径）。
  h.transport.fetch_ok = false;
  h.clock.epoch += 3601;
  check(!h.engine->check(false), "backoff: 检查失败");
  auto s = h.status();
  check(s["consecutive_failures"] == 1, "backoff: 失败计数 1");
  check(s["next_check_epoch"] == h.clock.epoch + 60, "backoff: 首次退避 60s");
  check(s["state"] == "FAILED", "backoff: 失败记 FAILED");
  check(s["last_result"] == "CHECK_FAILED", "backoff: last_result");
  check(s["last_error"] == "NETWORK", "backoff: last_error 透传");
  check(s["retry_after"] == 60, "backoff: retry_after 回传");

  h.clock.epoch += 61;
  check(!h.engine->check(false), "backoff: 第二次失败");
  check(h.status()["next_check_epoch"] == h.clock.epoch + 600, "backoff: 第二次退避 600s");

  h.clock.epoch += 601;
  check(!h.engine->check(false), "backoff: 第三次失败");
  check(h.status()["next_check_epoch"] == h.clock.epoch + 3600, "backoff: 第三次退避 3600s");

  // 恢复后计数清零。
  h.transport.fetch_ok = true;
  h.clock.epoch += 3601;
  check(h.engine->check(false), "backoff: 恢复成功");
  s = h.status();
  check(s["consecutive_failures"] == 0, "backoff: 计数清零");
  check(s["state"] == "UPDATE_AVAILABLE", "backoff: 回到 UPDATE_AVAILABLE");
}

// 1.0.15 同类 bug 回归：装完后残留 manifest 显示「待安装 X」。
void test_stale_manifest_cleared_on_load() {
  Harness h;
  check(h.engine->check(false), "stale: check ok");

  // 新版本已装上：本机升到 1.4.3/2026111801，重启加载旧状态。
  h.cfg.current_version = "1.4.3";
  h.cfg.current_build = 2026111801;
  auto e = h.restart();
  const auto s = e->status();
  check(s["state"] == "IDLE", "stale: 装完后回 IDLE");
  check(s["version"] == "", "stale: 残留 manifest 已清");
}

// 旧版本落盘状态文件（1.0.x 引擎自管下载时代）在 load() 收敛：
// DOWNLOADING / DONE / INSTALLING + bytes_*/pending_* 残键 → UPDATE_AVAILABLE，
// install_id / skipped_* / 开关位不丢。
void test_legacy_state_file_convergence() {
  for (const char* legacy : {"DOWNLOADING", "DONE", "INSTALLING"}) {
    Harness h;
    check(h.engine->check(false), "legacy: check ok");
    const std::string install_id = h.status()["install_id"];
    // 手工构造旧引擎落盘文件：下载时代的状态 + 下载残键 + 开关位。
    nlohmann::json j = h.status();
    j["state"] = legacy;
    j["bytes_done"] = 2048;
    j["bytes_total"] = kPayloadSize;
    j["pending_path"] = "C:\\old\\xiaotu-setup.exe";
    j["pending_size"] = kPayloadSize;
    j["prefetch"] = false;
    j["auto_check"] = false;
    j["skipped_version"] = "9.8.7";
    h.store.data = j.dump();

    auto e = h.restart();
    const auto s = e->status();
    check(s["state"] == "UPDATE_AVAILABLE", "legacy: 旧态收敛为 UPDATE_AVAILABLE");
    check(s["version"] == "1.4.3", "legacy: manifest 保留");
    check(s["install_id"] == install_id, "legacy: install_id 不丢");
    check(s.find("bytes_done") == s.end(), "legacy: 下载残键不再产出");
    check(s["auto_check"] == false, "legacy: auto_check 开关不丢");
    check(s["skipped_version"] == "9.8.7", "legacy: skipped_* 不丢");
  }
}

// 跳过版本：1–30 天合法；跳过期内不再提示更新。
void test_skip_flow() {
  Harness h;
  check(h.engine->check(false), "skip: check ok");
  check(!h.engine->skip_current(0), "skip: 0 天非法");
  check(!h.engine->skip_current(31), "skip: 31 天非法");
  check(h.engine->skip_current(7), "skip: 7 天生效");

  auto s = h.status();
  check(s["state"] == "IDLE", "skip: 回 IDLE");
  check(s["skipped_version"] == "1.4.3", "skip: 记录被跳版本");

  h.clock.epoch += 3601;
  check(h.engine->check(false), "skip: 重查得到判定");
  s = h.status();
  check(s["last_result"] == "SKIPPED", "skip: 判定 SKIPPED");
  check(s["state"] == "IDLE", "skip: 保持 IDLE");
  check(s["version"] == "", "skip: 不保留待更新信息");
}

// configure / set_options：壳 start() 与设置页桥接依赖的两个运行期入口。
// prefetch 开关已移至壳侧（ShellDownloader），引擎不再接收。
void test_configure_and_options() {
  Harness h;
  h.engine->set_options(true, false);
  auto s = h.status();
  check(s["auto_check"] == false, "options: 开关写入状态");
  check(s.find("prefetch") == s.end(), "options: 引擎不再产出 prefetch");
  check(h.store.data.find("\"auto_check\": false") != std::string::npos,
        "options: 立即落盘");
  // 重启后开关不丢（load 读不到开关字段时由壳 cfg 传入，这里验证 status 稳定输出）。
  h.engine->configure("", "beta");
  check(h.status()["channel"] == "beta", "configure: channel 覆盖生效");
  h.engine->configure("https://other.example.com/manifest.json", "");
  h.clock.epoch += 3601;
  const int before = h.transport.fetch_count;
  check(h.engine->check(false), "configure: 覆盖 url 后检查照常");
  check(h.transport.fetch_count == before + 1, "configure: 检查走了一次网络");
  // 开关位跨重启保持：新引擎实例的 cfg 默认 true，load 必须从落盘状态恢复成 false。
  auto reboot = h.restart();
  check(reboot->status()["auto_check"] == false, "options: 开关跨重启恢复");
}

// 强制更新：last_result 沿用两壳旧口径 UPDATE_AVAILABLE（前端只认这个码），
// 强制与否由 mandatory 字段表达；UPDATE_REQUIRED 透传会让壳误判「无更新」。
void test_mandatory_result_code() {
  Harness h;
  nlohmann::json body = nlohmann::json::parse(h.transport.manifest_body);
  body["platforms"]["windows"]["mandatory"] = true;
  body["platforms"]["windows"]["mandatory_reason"] = "SECURITY";
  h.transport.manifest_body = body.dump();
  check(h.engine->check(true), "mandatory: check ok");
  auto s = h.status();
  check(s["last_result"] == "UPDATE_AVAILABLE", "mandatory: last_result=UPDATE_AVAILABLE");
  check(s["mandatory"] == true, "mandatory: mandatory 位");
  check(s["mandatory_reason"] == "SECURITY", "mandatory: reason 透传");
}

// skip_version：对任意版本记跳过（mac 桥带显式版本串），不依赖当前待更新。
void test_skip_version_arbitrary() {
  Harness h;
  check(h.engine->skip_version("9.9.9", 7), "skipver: 无待更新也能记跳过");
  check(h.status()["skipped_version"] == "9.9.9", "skipver: 版本记录");
  check(!h.engine->skip_version("", 7), "skipver: 空版本非法");
  check(!h.engine->skip_version("9.9.9", 0), "skipver: 0 天非法");
  h.clock.epoch += 8 * 86400;
  check(h.engine->check(false), "skipver: 到期后重查");
  check(h.status()["last_result"] == "UPDATE_AVAILABLE", "skipver: 到期恢复提示");
}

// 首轮延迟 + 检查成功后的 ±抖动（mac 壳 24h±2h 口径）。
void test_jitter_and_first_delay() {
  Harness h;
  h.cfg.first_check_delay_seconds = 30;
  h.cfg.auto_check_jitter_seconds = 7200;
  FakeStore fresh;
  FakeClock clock;
  xiaotu::UpdateEngine::Deps d{&h.transport, &clock, &fresh};
  xiaotu::UpdateEngine e(d, h.cfg);
  e.load();
  check(e.status()["next_check_epoch"] == clock.epoch + 30, "first: 首轮延迟 30s 落盘");
  clock.epoch += 29;
  check(!e.check(false), "first: 延迟未到被挡");
  clock.epoch += 1;
  check(e.check(false), "first: 到期放行");
  const std::int64_t base = clock.epoch + 3600;
  const std::int64_t next = e.status()["next_check_epoch"];
  check(next >= base - 7200 && next <= base + 7200, "jitter: next_check_epoch 在 ±2h 内");
}

// invalidate_schedule：resume 桥清空排期后立即检查。
void test_invalidate_schedule() {
  Harness h;
  check(h.engine->check(false), "inv: check ok");
  h.clock.epoch += 60;
  check(!h.engine->check(false), "inv: 间隔未到被挡");
  h.engine->invalidate_schedule();
  check(h.engine->check(false), "inv: 清空后立即放行");
}

// 统一 status_json 字段集合快照（前端契约）。
void test_status_json_field_snapshot() {
  Harness h;
  const auto s = h.status();
  const std::set<std::string> expected = {
      "auto_check",
      "build",
      "channel",
      "consecutive_failures",
      "enabled",
      "install_id",
      "last_check_epoch",
      "last_error",
      "last_result",
      "manifest_setup_url",
      "manifest_sha256",
      "manifest_artifact_role",
      "manifest_build",
      "manifest_size",
      "manifest_version",
      "mandatory",
      "mandatory_deadline",
      "mandatory_reason",
      "next_check_epoch",
      "notes_url",
      "retry_after",
      "skipped_version",
      "skip_until_epoch",
      "state",
      "version",
  };
  std::set<std::string> actual;
  for (auto it = s.begin(); it != s.end(); ++it) actual.insert(it.key());
  check(actual == expected, "snapshot: status_json 字段集合与契约一致");
}

// 状态名 ↔ 枚举往返（持久化字符串的稳定性）；下载时代旧名不再解析。
void test_state_names() {
  for (auto st : {xiaotu::UpdateState::kIdle, xiaotu::UpdateState::kChecking,
                  xiaotu::UpdateState::kUpdateAvailable, xiaotu::UpdateState::kFailed}) {
    xiaotu::UpdateState back{};
    check(xiaotu::update_state_from_name(xiaotu::update_state_name(st), back) && back == st,
          "names: 状态名往返一致");
  }
  xiaotu::UpdateState junk{};
  check(!xiaotu::update_state_from_name("WHATEVER", junk), "names: 非法状态名被拒");
  check(!xiaotu::update_state_from_name("DOWNLOADING", junk),
        "names: 下载时代旧名 DOWNLOADING 不再解析（load 特判收敛）");
  check(!xiaotu::update_state_from_name("DONE", junk), "names: 旧名 DONE 不再解析");
  check(!xiaotu::update_state_from_name("INSTALLING", junk), "names: 旧名 INSTALLING 不再解析");
}

}  // namespace

int main() {
  test_check_happy_path();
  test_manifest_sha_change_reflected();
  test_backoff_and_manual_check();
  test_stale_manifest_cleared_on_load();
  test_legacy_state_file_convergence();
  test_skip_flow();
  test_configure_and_options();
  test_mandatory_result_code();
  test_skip_version_arbitrary();
  test_jitter_and_first_delay();
  test_invalidate_schedule();
  test_status_json_field_snapshot();
  test_state_names();

  if (failures == 0) {
    std::cout << "update_engine_smoke: all checks passed" << std::endl;
  }
  return failures == 0 ? 0 : 1;
}
