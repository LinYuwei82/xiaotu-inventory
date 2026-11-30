## 小兔进销存 1.0.32

### 本次更新

- 修复 chunked 请求体可绕过 5 MB 上限的问题，未登录请求不再能靠超大请求体耗尽服务端内存。
- 修复 Windows 中文用户名下备份路径编码错误导致的备份失败。
- 修复成本调整单编辑保存时表头仓库为空、触发外键失败的问题。
- 修复 NET 成本口径下，含税采购入库/退货被成本核对误报差异的问题。
- 修复每日备份失败后残留半截文件、导致当天不再重试的问题。
- 修复已设置本机口令后仍可通过“跳过”重新关闭口令门禁的问题。
- 修复未登录请求也会写入导出审计日志的问题。
- 更新替换改为先写临时文件再原子改名，复制中断不再留下半截程序。
- `--set-password` 纳入单实例锁，运行中的实例存在时不再并发写库。
- 打开高于当前程序版本的数据库时明确拒绝，避免降级运行破坏数据。
- 实例锁句柄增加不继承标记，降低更新崩溃窗口内新进程抢锁失败的风险（加固）。

### 构建与分发

- Windows 与 macOS 同步更新到 1.0.32，构建号 `28`。
- macOS 安装包使用 Developer ID 签名并完成公证；Windows 安装包仍为未签名分发，首次运行可能出现 SmartScreen 提示。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.32-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.32-win64-portable.zip` | 绿色版 |
| macOS | `xiaotu-1.0.32-macos-arm64.dmg` | Apple Silicon，已签名并公证 |

### 校验

```bash
# SHA256 见线上清单 platforms.macos.artifacts.dmg.sha256
# 以及 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
```

### 升级说明

- 1.0.26 及更新的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。1.0.25 及更早版本的壳存在应用内更新缺陷，请先从下载页手动安装一次本版本。
- macOS 用户可在应用内「检查更新」获取 1.0.32；也可直接下载上方 dmg 覆盖安装。
- Windows 安装包尚未启用 Authenticode 签名，首次运行仍可能出现 SmartScreen 提示，选择「更多信息 → 仍要运行」即可。

### 系统要求

- macOS 13 及以上（Apple Silicon）
- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
