## 小兔进销存 1.0.39

> **重要：安装版这一版会完整安装一次并重启，这是正常更新，不是故障**
>
> - 从 1.0.39 起，安装版（用 setup 安装的用户）更新时运行的是完整安装包：壳与 server 一起更新。
> - 更新过程中程序会退出、静默安装、自动重新启动一次；桌面/开始菜单快捷方式、卸载项、数据目录与账套都不变。
> - 为什么要改：此前安装版只替换壳（`xiaotu-shell.exe`），server 一直停在旧版，服务端的业务修复到不了安装版用户。
> - 绿色版仍是整树替换，不会出现安装窗口；遇到失败时仍会回到「打开更新包目录手动覆盖」的引导。

### 本次更新

- **安装版更新改为完整安装（Inno 全量）**：一次更新同时升级壳与 server；此后每个版本照常自动更新。安装版更新完成前请勿手动结束安装进程。
- **修复绿色版整树更新失败**：壳侧看门狗不再把安装目录当作工作目录，整树 rename 不会再被自己阻塞（1.0.38 绿色版若遇到「同卷 rename 失败」，本版修复）。
- **发布与诊断改进（不面向用户）**：缺 relayup 组件时直接拒绝出包；`/api/diagnostics` 增加 relayup 构建与安装状态；Windows 构建脚本收敛为单次 configure。
- 没有业务功能与数据库 schema 变更；数据目录与账套不受影响，1.0.39 可与 1.0.36–1.0.38 共用同一数据目录。

### 受影响范围

| 当前版本 | 升级到 1.0.39 的方式 |
| --- | --- |
| 1.0.38（安装版） | 自动更新；会完整安装一次并重启（正常） |
| 1.0.38（绿色版） | 自动整树更新 |
| 1.0.36 / 1.0.37 | 若仍未升级，建议手动安装一次 1.0.39（内置 relayup 0.3.2 在非 ASCII 安装路径下自动更新可能失败） |
| 1.0.35 及更早 | 手动安装 1.0.39 |

### 构建与分发

- Windows 更新到 1.0.39，构建号 `36`（tag `v1.0.39+36`）；本次仅发布 Windows，macOS 仍为 1.0.35。
- 壳更新清单（`/updates/stable/shell/manifest.json`）本版同时提供 `setup`（安装版，Inno 全量）与 `shell-tree`（绿色版，relayup 整树）。
- Windows 安装包与绿色包仍为未签名分发。SmartScreen 的「已保护你的电脑」是没有代码签名证书导致的预期提示，不是病毒或更新器故障，选择「更多信息 → 仍要运行」即可。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.39-win64-setup.exe` | Inno Setup 安装包（推荐） |
| Windows | `xiaotu-1.0.39-win64-portable.zip` | 绿色版 |
| Windows | `xiaotu-shell-1.0.39-win64-tree.zip` | 壳整树更新产物（绿色版 relayup） |

### 校验

```bash
# SHA256 见线上清单的 platforms.windows.artifacts.*.sha256
# 主清单：https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳清单：https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json
# relayup feed：/updates/stable/shell-relayup-tree/manifest.json
```

### 观察期安排（替代原 1.0.38 迁移计划）

- 原「1.0.38 发布后先把壳 feed 压回 1.0.36，等旧用户手动迁移后再切到 1.0.38」的计划**已失效**：线上三条壳清单/feed 自 2026-12-01 起就是 1.0.38/35。以 1.0.39 为新基线观察。
- 安装版：以 Inno 安装完成、新版本成功启动为准（`update-launch.json`、`logs/update-setup.log`、新进程 `/api/health` 的版本/构建号）。
- 绿色版：以 relayup journal `committed` + `health_passed=true` 为准。
- 观察窗口 ≥30 天且覆盖至少 1 个后续版本；指标与看数位置见 `docs/relayup-1.0.38-发版清单.md`（已改写为 1.0.39 观察期安排）。

### 升级说明

- 安装版更新时窗口会关闭、短暂无界面、然后自动重开，这是完整安装的正常过程，不要手动结束安装程序或断电。
- 如果更新失败，会看到「小兔进销存 - 更新未完成」弹窗，按提示重新运行安装包即可；数据和账套不受影响。
- 如果更新入口报 `RELAYUP_UNAVAILABLE`（绿色版），说明安装目录缺少 relayup 组件或签名配置不完整，请重新下载完整绿色包。

### 系统要求

- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
- macOS 13 及以上（当前发布版本仍为 1.0.35）
