## 小兔进销存 1.0.45

> **本版只有 Windows 产物；macOS 段保持线上 1.0.41 / build 38 不变。当前为停止扩量状态，仅向已配置的内测白名单放行。**

### 本次更新

- **服务端与壳使用独立灰度白名单**：服务端清单按 `server:<数据目录>` 识别，壳清单按安装 ID（GUID）识别，避免把两种不同形状的 ID 写入同一份名单。
- **停止扩量档更可靠**：`rollout_percent=0` 时，清单生成阶段先用临时值通过参数校验，最终由白名单步骤统一重签为 `0`；即使没有白名单文件，也会写回 `0`，不会误留生成阶段的占位比例。
- **Windows 发布链路重构与门禁完善**：共享发布逻辑拆分到独立模块，发布前的版本、产物、签名和线上回读检查继续保留。
- **服务端 relayup 更新 feed 同步到本版**：`stable/relayup/manifest.json` 已更新为 v3 信封格式的 1.0.45 / build 44，管理员显式触发服务端更新时可获取本版。
- 业务功能与数据库 schema 无新增变更，数据库结构仍为 **v40**。

### 验证范围

- 指定内测机已验证两条路径：build 43 绿色版通过壳整树更新到 44；build 43 正式安装版通过 Inno 安装更新到 44。
- 两条路径更新后均通过健康检查、数据库完整性检查、原有单据与草稿保留检查，安装 ID 未改变。
- 服务端 relayup 已在**独立测试库和独立端口**完成 build 43 → 44 的真实更新：journal 为 `schema=4 / committed / health_passed=true`，更新前后业务数据保留，更新意图文件已清理。该结果不表示正式数据目录执行过服务端 relayup。
- 本版 Windows 包体、主清单、壳清单及服务端 relayup 产物均已完成签名校验或线上回读。

### 受影响范围与到达限制

| 当前版本 | 升级到 1.0.45 的方式 |
| --- | --- |
| Windows 1.0.43 及以后、且在对应白名单内 | 可按当前白名单策略接收更新；安装版与绿色版的更新形式不同 |
| Windows 1.0.42 及更早 | 不能保证经新灰度/新 relayup 路径自动到达，需先确定并执行过渡安装或完整安装包覆盖方案 |
| 不在白名单内的设备 | 当前 `rollout_percent=0`，不会因随机分桶收到本版 |
| macOS 任意版本 | 本次无变更，不推送 |

在旧客户端到达方案完成前，不将本版视为可全量自动推送版本。

### 构建与分发

- Windows 版本 `1.0.45`，构建号 `44`，tag `xiaotu-v1.0.45+44`。
- 本次实际构建提交为 `743eb2c634066fdd6ed5ba83724d87fa4095252b`；tag 指向该提交。
- 主清单产物为 `setup` + `portable`；壳清单产物为 `setup` + `shell-tree`。
- 主清单与壳清单当前均为 `rollout_percent=0`，只保留各自既定白名单。
- Windows 安装包与绿色包仍为未签名分发；SmartScreen 提示属预期，可核对下方 SHA256 后选择「更多信息 → 仍要运行」。

### 下载

| 平台 | 文件 |
| --- | --- |
| Windows | `xiaotu-1.0.45-win64-setup.exe`（推荐） |
| Windows | `xiaotu-1.0.45-win64-portable.zip`（绿色版） |
| Windows | `xiaotu-shell-1.0.45-win64-tree.zip`（壳整树更新产物，由更新器按需下载） |

### 校验

以下 SHA256 与线上签名清单一致：

```text
de3e24f2291541de95a6e9807099b63f5422998361e27059554302e42a7e67fe  xiaotu-1.0.45-win64-setup.exe
0f9bd4d9c58e0035c70a098106ef3a84d81eea7b6ad55fc5e254d99522ec6868  xiaotu-1.0.45-win64-portable.zip
d04904527073ba8b1a42389db2098f294f38be17207dc8cd1955fdd160c75fb4  xiaotu-shell-1.0.45-win64-tree.zip
```

- 主清单：<https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json>
- 壳清单：<https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json>
- 服务端 relayup 清单：<https://dl.xiaotu.online/xiaotu/updates/stable/relayup/manifest.json>

### 升级说明

- 安装版更新时窗口会关闭、短暂无界面，然后自动重开；这是完整安装的正常过程，不要手动结束安装程序或断电。
- 绿色版壳整树更新会替换程序目录中的文件；请保留自己的数据目录，并等待更新器完成健康检查与提交。
- 若更新失败，不要直接删除数据目录或数据库；保留 `update-timeline.jsonl`、relayup journal 和日志以便定位。
