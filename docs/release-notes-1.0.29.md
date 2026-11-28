## 小兔进销存 1.0.29

### 本次更新（Windows 导出按钮修复）

- **修复「下载模板 / 导出 Excel / 导出 CSV」报 `Unable to call method on non-function.`**：Windows 壳的 WebView2 宿主对象补齐 IDispatch 语义——读取方法成员时返回可调用的绑定对象，并补充 ITypeInfo 类型信息；三个按钮恢复弹出「另存为」并正确写出文件。
- 修复同一原因导致的误弹「打开」对话框（读取 `openFile` 成员时被直接执行）。
- 更新面板的 `statusJson`、`checkNow`、`installUpdate` 等同源调用一并恢复，返回值可正常取回。
- 导入时的文件选择（`openFile`）恢复正常，不再抛错。

### 构建与分发

- 版本统一升到 1.0.29，构建号 `25`；本次功能变更仅涉及 Windows 壳，macOS 产物同版本重建。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| macOS（Apple Silicon） | `xiaotu-1.0.29-macos-arm64.dmg` | Developer ID 签名 + 公证，`.app` 与 DMG 均已 staple |
| Windows | `xiaotu-1.0.29-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.29-win64-portable.zip` | 绿色版 |

### 校验

```bash
shasum -a 256 xiaotu-1.0.29-macos-arm64.dmg
# 期望：见 stable/manifest.json 的 platforms.macos.artifacts.dmg.sha256
```

### 升级说明

- 1.0.28 及更早的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。
- Windows 安装包尚未启用 Authenticode 签名，首次运行仍可能出现 SmartScreen 提示，选择「更多信息 → 仍要运行」即可。

### 系统要求

- macOS 13 及以上（Apple Silicon）
- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
