## 小兔进销存 1.0.43

> **本版只有 Windows 产物；macOS 段保持线上 1.0.41 / build 38 不变。**

### 本次更新

- **随包更新器（relayup）升级到 v0.4.0**：支持 v3 统一信封的更新清单（签名封在清单里，不再依赖独立的签名文件）。这是切换 relayup feed 的前置条件——只有 1.0.43 及以后的客户端读得到新格式 feed。
- **灰度判定改为「白名单优先 + 随机兜底」**：命中内测白名单的设备一定收到更新，名单外仍按 `install_id + build` 稳定分桶；界面与日志会显示命中原因（`WHITELIST` / `RANDOM` / `MANDATORY`）。
- **停量档更硬**：放量比例设为 0 时只放行白名单，连「最低支持版本」的强推也不再生效，用于出问题时的确定止血。
- **更新包体清理**：下载目录按版本目录级保留，历史包与中断残留的 `.part` 自动回收；恢复时发现残留包的大小或 SHA256 不符会清掉重下，不会拿坏包去装。
- 业务功能与数据库 schema 无变更（仍为 v40）。

### 受影响范围

| 当前版本 | 升级到 1.0.43 的方式 |
| --- | --- |
| Windows 1.0.42（安装版） | 自动更新；会完整安装一次并重启（正常） |
| Windows 1.0.42（绿色版） | 自动整树更新 |
| Windows 1.0.41 及更早 | 建议手动安装一次 1.0.43（1.0.36 / 1.0.37 内置更新器在中文安装路径下会失败，必须手动） |
| macOS 任意版本 | 本次无变更，不推送 |

### 构建与分发

- Windows 1.0.43，构建号 `42`（tag `xiaotu-v1.0.43+42`），分档放量（首档 10%，白名单 + 随机兜底）。
- 壳清单为 `setup` + `shell-tree`，不含 `shell`。
- Windows 安装包与绿色包仍为未签名分发；SmartScreen 提示属预期，选择「更多信息 → 仍要运行」即可。

### 下载

| 平台 | 文件 |
| --- | --- |
| Windows | `xiaotu-1.0.43-win64-setup.exe`（推荐） |
| Windows | `xiaotu-1.0.43-win64-portable.zip`（绿色版） |
| Windows | `xiaotu-shell-1.0.43-win64-tree.zip`（壳整树更新产物） |

### 校验

```bash
# 主清单：https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳清单：https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json
# 包体 SHA256（与线上清单一致，1.0.43/42 出包后本地复核）
bf5fd67b45333450959ceb7dde01c27980c7235382d0eae77d643a876cf732ad  xiaotu-1.0.43-win64-setup.exe
9f75cb10a485ced7ff4a14ae74a543b987780e6723c9302ba7b5fbca660ae013  xiaotu-1.0.43-win64-portable.zip
5dcc81e4aae980ecac9172185b64450d225bf58e1a80a562dcb1814a8e37c107  xiaotu-shell-1.0.43-win64-tree.zip
```

### 升级说明

- Windows 安装版更新时窗口会关闭、短暂无界面、然后自动重开，这是完整安装的正常过程，不要手动结束安装程序或断电。
- 本版起才具备把 relayup feed 切到 v3 信封的条件；新 feed 在 1.0.43 铺开之后再投，1.0.42 及更早客户端不受影响（仍通过主清单与下载页获取更新）。
