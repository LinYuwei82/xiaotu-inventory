## 小兔进销存 1.0.40

> **重要：Windows 安装版这一版仍会完整安装一次并重启；macOS 用户会从 1.0.35 一次性升级到 1.0.40。两者都是正常更新，不是故障**
>
> - Windows 全量发布从本版起统一使用 full 模式：壳清单同时提供 `setup`（安装版，Inno 全量，壳与 server 一起更新）与 `shell-tree`（绿色版整树），**不再下发单文件 `shell`**。
> - macOS 此前停留在 1.0.35；本版直接跨到 1.0.40，只走一次 Sparkle 升级、一次公证与验收，数据目录与账套原样保留。
> - 两个平台本版都没有业务功能与数据库 schema 变更（schema 仍为 v40）。

### 本次更新

- **Windows：壳更新链路完成切换**。全量发布统一为 `setup + shell-tree`；安装版用户更新后 server 与壳同为新版本，服务端修复不再滞后。本版业务功能与 1.0.39 一致，构建号 `37`。
- **macOS：从 1.0.35 跨版本升级到 1.0.40**。包含 1.0.36–1.0.39 期间 macOS 可见的变更（`/api/diagnostics` 增加 relayup 诊断信息、更新错误码细分），不含业务逻辑与数据库变更。
- **升级路径已实测**：用 1.0.35 真实账套副本走完整 Sparkle 检测→验签→下载→替换→重启，升级后 `schema`、表行数、关键业务表内容、索引与备份文件逐项一致。
- 没有数据库迁移；1.0.35 的数据目录可直接被 1.0.40 打开，旧配置键保持兼容。

### 受影响范围

| 当前版本 | 升级到 1.0.40 的方式 |
| --- | --- |
| Windows 1.0.39（安装版） | 自动更新；会完整安装一次并重启（正常） |
| Windows 1.0.39（绿色版） | 自动整树更新 |
| Windows 1.0.38 及更早 | 建议手动安装一次 1.0.40 |
| macOS 1.0.35 | Sparkle 自动升级；只升级一次，无需先装中间版本 |
| macOS 更早版本 | 手动安装 1.0.40 |

### 构建与分发

- Windows 1.0.40，构建号 `37`（tag `v1.0.40+37`）；macOS 同 build `37`。
- 壳清单（`/updates/stable/shell/manifest.json`）为 `setup` + `shell-tree`，不含 `shell`；两条 relayup feed 同步为 1.0.40/37。
- macOS 包使用 Developer ID 签名、已公证并注入 staple，可直接分发。
- Windows 安装包与绿色包仍为未签名分发。SmartScreen 的「已保护你的电脑」是没有代码签名证书导致的预期提示，不是病毒或更新器故障，选择「更多信息 → 仍要运行」即可。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.40-win64-setup.exe` | Inno Setup 安装包（推荐） |
| Windows | `xiaotu-1.0.40-win64-portable.zip` | 绿色版 |
| Windows | `xiaotu-shell-1.0.40-win64-tree.zip` | 壳整树更新产物（绿色版 relayup） |
| macOS | `xiaotu-1.0.40-macos-arm64.dmg` | Apple Silicon，已签名与公证 |

### 校验

```bash
# Windows SHA256 见线上清单 platforms.windows.artifacts.*.sha256
# 主清单：https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳清单：https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json
# macOS：https://dl.xiaotu.online/xiaotu/updates/stable/appcast.xml
# macOS dmg SHA256：f23c1da514bc8dbe97cd3f8581811a407d4405b45ecc48e247197d1ac05b8a14
```

### 观察期安排

- **Windows**：全量发布，观察窗口 ≥30 天并覆盖至少 1 个后续版本。安装版以 Inno 安装完成、新进程 `/api/health` 版本与构建号为准；绿色版以 relayup journal `committed` + `health_passed=true` 为准。
- **macOS**：小流量推进 1% → 10% → 50% → 100%，每档观察 Sparkle 下载与启动情况；回滚时保留 1.0.35 的 dmg 与 appcast 作为依据（Sparkle 不自动降级，必要时引导重装）。
- 任一平台出现回滚或错误码集中出现，立即停止继续放量并排查。

### 升级说明

- Windows 安装版更新时窗口会关闭、短暂无界面、然后自动重开，这是完整安装的正常过程，不要手动结束安装程序或断电。
- macOS 升级完成后应用会自动重启一次；1.0.35 的账套、备份与配置保持不变。
- 如果更新失败，Windows 会看到「小兔进销存 - 更新未完成」弹窗，按提示重新运行安装包即可；数据和账套不受影响。

### 系统要求

- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
- macOS 13 及以上（Apple Silicon）
