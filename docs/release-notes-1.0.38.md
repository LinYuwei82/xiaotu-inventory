## 小兔进销存 1.0.38

> **重要：1.0.36 / 1.0.37 用户需要手动安装一次 1.0.38**
>
> - **原因**：1.0.36 和 1.0.37 的安装包里带的都是 relayup 0.3.2。它在安装目录含中文等非 ASCII 字符时，替换完成后拉起新壳会失败并自动回滚，表现为「点安装后窗口消失、版本没变」。修好的更新器要等更新落地后才生效，所以这一步无法靠自动更新跨过去。
> - **手动步骤**：
>   1. 退出小兔进销存（任务管理器确认没有 `xiaotu-shell.exe` / `xiaotu-server.exe`）；
>   2. 运行 `xiaotu-1.0.38-win64-setup.exe`；绿色版解压 `xiaotu-1.0.38-win64-portable.zip` 覆盖程序目录；
>   3. 启动后在「系统 → 关于」确认版本 `1.0.38`、构建号 `35`。数据目录不变，无需迁移数据。
> - **升级后是否还需要手动处理**：不需要。从 1.0.38 起更新由 relayup 0.3.3 执行，之后都可以自动更新；即使再遇到更新失败，壳侧看门狗会重新打开程序并弹窗引导，不会只剩一个消失的窗口。

### 本次更新

- **relayup 0.3.3**：修复非 ASCII 安装路径下更新器拉起新壳失败的问题（路径与命令行统一走宽字符，失败时记录 Win32 错误码）。默认安装目录 `%LOCALAPPDATA%\Programs\小兔进销存` 不再受影响。
- **壳侧看门狗兜底**：交接更新前落 `update-handoff.json`，并拉起独立看门狗。若更新器替换后迟迟没有壳进程稳定运行，看门狗会用本机 exe 重新打开程序并带 `--update-failed-guide`；界面弹出「更新未完成」提示，写明当前/目标版本、数据不受影响和手动安装步骤。更新成功时看门狗静默退出，不影响正常启动。
- 没有面向用户的功能变更；数据库 schema 未改动，1.0.38 与 1.0.36、1.0.37 可共用同一数据目录。

### 受影响范围

| 当前版本 | 能否自动升到 1.0.38 | 建议动作 |
| --- | --- | --- |
| 1.0.35 及更早 | 旧路径，行为不稳定 | 直接手动安装 1.0.38 |
| 1.0.36 | 否（内置 relayup 0.3.2） | 手动安装一次 1.0.38 |
| 1.0.37 | 否（内置 relayup 0.3.2） | 手动安装一次 1.0.38 |
| 1.0.38 及以后 | 是（0.3.3 + 看门狗） | 无需手动处理 |

> 为避免 1.0.36 / 1.0.37 用户被反复引导到必然失败的更新，壳清单与两条 relayup feed 在迁移期内保持 1.0.36；待旧版本用户完成手动安装后，再把 feed 切到 1.0.38。

### 构建与分发

- Windows 更新到 1.0.38，构建号 `35`（tag `v1.0.38+35`）。
- 本次仅发布 Windows；macOS 仍为 1.0.35。
- Windows 安装包与绿色包仍为未签名分发。SmartScreen 的「已保护你的电脑」是没有代码签名证书导致的预期提示，不是病毒或更新器故障，选择「更多信息 → 仍要运行」即可。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.38-win64-setup.exe` | Inno Setup 安装包（推荐） |
| Windows | `xiaotu-1.0.38-win64-portable.zip` | 绿色版 |
| Windows | `xiaotu-shell-1.0.38-win64.exe` | 壳单文件更新产物（安装版 relayup） |
| Windows | `xiaotu-shell-1.0.38-win64-tree.zip` | 壳整树更新产物（绿色版 relayup） |

### 校验

```bash
# SHA256 见线上清单 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳更新清单：/updates/stable/shell/manifest.json
# relayup feed：/updates/stable/shell-relayup/manifest.json、/updates/stable/shell-relayup-tree/manifest.json
```

### 回退到 1.0.36

1. 退出小兔进销存，先复制一份数据目录备份。
2. 获取 1.0.36 安装包：
   - OSS：`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.36-win64-setup.exe`、`https://dl.xiaotu.online/xiaotu/xiaotu-1.0.36-win64-portable.zip`
   - GitHub Release：`https://github.com/LinYuwei82/xiaotu-inventory/releases/tag/v1.0.36+33`
3. 覆盖安装后确认 `/api/health` 的 `version=1.0.36`、`build=33`。
4. 壳清单/feed 回退：运行 `Shell feed rollback` 工作流，`version=1.0.36`、`build=33`。

### 升级说明

- 手动安装 1.0.38 后，应用内「检查更新」即可恢复正常自动更新。
- 如果更新失败，会看到「小兔进销存 - 更新未完成」弹窗，按提示退出后重新运行安装包即可；数据和账套不受影响。
- 如果更新入口报 `RELAYUP_UNAVAILABLE`，说明安装包缺少 relayup 组件或签名配置不完整，请重新下载完整安装包。

### 系统要求

- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
- macOS 13 及以上（Apple Silicon，当前发布版本仍为 1.0.35）
