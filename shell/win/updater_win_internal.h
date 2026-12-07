#pragma once

// updater_win 内部翻译单元共享的完整 Impl 定义；不供 shell/win 之外使用。

#include <cstdint>
#include <memory>
#include <string>

#include "shell_relayup.h"
#include "update_downloader.h"
#include "updater_win.h"
#include "xiaotu/update_engine.h"

namespace xiaotu::updater {

struct UpdaterWin::Impl : xiaotu::ITransport, xiaotu::IClock, xiaotu::IStore {
  std::unique_ptr<xiaotu::UpdateEngine> engine;
  // 壳专属 relayup 源：安装版与绿色版都在 file 模式只替换 xiaotu-shell.exe；
  // 配置不可用（未链接 relayup / 更新器缺失 / 无公钥）时回落 Inno / 绿色包通道。
  xiaotu::shell::ShellRelayupConfig relayup_cfg;
  bool relayup_ok = false;
  // Windows 产物选择偏好：按安装版/绿色版形态与 relayup 可用性算好，
  // 每次 check() 透传给引擎（引擎不持有安装通道语义）。
  xiaotu::ArtifactPrefs artifact_prefs;
  // 壳自管下载执行体：引擎收缩后下载-校验编排归壳（见 update_downloader.h）。
  ShellDownloader downloader;

  static std::wstring statusPath();

  // ITransport::fetch —— 拉清单；错误串沿用旧壳 "CODE:detail" 口径
  bool fetch(const std::string& url, std::string& body, std::string& err) override {
    std::string code, detail;
    if (winhttp_get(url, body, code, detail)) return true;
    err = code + (detail.empty() ? "" : ":" + detail);
    return false;
  }

  // IClock::now_epoch
  std::int64_t now_epoch() const override;

  // IStore：读写 updater_win.json，并一次性迁移旧下载字段。
  bool load(std::string& out_json, std::string& err) override;
  bool save(const std::string& json, std::string& err) override;
};

}  // namespace xiaotu::updater
