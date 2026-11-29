## 小兔进销存 1.0.30

### 本次更新（报表导出与数据一致性内部重构）

- **报表导出与页面数据改由同一份列声明生成**：表头、导出单元格与 JSON 字段只定义一次，CSV/Excel 与接口数据不再各写一套，避免两处定义漂移导致导出与页面不一致。
- 覆盖库存余额、进销存汇总、收发明细、其他出入库、库存流水、采购明细/汇总、销售明细/报表/毛利、对账单、账龄、资金流水与账户余额等全部报表；**导出表头、字段名、类型与空值语义完全不变**，页面与导出结果与旧版一致。
- 清理报表模块中已无调用方的旧辅助函数，减少两套映射并存。
- 补充回归测试：锁定 14 个导出端点的 CSV 表头顺序与标签、各报表 JSON 的键集与类型（数量字符串、金额整数分、均价空值、布尔字段）以及 `rows+totals` 信封结构。

### 构建与分发

- Windows 与 macOS 同步更新到 1.0.30，构建号 `26`；本次为服务端内部重构，界面与导出结果无变化。

### 下载

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Windows | `xiaotu-1.0.30-win64-setup.exe` | Inno Setup 安装包 |
| Windows | `xiaotu-1.0.30-win64-portable.zip` | 绿色版 |
| macOS | `xiaotu-1.0.30-macos-arm64.dmg` | Apple Silicon，已签名并公证 |

### 校验

```bash
# SHA256 见线上清单 platforms.windows.artifacts.setup.sha256 / portable.sha256
# https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json
```

### 升级说明

- 1.0.29 及更早的 Windows 用户，可在应用内「检查更新」→「安装更新」完成升级；升级前请先备份。
- macOS 用户可在应用内「检查更新」获取 1.0.30；也可直接下载上方 dmg 覆盖安装。
- Windows 安装包尚未启用 Authenticode 签名，首次运行仍可能出现 SmartScreen 提示，选择「更多信息 → 仍要运行」即可。

### 系统要求

- macOS 13 及以上（Apple Silicon）
- Windows 10/11 64 位；桌面窗口需要 WebView2 Runtime（安装包可自动安装）
