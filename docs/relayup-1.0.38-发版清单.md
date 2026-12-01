# 1.0.38 发版清单（relayup 0.3.3 + 壳侧看门狗）

> **状态（2026-12-01）**：relayup `v0.3.3` 已落地，1.0.38（tag `v1.0.38+35`）已出包并发布产品安装包；线上三条壳清单/feed 仍保持 `1.0.36 / 33`，待 1.0.36 / 1.0.37 用户手动迁移完成后再按本文第 2.4 节切到 1.0.38。本文其余步骤按顺序执行。

## 0. 前置条件

- [ ] relayup `v0.3.3` 已打 tag，且包含非 ASCII 安装路径的修复：`spawn_detached_ex` 的 exe / argv / cwd 全部走宽字符，失败日志带 Win32 错误码。
- [ ] 0.3.3 的 `relayup_app.exe`、`relayup_helper.exe` 产物已产出，SHA256 已记录。
- [ ] 线上三条壳清单/feed 当前仍是 `1.0.36 / 33`（已回退状态）。
- [ ] 1.0.38 发布说明已就位：`docs/release-notes-1.0.38.md`、`docs/release-notes-1.0.38.html`。

## 1. 第 1 步：RELAYUP_REF 从 v0.3.2 切到 v0.3.3

`RELAYUP_REF` 是**仓库变量**，不在代码里；`windows-build.yml` 与 `release-windows.yml` 都读它。

```bash
# 查看当前值（当前应为 v0.3.2）
gh variable get RELAYUP_REF

# 切换
gh variable set RELAYUP_REF --body v0.3.3

# 复核
gh variable get RELAYUP_REF
```

验收：

- [ ] 下一次 `Windows build` 的 `relayup 集成构建` 作业日志出现 `relayup ref：v0.3.3`。
- [ ] 该作业 `Checkout relayup（更新器源码）` 的 ref 为 `v0.3.3`。
- [ ] 构建出的 `relayup_app.exe` SHA256 与 0.3.3 产物一致（在 H255 上对 `build/.../relayup/relayup_app.exe` 取哈希比对）。
- [ ] 发布前不要切回；如需临时回退，`gh variable set RELAYUP_REF --body v0.3.2`。

## 2. 第 2 步：发 1.0.38 并处理三条壳清单/feed

### 2.1 必须知道的前提

1.0.36 / 1.0.37 客户端磁盘上是 relayup **0.3.2**，执行更新的就是它，不是 1.0.38 里的 0.3.3。因此：

- 这三条清单一旦指向 1.0.38，1.0.36 / 1.0.37 用户会再次被提示更新，然后**再次失败并回退**（他们还没有看门狗）。
- 所以不能「发完 1.0.38 就把 feed 永久留在 1.0.38」。正确做法是分两段：**发布产物 → 立即把 feed 压回 1.0.36 → 旧用户手动迁移完成后再切到 1.0.38**。

### 2.2 发布 1.0.38（产物 + 首次清单）

```bash
# 版本号变更与发版一起做（现在不做）
# 1) VERSION.txt 改为 1.0.38，release notes 已在 docs/
# 2) 提交并推双端
git add VERSION.txt docs/release-notes-1.0.38.md docs/release-notes-1.0.38.html
git commit -m "release: 1.0.38（build 35）"
git pull --rebase github main && git pull --rebase origin main
git push origin main
# 3) 打 tag 触发发布
git tag v1.0.38+35 && git push origin v1.0.38+35
```

发布 run 会自动：构建 setup / portable / shell / shell-tree，生成主清单、壳清单与两条 relayup feed（1.0.38 / 35），上传 OSS 并创建 Release。

发布后**立刻**验收：

- [ ] 安装包内 `relayup/relayup_app.exe` 是 0.3.3：解包 setup 或 portable，取 `relayup/relayup_app.exe` 的 SHA256，与 0.3.3 产物比对（发布工作流的「包内 relayup 校验」只查存在性，不查版本）。
- [ ] `https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json` 为 `1.0.38 / 35`。
- [ ] `shell`、`shell-relayup`、`shell-relayup-tree` 三条均为 `1.0.38 / 35`，两条 `.sig` 可访问且验签通过。
- [ ] Release `v1.0.38+35` 附件齐全（setup、portable、SHA256SUMS）。

### 2.3 立即压回 1.0.36（保护旧客户端）

发布 run 成功后马上执行（复用现有回退工作流）：

```bash
gh workflow run shell-feed-rollback.yml --ref main \
  -f version=1.0.36 -f build=33 -f channel=stable
```

验收：三条清单回到 `1.0.36 / 33`，签名验证通过（工作流最后一个 step）。

> 此时主清单仍是 1.0.38 / 35（产品安装包通道），不影响壳更新；1.0.36 / 1.0.37 用户保持「无更新提示」，避免反复闪退。

### 2.4 迁移完成后切回 1.0.38

条件（满足任一即可）：

- 已知的 1.0.36 / 1.0.37 用户都已完成手动安装；或
- 迁移窗口结束（建议不少于 7 天），并且确认没有新的旧版本活跃上报。

执行（同一个工作流，只是目标版本换成 1.0.38；它会基于线上 1.0.38 产物重新签名上传）：

```bash
gh workflow run shell-feed-rollback.yml --ref main \
  -f version=1.0.38 -f build=35 -f channel=stable
```

验收：

- [ ] 三条清单为 `1.0.38 / 35`，签名通过。
- [ ] 1.0.38 客户端检查更新显示已是最新（35 == 35），不会被降级。
- [ ] 1.0.36 / 1.0.37 若仍存在，会重新看到更新提示；这是已知取舍，需确认迁移已完成。

### 2.5 回滚预案

| 场景 | 动作 |
| --- | --- |
| 1.0.38 发布后验收失败（产物/签名/版本不对） | 立即 `shell-feed-rollback` 到 `1.0.36 / 33`；产物不可变，不要删；修复后重新发新 build |
| 1.0.38 上线后出现成功率异常/回滚激增 | 同上，feed 压回 `1.0.36 / 33`；保留事务目录与日志现场 |
| 主清单 1.0.38 有问题 | 壳清单回退不影响产品安装包通道；主清单需重新发布 1.0.37/34 或后续修复版本（当前没有主清单回退工作流） |
| 发现 relayup 仍是 0.3.2 | 停止放量，检查 `RELAYUP_REF` 与包内 `relayup_app.exe` 哈希 |

回滚判定口径：看 journal `status=rolled_back` 比例、`health_passed=false`、`relayup.log` 的 spawn/CreateProcess 错误，以及 1.0.38 活跃实例数是否增长。

## 3. H255 看门狗与 0.3.3 验证清单

目标：验证「更新失败时窗口不消失、能给出引导」以及「非 ASCII 路径下 0.3.3 能拉起新壳」。

### 3.1 环境

- 安装/解压到**中文路径**：`D:\小兔测试\`（不要用 ASCII 路径，否则测不出编码问题）。
- 数据目录隔离：启动前设置 `LOCALAPPDATA=D:\小兔测试\local`，避免污染真实账套；`app_data_dir()` 会变成 `D:\小兔测试\local\com.simem.xiaotu`。
- GUI 必须在交互会话跑：SSH 是 session 0，用计划任务以 `si_men` 的 `InteractiveToken` 启动（与之前 e2e 相同）。
- 缩短看门狗等待：`XIAOTU_SHELL_UPDATE_WATCHDOG_MS=8000`（默认 120000，允许 5000–600000）。

### 3.2 用例 A：启动时检测到未完成更新，弹出引导

1. 创建标记文件 `D:\小兔测试\local\com.simem.xiaotu\update-handoff.json`：

```json
{"from_version":"1.0.38","from_build":35,"to_version":"9.9.9","to_build":99,
 "started_epoch":0,"mode":"relayup"}
```

（`started_epoch` 用 `[DateTimeOffset]::UtcNow.ToUnixTimeSeconds()` 写当前时间也可以，只要求早于启动 5 秒以上。）

2. 在交互会话启动 `D:\小兔测试\xiaotu-shell.exe`。
3. 预期：窗口出现后弹出「小兔进销存 - 更新未完成」，显示当前 `1.0.38 (build 35)`、目标 `9.9.9 (build 99)`，含 3 步手动安装说明；点「是」打开 releases 页。
4. 验收：
   - [ ] 弹窗只出现一次；关闭后 `update-handoff.json` 被删除。
   - [ ] 再次启动不再弹窗。
   - [ ] `logs\shell.log` 有 `更新兜底：检测到未完成的更新，当前 build=35 目标 build=99`。

### 3.3 用例 B：看门狗在无人拉起时重新打开程序

1. 确认没有其他 `xiaotu-shell.exe` 在跑（`Get-Process xiaotu-shell`）。
2. 保留一个 `to_build=99` 的标记（同上）。
3. 以交互会话运行：

```bat
set XIAOTU_SHELL_UPDATE_WATCHDOG_MS=8000
"D:\小兔测试\xiaotu-shell.exe" --update-watchdog 0
```

4. 约 8–12 秒后预期：出现新的 `xiaotu-shell.exe --update-failed-guide` 进程，并弹出「更新未完成」引导。
5. 验收：
   - [ ] `Get-CimInstance Win32_Process -Filter "Name='xiaotu-shell.exe'"` 中能看到带 `--update-failed-guide` 的命令行。
   - [ ] `shell.log` 依次出现：`更新看门狗：启动`、`等待 8000ms 仍无壳进程，重新打开旧版本并提示手动安装`、`已重新打开`。
   - [ ] 弹窗内容与用例 A 一致；关闭后标记被删除。
   - [ ] 没有出现两个主窗口（单实例互斥体生效）。

### 3.4 用例 C：成功路径不误弹

1. 写标记 `{"from_version":"1.0.38","from_build":35,"to_version":"1.0.38","to_build":35,...}`。
2. 启动壳。
3. 验收：
   - [ ] 不弹窗，`update-handoff.json` 被静默删除。
   - [ ] `shell.log` 没有「更新兜底」告警。
4. 再验证看门狗不会重复拉起：先正常启动壳，再另起 `xiaotu-shell.exe --update-watchdog 0`；3 秒内应退出，不产生第二个窗口。
   - [ ] `shell.log` 为 `新壳已稳定运行` 或 `交接标记已清理`（二者都表示正常退出），没有 `重新打开`。

### 3.5 用例 D：真实失败链路（0.3.3 到位后）

1. 用本地 https 测试 feed 或 `RELAYUP_FAIL_POINT=spawn`（若 0.3.3 仍保留该注入口）制造一次替换后拉起失败。
2. 观察：
   - `relayup-shell\relayup.log`：确认错误信息带 `GetLastError`，且**不再**是中文路径导致的 `CreateProcess 失败`（若仍失败，说明 0.3.3 未生效）。
   - 安装根旁的 `.relayup-xiaotu-shell-*` 与 `journal\journal.json`：`rolled_back`、`health_passed=false`。
   - `shell.log`：看门狗重开与引导记录。
3. 验收：
   - [ ] 更新失败后 8–15 秒内旧版本被重新拉起并弹出手动安装引导。
   - [ ] 在中文路径下，0.3.3 的正常更新链路可以成功（journal `committed`、`health_passed=true`），不再因为 cwd 编码失败。

### 3.6 需要留存的现场文件

| 文件 | 位置 | 用途 |
| --- | --- | --- |
| 壳日志 | `%LOCALAPPDATA%\com.simem.xiaotu\logs\shell.log` | 看门狗启动/重开/引导记录 |
| 更新器日志 | `%LOCALAPPDATA%\com.simem.xiaotu\relayup-shell\relayup.log` | spawn/CreateProcess 错误、回滚原因 |
| 交接标记 | `%LOCALAPPDATA%\com.simem.xiaotu\update-handoff.json` | 是否写入/清理 |
| 事务与 journal | 安装根父目录 `.relayup-xiaotu-shell-<update_id>\journal\journal.json` | 卡在 materializing 还是 rolled_back |
| 更新时间线 | `%LOCALAPPDATA%\com.simem.xiaotu\update-timeline.jsonl` | 成功率/回滚/drain |

判定标准汇总：成功更新时看门狗必须静默退出；失败更新时必须在超时后重新拉起程序并给出一次引导；中文路径下 0.3.3 的 spawn 不得再出现 `CreateProcess 失败`。
