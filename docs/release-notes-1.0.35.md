## 小兔进销存 1.0.35

### 本次更新

- **服务端更新只保留 relayup 一条路径**：删除旧的就地替换脚本（原 `stage_update_package` / `schedule_update_replace` 及生成的 `apply-update.cmd` / `.sh`），`POST /api/update/install` 固定调用随包分发的 relayup。
- 停服 drain、WAL checkpoint、更新前备份与更新意图标记均保留，仍是 relayup 依赖的交接契约；失败时由 relayup 回滚二进制，旧版本按意图标记用更新前备份恢复数据库。
- **移除就地回退开关**：`[update] engine` 配置项、`XIAOTU_UPDATE_ENGINE` 环境变量与 `GET /api/update/status` 的 `engine` 字段已删除，不再保留“能写但没作用”的开关。
- 如果 1.0.34 曾在 `<数据目录>/config.toml` 写过 `[update] engine = "legacy"`，1.0.35 **会识别并忽略该键，同时在 `logs/app.log` 写一条告警**，不会导致启动失败；建议升级后从配置中删除该行（后续版本将移除兼容）。

> 本版起不再支持在应用内就地切回旧更新引擎。需要回到旧路径时，只能重装 1.0.34，步骤见下方「回退到 1.0.34」。

### 构建与分发

- Windows 与 macOS 同步更新到 1.0.35，构建号 `32`。
- 构建号 `31`（tag `v1.0.35+31`，指向 `919ba65`）为未发布候选：未创建 Release、未上传更新清单；最终发布构建为 `32`（tag `v1.0.35+32`，指向 `4c9b636`），`v1.0.35+31` 标签已删除。
- macOS 安装包使用 Developer ID 签名并完成公证。
- Windows 安装包与绿色包仍为**未签名分发**。首次运行安装包或绿色包时，SmartScreen 可能提示「已保护你的电脑」；这是没有购买 Windows 代码签名证书导致的预期提示，**不是病毒或更新器故障**。选择「更多信息 → 仍要运行」即可。
- 更新清单继续强制校验 Ed25519 签名；`WinVerifyTrust` 只记录签名状态，不阻断更新。
- 1.0.35 未改动数据库 schema（仍为 v40），1.0.35 与 1.0.34 可共用同一数据目录。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.35-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.35-win64-portable.zip` | 绿色版 |
| macOS | `xiaotu-1.0.35-macos-arm64.dmg` | Apple Silicon，已签名并公证 |

### 校验

```bash
# SHA256 见线上清单 platforms.macos.artifacts.dmg.sha256
# 以及 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
```

### 回退到 1.0.34

1. 停止正在运行的 `xiaotu-server`（或退出小兔进销存应用），先复制一份数据目录备份。
2. 从以下任一位置获取 1.0.34 安装包：
   - OSS：`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.34-win64-setup.exe`、`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.34-win64-portable.zip`、`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.34-macos-arm64.dmg`
   - GitHub Release：`https://github.com/LinYuwei82/xiaotu-inventory/releases/tag/v1.0.34+30`
   - Gitee Release：`https://gitee.com/lin-yuwei168/xiaotu-inventory/releases/tag/v1.0.34+30`
3. Windows：运行 `xiaotu-1.0.34-win64-setup.exe` 覆盖安装；绿色版则用 `xiaotu-1.0.34-win64-portable.zip` 覆盖程序文件。
4. macOS：下载 `xiaotu-1.0.34-macos-arm64.dmg`，打开后把「小兔进销存」拖入「应用程序」覆盖安装。
5. 如数据目录下的 `config.toml` 仍有 `[update] engine` 行，1.0.34 可正常识别；确认启动后 `/api/health` 的 `version` 为 `1.0.34`、`build` 为 `30`。
6. 1.0.35 已完成过更新时，若需回到更新前数据，可使用 `<数据目录>/backups/` 下的 `pre-update-30-to-32` 备份；普通手动回退不需要恢复数据库。

> 回退只针对需要旧更新引擎的现场。若只是日常升级失败，relayup 会自动回滚二进制并恢复数据库，不需要手工重装。

### 升级说明

- 1.0.26 及更新的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。
- macOS 用户可在应用内「检查更新」获取 1.0.35；也可直接下载上方 dmg 覆盖安装。
- 如果更新入口报 `RELAYUP_UNAVAILABLE`，说明安装包缺少 relayup 组件或签名配置不完整；请重新下载完整安装包，或按上方步骤回退到 1.0.34。

### 系统要求

- macOS 13 及以上（Apple Silicon）
- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
