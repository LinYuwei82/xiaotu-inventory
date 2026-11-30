## 小兔进销存 1.0.33

### 本次更新

- Windows 安装包与绿色包开始包含 relayup 更新器与 helper（`relayup\` 子目录），为后续切换做准备。
- 新增 `[update] engine` 配置，默认 `legacy`，仍走原有更新机制；只有显式配置为 `relayup`（或联调时设置 `XIAOTU_UPDATE_ENGINE=relayup`）才会启用新更新路径。
- 发布流水线同时生成旧格式清单和 relayup 清单。旧更新器安装 1.0.33 后，新版本已带 relayup 组件，可继续从新清单拉取后续版本。
- relayup 路径包含停接单、WAL checkpoint、更新前备份、启动探针和数据库回滚；本次默认不启用，不影响现有更新行为。

### 构建与分发

- Windows 与 macOS 同步更新到 1.0.33，构建号 `29`。
- macOS 安装包使用 Developer ID 签名并完成公证；Windows 安装包仍为未签名分发，首次运行可能出现 SmartScreen 提示。
- Windows 包内已含 relayup 组件，但默认关闭；开启方式见安装目录 `config.toml.example` 的 `[update] engine` 说明。

> 本版是“埋进去但不开”：默认行为与 1.0.32 一致。切换默认更新路径在后续版本进行。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.33-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.33-win64-portable.zip` | 绿色版 |
| macOS | `xiaotu-1.0.33-macos-arm64.dmg` | Apple Silicon，已签名并公证 |

### 校验

```bash
# SHA256 见线上清单 platforms.macos.artifacts.dmg.sha256
# 以及 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
```

### 升级说明

- 1.0.26 及更新的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。
- macOS 用户可在应用内「检查更新」获取 1.0.33；也可直接下载上方 dmg 覆盖安装。
- Windows 安装包尚未启用 Authenticode 签名，首次运行仍可能出现 SmartScreen 提示，选择「更多信息 → 仍要运行」即可。

### 系统要求

- macOS 13 及以上（Apple Silicon）
- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
