# 1.0.39 发布与观察期安排（取代原 1.0.38 迁移计划）

> **状态（2026-12-01）**：原文中「1.0.38 发布后先把壳清单/feed 压回 1.0.36，等 1.0.36 / 1.0.37 用户手动迁移完成后再切回 1.0.38」的迁移计划**已失效**——线上三条壳清单/feed 自 2026-12-01 起就是 `1.0.38 / 35`。自本文起以 **1.0.39（tag `v1.0.39+36`）为新基线**安排发布与观察期。
>
> **2026-12-03 更新**：线上三条壳清单/feed 现为 `1.0.42 / 39`（10% 灰度）；本文 1.0.39 的具体发布步骤仅作历史记录，当前版本状态见 [发布检查清单.md](发布检查清单.md) 第 10 节。

## 1. 发布口径

- 1.0.39 全量发布，不灰度（`rollout_percent=100`）。
- 壳清单 `xiaotu/updates/stable/shell/manifest.json` 写 `artifacts.setup + artifacts.shell-tree`、**不写 shell**：
  - 安装版（有 `unins000.exe` / 卸载键指向当前目录）没有 shell 可选项，回落到 `setup` 走 Inno 全量：壳与 server 一起更新；更新时程序退出、静默安装、自动重启一次，属正常过程。
  - 绿色版仍选 `shell-tree` 走 relayup archive 整树替换。
- 主清单 `xiaotu/updates/stable/manifest.json` 的 windows 段仍写 `setup + portable`；server 的 relayup feed 随发布更新。
- 发布流水线：`.github/workflows/release-windows.yml`，tag `v1.0.39+36` 触发；构建号 = tag 序号 `36`。

## 2. 发布前验证（必须先于切线上）

- [x] 用 https feed 跑一台真机：壳清单为 `setup + shell-tree`、版本高于当前客户端。（2026-12-02，H255 真机用线上 feed `dl.xiaotu.online`，1.0.38 → 1.0.41，见第 3 节安装版实测）
- [x] 安装版 status 的 `manifest_artifact_role=setup`。（2026-12-02，H255 真机安装版实测，`updater_win.json` 记录 `manifest_artifact_role=setup`；原计划的「解压绿色包模拟安装版」沙箱未单独执行，由真机安装版覆盖）
- [x] 绿色版沙箱（同一份包，不放 `unins000.exe`）`manifest_artifact_role=shell-tree`。（2026-12-02，H255：1.0.38 portable 解压运行，自动检查后 `role=shell-tree`、`state=DOWNLOADED`、树包 SHA256 通过）
- [x] 单元测试 `xiaotu_update_smoke` 覆盖「缺 shell 回落 setup / 绿色版仍取 shell-tree」。（2026-12-02 复跑通过，见 `tests/update_smoke.cpp` L512-L524）
- [x] 产物与清单 checksum 一致：`setup`、`portable`、`shell-tree` 的 sha256/size 与清单逐项比对。（2026-12-02，1.0.41 全部四类产物实测：setup `d52ee6d3…`、portable `17984e29…`、shell 单文件 `f35df3cf…`、shell-tree `ee3cd3d1…`，与主清单/壳清单/relayup feed 及 GitHub SHA256SUMS 逐项一致）

## 3. 发布与即时验收

```bash
# 发布前：VERSION.txt 必须是 1.0.39，双远端已推送
git pull origin main && git pull github main
git tag -a v1.0.39+36 -m "发布 v1.0.39+36（build 36）"
git push origin v1.0.39+36
git push github v1.0.39+36
```

发布 run 成功后立即验收：

- [x] 主清单 windows 为目标版本，artifacts 为 `setup + portable`。（2026-12-02 线上实测：`1.0.41 / 38`）
- [x] 壳清单为目标版本，artifacts 为 `setup + shell-tree`，**不含 `shell`**。（2026-12-02 线上实测：`1.0.41 / 38`）
- [x] `shell-relayup/manifest.json`、`shell-relayup-tree/manifest.json` 均为目标版本，`.sig` 可访问且验签通过。（2026-12-02 线上实测：两条 feed 均 `1.0.41 / 38`，`relayup_manifest.py verify` + `update_signing_2026.pub.pem` 验签通过；feed 产物哈希与下载产物逐项一致）
- [x] 安装包内 `relayup/relayup_app.exe` 存在；绿色包内含 `relayup/relayup_app.exe` 与 `relayup/relayup_helper.exe`。（2026-12-02 实测：H255 安装目录与 1.0.41 portable zip / tree zip 内均含两件，体积与 zip 条目一致）
- [x] Release 附件齐全（setup、portable、SHA256SUMS）。（2026-12-02 实测最新 Release `v1.0.41+38`：三件齐全，SHA256SUMS 与 OSS 产物哈希一致）
- [x] 安装版实测：从 1.0.38 安装版走一次更新，确认运行 setup、重启后 `/api/health` 的版本/构建号与目标一致（server 也更新）。（2026-12-02，H255 真机：目标 `1.0.41 / 38`。壳自动检查→role=setup→下载→SHA256 校验→待安装；安装步骤因 SSH 无头会话无法点击更新卡片，按 `updater_win.cpp` install() 逐参数复刻执行（写 `update-launch.json` + Inno `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /RELAUNCH=1 /LOG`），`update-setup.log` 全程 `Installation process succeeded` 无 Compile aborted / 文件占用，`/RELAUNCH=1` 自动拉起新壳，`/api/health` 返回 `version=1.0.41 build=38 status=ok schema_v40`。注意：验证在 lin 账户 SSH 会话完成，壳窗口不可见；控制台用户（si_men）尚未做过带界面的更新操作验收。）

## 4. 观察期安排

- **起点**：1.0.39 线上清单生效时间；窗口 ≥30 天且覆盖至少 1 个后续版本。
- **安装版**（本版起走 Inno 全量）：
  - 成功判定：`<数据目录>\update-launch.json` 的目标版本/build 与重启后 `/api/health` 一致，`logs\update-setup.log` 无 `Compile aborted` / 文件占用错误。
  - 失败样本：保留 `update-setup.log` 末尾与 `update-launch.json`，失败后壳会提示手动安装。
- **绿色版**（relayup archive）：
  - 成功判定：journal `status=committed`、`health_passed=true`，新壳与 server 均为目标 build。
  - 失败样本：`relayup-shell\relayup.log`、安装根旁 `.relayup-xiaotu-shell-<update_id>\journal\journal.json`。
- **指标**（口径见 `docs/发布检查清单.md` §8）：
  - 更新成功率（按 `update_id` / 安装事务计）。
  - 回滚次数：绿色版 journal `rolled_back`；安装版安装失败后回到旧版本。
  - 更新前备份校验失败次数（期望 0）。
  - drain 时长基线（网络版 server 更新路径）。
- **不再使用的口径**：不把「1.0.36 / 1.0.37 迁移完成度」作为切 feed 的前置条件；这两类用户若仍存在，按发布说明建议直接装 1.0.39。

## 5. 回退预案

| 场景 | 动作 |
| --- | --- |
| 1.0.39 产物/签名/版本验收失败 | 发布产物不可变，不删；修复后递增 build 重新发；壳清单可用 `shell-feed-rollback` 回到 1.0.38 / 35 |
| 1.0.39 上线后安装版更新失败率异常 | 立即用 `shell-feed-rollback` 把壳清单/feed 压回 1.0.38 / 35（shell 单文件通道，不回退 server，避免 schema 回退）；保留 setup 日志现场 |
| 绿色版整树更新失败率异常 | 同上回退壳 feed；引导用户手动解压覆盖 |
| 主清单（安装包通道）有问题 | 无主清单回退工作流；只能发修复版本，或临时把主清单改回上一版产物并重签 |

```bash
gh workflow run shell-feed-rollback.yml --ref main \
  -f version=1.0.38 -f build=35 -f channel=stable
```

> 注意：回退工作流生成的壳清单是 `shell + shell-tree`（shell 单文件通道）；安装版回退后只换壳、server 保持当前版本，这是为了避免 server 二进制降级导致的 schema 回退。

## 6. 失效内容（勿再执行）

- ~~发布 1.0.38 后立即把三条壳清单/feed 压回 1.0.36 / 33~~：已过期，线上已推进到 1.0.42 / 39。
- ~~等 1.0.36 / 1.0.37 用户全部手动迁移后再切到 1.0.38~~：不再作为发布前置条件。
- ~~`RELAYUP_REF` 从 v0.3.2 切到 v0.3.3 的步骤~~：已在上次发布完成，后续版本沿用当前仓库变量的 relayup 版本。

## 7. 现场文件

| 文件 | 位置 | 用途 |
| --- | --- | --- |
| 壳日志 | `%LOCALAPPDATA%\com.simem.xiaotu\logs\shell.log` | 看门狗启动/重开/引导记录 |
| 安装版更新日志 | `%LOCALAPPDATA%\com.simem.xiaotu\logs\update-setup.log` | Inno 全量安装过程与失败原因 |
| 安装标记 | `%LOCALAPPDATA%\com.simem.xiaotu\update-launch.json` | 目标版本/build、安装是否完成 |
| 绿色版更新器日志 | `%LOCALAPPDATA%\com.simem.xiaotu\relayup-shell\relayup.log` | 下载/替换/回滚原因 |
| 交换标记 | `%LOCALAPPDATA%\com.simem.xiaotu\update-handoff.json` | 是否写入/清理 |
| 事务与 journal | 安装根父目录 `.relayup-xiaotu-shell-<update_id>\journal\journal.json` | 绿色版 committed / rolled_back |
| 更新时间线 | `%LOCALAPPDATA%\com.simem.xiaotu\update-timeline.jsonl` | 网络版成功率/回滚/drain |
