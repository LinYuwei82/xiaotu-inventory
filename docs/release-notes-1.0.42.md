## 小兔进销存 1.0.42

> **本版只有 Windows 产物；macOS 段保持线上 1.0.41 / build 38 不变。**

### 本次更新

- **更新器架构重构（引擎瘦身）**：自动更新编排收敛为「引擎负责检测与状态，平台负责下载与安装」：
  - 下载编排移交桌面壳内下载器（`update_downloader`），引擎不再承担下载流水线；
  - 安装通道分流由壳内 `run_install_flow` 承担，安装通道偏好从引擎配置下沉到壳配置。
- **行为差异（预期内）**：
  - relayup 整树通道不再显示壳内后台下载进度行（下载由 relayup 自身完成）；
  - relayup 交接预检失败时改为提示手动更新，不再自动回落下载。
- 业务功能与数据库 schema 无变更。

### 受影响范围

| 当前版本 | 升级到 1.0.42 的方式 |
| --- | --- |
| Windows 1.0.41（安装版） | 自动更新；会完整安装一次并重启（正常） |
| Windows 1.0.41（绿色版） | 自动整树更新 |
| Windows 1.0.40 及更早 | 建议手动安装一次 1.0.42 |
| macOS 任意版本 | 本次无变更，不推送 |

### 构建与分发

- Windows 1.0.42，构建号 `39`（tag `xiaotu-v1.0.42+39`），分档放量中（首档 10%，逐档提升）。
- 壳清单为 `setup` + `shell-tree`，不含 `shell`；两条 relayup feed 同步为 1.0.42/39。
- Windows 安装包与绿色包仍为未签名分发；SmartScreen 提示属预期，选择「更多信息 → 仍要运行」即可。

### 下载

| 平台 | 文件 |
| --- | --- |
| Windows | `xiaotu-1.0.42-win64-setup.exe`（推荐） |
| Windows | `xiaotu-1.0.42-win64-portable.zip`（绿色版） |
| Windows | `xiaotu-shell-1.0.42-win64-tree.zip`（壳整树更新产物） |

### 校验

```bash
# 主清单：https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳清单：https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json
# setup    sha256: 6b574c279fdb8ee5a997b3158b872be3112561fd51b0129f99e5ae03ae63b437
# portable sha256: 84860a89dec6d9a233b1d19833df0a440f77069571ecb11c532d36b127f06e59
# shell-tree sha256: ad11b7dd89dcb2af398f21cf4b616df6b95b638731799d487764d68cf7a001d8
```

### 升级说明

- Windows 安装版更新时窗口会关闭、短暂无界面、然后自动重开，这是完整安装的正常过程，不要手动结束安装程序或断电。

> 备注（2026-12-03）：实际首档按 10% 灰度。
