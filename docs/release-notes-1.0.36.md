## 小兔进销存 1.0.36

### 本次更新

- **Windows 桌面壳自动更新切换到 relayup**：壳不再依赖 Inno 安装包整包重装，而是由随包分发的 relayup 直接替换程序。
  - 安装版：`file` 模式，只替换 `xiaotu-shell.exe`，用户数据与安装目录其它文件保持不动。
  - 绿色版：`archive` 模式，整树替换程序目录（根目录即程序内容），用户数据目录不受影响。
- **就绪门槛与自动回滚**：新壳启动后必须完成 WebView2 页面导航才调用 `report_update_ready`；超时或导航失败会调用 `report_update_failure`，由 relayup 回滚到旧版本，避免“换了壳打不开”。
- **修复整树备份目录持续累积**：`keep_backups=1` 现在会收敛历史事务目录（` .relayup-xiaotu-shell-*`），更新进行中只清理过期目录，不再每更一次多留一份。
- **修复绿色版被误判为安装版**：同时存在正式安装和绿色包时，按卸载键 `InstallLocation` 与当前 exe 目录是否一致来判断；绿色包运行不会再被当成安装版而走错更新通道。
- 更新清单继续强制 Ed25519 签名校验；`WinVerifyTrust` 只记录签名状态，不阻断更新。

### 构建与分发

- Windows 更新到 1.0.36，构建号 `33`（tag `v1.0.36+33`）。
- 本次仅发布 Windows：macOS 仍为 1.0.35，本版没有 macOS 侧变更。
- Windows 安装包与绿色包仍为**未签名分发**。首次运行安装包或绿色包时，SmartScreen 可能提示「已保护你的电脑」；这是没有购买 Windows 代码签名证书导致的预期提示，**不是病毒或更新器故障**。选择「更多信息 → 仍要运行」即可。
- 本版未改动数据库 schema，1.0.36 与 1.0.35、1.0.34 可共用同一数据目录。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.36-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.36-win64-portable.zip` | 绿色版 |
| Windows | `xiaotu-shell-1.0.36-win64.exe` | 壳单文件更新产物（安装版 relayup） |
| Windows | `xiaotu-shell-1.0.36-win64-tree.zip` | 壳整树更新产物（绿色版 relayup） |

### 校验

```bash
# SHA256 见线上清单 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳更新清单：/updates/stable/shell/manifest.json
# relayup feed：/updates/stable/shell-relayup/manifest.json、/updates/stable/shell-relayup-tree/manifest.json
```

### 回退到 1.0.35

1. 退出小兔进销存应用，先复制一份数据目录备份。
2. 获取 1.0.35 安装包：
   - OSS：`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.35-win64-setup.exe`、`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.35-win64-portable.zip`
   - GitHub Release：`https://github.com/LinYuwei82/xiaotu-inventory/releases/tag/v1.0.35+32`
   - Gitee Release：`https://gitee.com/lin-yuwei168/xiaotu-inventory/releases/tag/v1.0.35+32`
3. 运行 `xiaotu-1.0.35-win64-setup.exe` 覆盖安装；绿色版则用 `xiaotu-1.0.35-win64-portable.zip` 覆盖程序文件。
4. 确认启动后 `/api/health` 的 `version` 为 `1.0.35`、`build` 为 `32`。

> 日常升级失败不需要手工回退：relayup 会回滚二进制；若已提交更新，旧版本会按更新意图用更新前备份恢复数据库。

### 升级说明

- 1.0.26 及更新的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。
- 绿色版用户升级后程序目录会被整树替换，数据目录与配置不受影响。
- 如果更新入口报 `RELAYUP_UNAVAILABLE`，说明安装包缺少 relayup 组件或签名配置不完整；请重新下载完整安装包。

### 系统要求

- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
- macOS 13 及以上（Apple Silicon，当前发布版本仍为 1.0.35）
