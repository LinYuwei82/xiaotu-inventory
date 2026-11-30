## 小兔进销存 1.0.34

### 本次更新

- **服务端自动更新默认切到 relayup**：`POST /api/update/install` 不再需要显式编译开关或配置项，默认使用随包分发的 relayup 更新器。
- relayup 路径会在替换前停接单、等待在途请求归零、执行 WAL checkpoint、生成更新前备份，再由新版本执行真实业务探针；探针失败或超时由 relayup 回滚二进制，旧版本用备份恢复数据库。
- **保留退回旧路径的开关**：在 `<数据目录>/config.toml` 写入 `[update] engine = "legacy"` 并重启即可切回旧的替换脚本，不需要重装。Windows 默认数据目录是 `%LOCALAPPDATA%\com.simem.xiaotu`；临时联调也可用环境变量 `XIAOTU_UPDATE_ENGINE=legacy`。
- 更新状态接口新增 `engine` 字段，现场可直接确认当前生效的是 `relayup` 还是 `legacy`。
- Windows 构建默认开启 relayup：`XIAOTU_WITH_RELAYUP` 在 Windows 上默认 `ON`，并自动查找仓库同级的 `../relayup`；发布脚本只传源码目录，不再要求显式打开编译开关。

> 适用范围：本次切换的是服务端 `/api/update/install`（网络版/服务端自动更新）。Windows 桌面壳自带的更新桥不在本次切换范围，行为与 1.0.33 一致。

### 构建与分发

- Windows 与 macOS 同步更新到 1.0.34，构建号 `30`。
- macOS 安装包使用 Developer ID 签名并完成公证。
- Windows 安装包与绿色包仍为**未签名分发**。首次运行安装包或绿色包时，SmartScreen 可能提示「已保护你的电脑」；这是没有购买 Windows 代码签名证书导致的预期提示，**不是病毒或更新器故障**。选择「更多信息 → 仍要运行」即可。
- 更新清单继续强制校验 Ed25519 签名；`WinVerifyTrust` 只记录签名状态，不阻断更新。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.34-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.34-win64-portable.zip` | 绿色版 |
| macOS | `xiaotu-1.0.34-macos-arm64.dmg` | Apple Silicon，已签名并公证 |

### 校验

```bash
# SHA256 见线上清单 platforms.macos.artifacts.dmg.sha256
# 以及 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
```

### 升级说明

- 1.0.26 及更新的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。
- macOS 用户可在应用内「检查更新」获取 1.0.34；也可直接下载上方 dmg 覆盖安装。
- 如果 relayup 组件缺失或更新入口报 `RELAYUP_UNAVAILABLE`，按上面的回退开关切到 `legacy` 后重启，再联系维护人员补齐安装包。

### 系统要求

- macOS 13 及以上（Apple Silicon）
- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
