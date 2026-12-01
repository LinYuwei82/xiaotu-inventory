## 小兔进销存 1.0.41

> **本版只有 Windows 产物；macOS 段保持线上 1.0.40 / build 37 不变。**

### 本次更新

- **更新器（relayup）升级到 v0.3.7**。修复树哈希在含中文目录的安装树上把路径按 ANSI 解释、导致更新校验 `HashMismatch` 的问题：
  - `f7b8907`：树哈希路径字节统一按 UTF-8 处理；
  - `f62e832`：树哈希条目排序统一按 UTF-8 字节序。
- **已知限制（未在本版修复）**：增量清单的 `files[].path` 含中文时仍会被按 ANSI 解释。当前安装树没有中文文件名、也未启用增量更新，因此线上不受影响；在 relayup 修掉之前，不要给增量清单引入中文目标路径。
- **发布计数改为按项目归属**：构建号改由仓库根目录 `BUILD.txt` 提供（本版为 38），发布 tag 使用项目前缀，避免三个仓库互相覆盖计数。
- 业务功能与数据库 schema 无变更。

### 受影响范围

| 当前版本 | 升级到 1.0.41 的方式 |
| --- | --- |
| Windows 1.0.40（安装版） | 自动更新；会完整安装一次并重启（正常） |
| Windows 1.0.40（绿色版） | 自动整树更新 |
| Windows 1.0.39 及更早 | 建议手动安装一次 1.0.41 |
| macOS 任意版本 | 本次无变更，不推送 |

### 构建与分发

- Windows 1.0.41，构建号 `38`（tag `v1.0.41+38`），全量放量 100%。
- 壳清单为 `setup` + `shell-tree`，不含 `shell`；两条 relayup feed 同步为 1.0.41/38。
- Windows 安装包与绿色包仍为未签名分发；SmartScreen 提示属预期，选择「更多信息 → 仍要运行」即可。

### 下载

| 平台 | 文件 |
| --- | --- |
| Windows | `xiaotu-1.0.41-win64-setup.exe`（推荐） |
| Windows | `xiaotu-1.0.41-win64-portable.zip`（绿色版） |
| Windows | `xiaotu-shell-1.0.41-win64-tree.zip`（壳整树更新产物） |

### 校验

```bash
# 主清单：https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
# 壳清单：https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json
# setup    sha256: d52ee6d313cf1e01b8d27b425a3b204e933498053818965a3d1c71356ec5c3aa
# portable sha256: 17984e29b38408b1d674d81d9277ba05b8559484dab6a66522509ba3ff620aa0
# shell-tree sha256: ee3cd3d1d5f88a5dde36533c2b05aa1d4c58bbd6fa7eece909a82ea19d256cda
```

### 升级说明

- Windows 安装版更新时窗口会关闭、短暂无界面、然后自动重开，这是完整安装的正常过程，不要手动结束安装程序或断电。
