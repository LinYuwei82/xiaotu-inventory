## 小兔进销存 1.0.37

### 本次更新

- 本版**没有面向用户的功能变更**，版本号与构建号递增（构建号 `34`）用于打通 relayup 自动更新链路：1.0.36 是第一个内置 relayup 的 Windows 壳，1.0.37 是它实际拉取的第一个更新目标。
- 更新接管关系：**1.0.35 → 1.0.36 仍走旧更新路径**；**从 1.0.36 起由 relayup 接管**，因此 **1.0.36 → 1.0.37 是第一个真正由 relayup 执行的更新**。
- Windows 壳更新规则与 1.0.36 一致：安装版走 `file` 模式只替换 `xiaotu-shell.exe`，绿色版走 `archive` 模式整树替换程序目录；就绪门槛（WebView2 导航成功才提交）、Ed25519 清单签名校验、失败自动回滚均不变。
- 数据库 schema 未改动，1.0.37 与 1.0.36、1.0.35 可共用同一数据目录。

### 构建与分发

- Windows 更新到 1.0.37，构建号 `34`（tag `v1.0.37+34`）。
- 本次仅发布 Windows：macOS 仍为 1.0.35，本版没有 macOS 侧变更。
- Windows 安装包与绿色包仍为**未签名分发**。SmartScreen 的「已保护你的电脑」是没有代码签名证书导致的预期提示，**不是病毒或更新器故障**，选择「更多信息 → 仍要运行」即可。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.37-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.37-win64-portable.zip` | 绿色版 |
| Windows | `xiaotu-shell-1.0.37-win64.exe` | 壳单文件更新产物（安装版 relayup） |
| Windows | `xiaotu-shell-1.0.37-win64-tree.zip` | 壳整树更新产物（绿色版 relayup） |

### 校验

```bash
# SHA256 见线上清单 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳更新清单：/updates/stable/shell/manifest.json
# relayup feed：/updates/stable/shell-relayup/manifest.json、/updates/stable/shell-relayup-tree/manifest.json
```

### 回退到 1.0.36

1. 退出小兔进销存应用，先复制一份数据目录备份。
2. 获取 1.0.36 安装包：
   - OSS：`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.36-win64-setup.exe`、`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.36-win64-portable.zip`
   - GitHub Release：`https://github.com/LinYuwei82/xiaotu-inventory/releases/tag/v1.0.36+33`
   - Gitee Release：`https://gitee.com/lin-yuwei168/xiaotu-inventory/releases/tag/v1.0.36+33`
3. 运行 `xiaotu-1.0.36-win64-setup.exe` 覆盖安装；绿色版则用 `xiaotu-1.0.36-win64-portable.zip` 覆盖程序文件。
4. 确认启动后 `/api/health` 的 `version` 为 `1.0.36`、`build` 为 `33`。

> 日常升级失败不需要手工回退：relayup 会回滚二进制；若已提交更新，旧版本会按更新意图用更新前备份恢复数据库。

### 升级说明

- 1.0.36 用户：应用内「检查更新」→「安装更新」将由 relayup 直接替换壳并自动重启；升级前请先备份。
- 1.0.35 及更早用户：升级到本版仍走旧路径；升级落地后，从下一版开始由 relayup 接管。
- 如果更新入口报 `RELAYUP_UNAVAILABLE`，说明安装包缺少 relayup 组件或签名配置不完整；请重新下载完整安装包。

### 系统要求

- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
- macOS 13 及以上（Apple Silicon，当前发布版本仍为 1.0.35）
