## 小兔进销存 1.0.31

### 本次更新（维护性发布）

- 本次为**维护性发布**：业务功能与 1.0.30 保持一致，未包含功能性改动。
- 重新构建并同步发布 Windows 与 macOS 安装包，构建号更新为 `27`。
- 用于刷新分发产物与在线更新清单，并复核两平台打包、签名与更新链路。

### 构建与分发

- Windows 与 macOS 同步更新到 1.0.31，构建号 `27`；功能、界面与数据口径与 1.0.30 相同。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.31-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.31-win64-portable.zip` | 绿色版 |
| macOS | `xiaotu-1.0.31-macos-arm64.dmg` | Apple Silicon，已签名并公证 |

### 校验

```bash
# SHA256 见线上清单 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
```

### 升级说明

- 1.0.30 及更早的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。
- macOS 用户可在应用内「检查更新」获取 1.0.31；也可直接下载上方 dmg 覆盖安装。
- Windows 安装包尚未启用 Authenticode 签名，首次运行仍可能出现 SmartScreen 提示，选择「更多信息 → 仍要运行」即可。

### 系统要求

- macOS 13 及以上（Apple Silicon）
- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
