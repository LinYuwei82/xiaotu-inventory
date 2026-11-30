# xiaotu + relayup v2 Windows 实跑剧本

目标：在 `pc@192.168.2.200` 上用**真实链接 relayup 的 xiaotu 服务**跑通成功更新与探针失败回滚。
测试驱动只负责登录、造业务数据和慢上传，不参与二进制替换；替换、健康等待、回滚全部由 relayup 完成。

## 1. 前提

| 项 | 值 |
| --- | --- |
| 构建机 | `pc@192.168.2.200`，i5-12600K，Windows |
| xiaotu 仓库 | `D:\projects\xiaotu-inventory` |
| relayup 源码 | `D:\projects\relayup`（v2） |
| 测试根目录 | `D:\xiaotu-relayup` |
| 安装根 | `D:\xiaotu-relayup\app`（模拟 per-user 安装） |
| 更新器 | `D:\xiaotu-relayup\tools\relayup_app.exe`（必须从当前 relayup 源码重编） |
| 清单/产物 | `D:\xiaotu-relayup\feed` |
| 数据/日志/备份 | `D:\xiaotu-relayup\data` |
| relayup 工作区 | `D:\xiaotu-relayup\work` |
| 端口 | `18080`，仅监听 `127.0.0.1` |
| 管理员 | 不需要；安装器 `PrivilegesRequired=lowest`，per-user |
| 工具 | MSVC BuildTools 14.44 + Ninja、Python 3.11、curl、PowerShell |

> 不要复用 `D:\projects\relayup\build\Release\relayup_app.exe` 的旧产物；它可能是 v1。
> 剧本会从 relayup 源码重新构建 `relayup_app`，并用 `--help` 确认包含 `--product/--payload/--relaunch-exe` 等 v2 参数。

## 2. 一键执行

成功链路：

```powershell
cd D:\projects\xiaotu-inventory
powershell -NoProfile -ExecutionPolicy Bypass -File tools\relayup\windows_e2e.ps1 -Mode success
```

失败回滚链路：

```powershell
cd D:\projects\xiaotu-inventory
powershell -NoProfile -ExecutionPolicy Bypass -File tools\relayup\windows_e2e.ps1 -Mode failure
```

默认行为：

1. 编译 old（build 28）与 new（build 29）两份 `xiaotu-server.exe`，都链接 relayup。
2. 构建 v2 `relayup_app.exe` 并复制到 `tools`。
3. 生成/复用 Ed25519 密钥，写 `feed\manifest.json`、`manifest.json.sig`。
4. 连续执行两次 `--set-password admin`（第二次才清掉 `must_change_password`）。
5. 清空上次的 timeline/intent/backups/work，启动 old 并等待 `/api/health` 返回 build 28。
6. 调用 `e2e_driver.py`：登录、造商品、起一个约 7 秒的慢上传、同时触发 `POST /api/update/install`。
7. 等待新进程（成功 build 29）或回滚后的 old（失败 build 28），把结果写入 `D:\xiaotu-relayup\logs\driver-<mode>.json`。
8. 默认结束时停掉测试服务；加 `-KeepRunning` 可保留现场。

## 3. 成功链路核对

执行后看 `D:\xiaotu-relayup\logs\driver-success.json`，至少满足：

- `install_status == 200`，`install_response.mode == "relayup"`。
- `install_elapsed_ms` 明显大于慢上传剩余时间（本次约 7034 ms），说明 drain 真的等了在途请求。
- `after.build == 29`，`app_exe_sha256 == new_exe_sha256`，且不等于 `old_exe_sha256`。
- `intent_exists == false`。
- `item_after` 和 `slow_item_after` 都存在。
- `backups` 里有一份 `app-*-pre-update-28-to-29.db`。

时间线（`D:\xiaotu-relayup\data\update-timeline.jsonl`）应包含：

```text
drain_complete → checkpoint → prepared → applying → handoff_marker_kept
→ new_process_start → probe_passed → ready_ack → committed
```

其中 `checkpoint` 的 detail 应类似 `wal_before=82432 wal_after=0`，`prepared` 的 detail 里应带备份 SHA 与 `platform_signature=unsigned/... winverifytrust=<HRESULT>`。

drain 的收敛条件是 `inflight_ == 0`（已计入的在途业务请求全部处理完），30 秒只是上限。
实测 6.9–7.0 秒来自慢上传剩余时间：驱动发起 8 秒分段上传，1 秒后触发安装，安装开始时
上传还剩约 7 秒；因此 `drain_complete` 记录 `elapsed_ms≈6900`，不是等 30 秒兜底。
若真有请求超过 30 秒，会写 `drain_timeout`、中止更新并恢复接单，不会强杀请求。

手工核对命令：

```powershell
# 服务版本/构建号
curl.exe -s http://127.0.0.1:18080/api/health | ConvertFrom-Json | Select-Object version,build,status

# 时间线
Get-Content D:\xiaotu-relayup\data\update-timeline.jsonl

# 意图标记（成功后文件应不存在）
Test-Path D:\xiaotu-relayup\data\update-intent.json

# 更新前备份与 SHA
Get-ChildItem D:\xiaotu-relayup\data\backups | Select-Object Name,Length
Get-FileHash D:\xiaotu-relayup\data\backups\app-*-pre-update-28-to-29.db -Algorithm SHA256

# relayup journal（状态应为 committed / health_passed=true）
Get-Content D:\xiaotu-relayup\work\journal-*.json

# 二进制替换
Get-FileHash D:\xiaotu-relayup\app\xiaotu-server.exe -Algorithm SHA256
Get-FileHash D:\xiaotu-relayup\builds\new-29\xiaotu-server.exe -Algorithm SHA256
Get-FileHash D:\xiaotu-relayup\builds\old-28\xiaotu-server.exe -Algorithm SHA256

# WAL 大小（checkpoint 后应为 0 或文件不存在）
Get-Item D:\xiaotu-relayup\data\app.db-wal -ErrorAction SilentlyContinue | Select-Object Length
```

## 4. 失败回滚链路核对

失败模式在启动 old 前设置 `XIAOTU_RELAYUP_PROBE_FAIL=1`，新进程业务探针必然失败。
执行后看 `D:\xiaotu-relayup\logs\driver-failure.json`：

- `install_status == 200`（交接本身成功），`saw_downtime == true`。
- `after.build == 28`，`app_exe_sha256 == old_exe_sha256`（relayup 已回滚二进制）。
- `item_after` 存在；`slow_item_after` 存在（慢上传在备份前完成，属于更新前数据）。
- `intent_exists == false`。
- `backups` 里同时有 `app-*-pre-update-28-to-29.db` 和 `rollback-<时间戳>.db`。

时间线应包含：

```text
drain_complete → checkpoint → prepared → applying → new_process_start
→ probe_failed → rollback_begin → rollback_restored
```

手工核对：

```powershell
Get-Content D:\xiaotu-relayup\data\update-timeline.jsonl
Get-ChildItem D:\xiaotu-relayup\data\backups | Select-Object Name,Length
Test-Path D:\xiaotu-relayup\data\update-intent.json   # False
curl.exe -s http://127.0.0.1:18080/api/health | ConvertFrom-Json | Select-Object version,build
Get-Content D:\xiaotu-relayup\data\logs\app.log -Tail 80
```

判据：

- old build 28 恢复服务，`/api/health` 返回 200。
- 意图标记被清理；`rollback-<时间戳>.db` 保留被丢弃的新库。
- 更新前数据与慢上传数据都在；没有 `_update_probe_` 残留。
- 日志里能看到 `probe_failed` 原因与 `rollback_restored` 的 from/to/update_id/backup/discarded 路径。

## 5. 手动分步（不想用脚本时）

```powershell
# 1) 构建（在 VS Dev Shell 中）
cmake -S D:\projects\xiaotu-inventory -B D:\projects\xiaotu-inventory\build\relayup-e2e -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DXIAOTU_BUILD=29 -DXIAOTU_SKIP_WEB_TESTS=ON `
  -DXIAOTU_BUILD_SHELL=OFF -DXIAOTU_BUILD_WIN_SHELL=OFF `
  -DXIAOTU_WITH_RELAYUP=ON -DXIAOTU_RELAYUP_DIR=D:/projects/relayup
cmake --build D:\projects\xiaotu-inventory\build\relayup-e2e --target xiaotu-server relayup_app -j 8

# 2) 放好 old/new 与 updater，生成 feed（脚本第 2 节会自动做）
# 3) 初始化 admin（两次）
$env:XIAOTU_PASSWORD='testpass'
D:\xiaotu-relayup\app\xiaotu-server.exe --data D:\xiaotu-relayup\data --set-password admin
D:\xiaotu-relayup\app\xiaotu-server.exe --data D:\xiaotu-relayup\data --set-password admin

# 4) 设置 relayup 环境变量后启动 old（必须在同一个 SSH/PowerShell 会话里等驱动跑完）
$env:XIAOTU_RELAYUP_FEED='D:\xiaotu-relayup\feed'
$env:XIAOTU_RELAYUP_PUBLIC_KEY=(Get-Content D:\xiaotu-relayup\keys\e2e.public -Raw).Trim()
$env:XIAOTU_RELAYUP_UPDATER='D:\xiaotu-relayup\tools\relayup_app.exe'
$env:XIAOTU_RELAYUP_INSTALL_ROOT='D:\xiaotu-relayup\app'
$env:XIAOTU_RELAYUP_RELAUNCH_EXE='xiaotu-server.exe'
$env:XIAOTU_RELAYUP_WORK='D:\xiaotu-relayup\work'
$env:XIAOTU_RELAYUP_KEEP_BACKUPS='3'
$env:PYTHONIOENCODING='utf-8'
Start-Process D:\xiaotu-relayup\app\xiaotu-server.exe `
  -ArgumentList '--server','--listen','127.0.0.1','--port','18080','--data','D:\xiaotu-relayup\data' `
  -RedirectStandardOutput D:\xiaotu-relayup\logs\old-stdout.log `
  -RedirectStandardError D:\xiaotu-relayup\logs\old-stderr.log

# 5) 驱动
python D:\xiaotu-relayup\e2e_driver.py success E2E-MANUAL-1
```

> 通过 SSH 启动的进程会随会话结束被系统回收。要么让启动、驱动、核对在同一个 SSH 命令里完成，
> 要么用计划任务（schtasks）启动服务。剧本脚本默认是同一个会话内完成，不会遇到这个问题。

## 6. 用户侧告知（Windows 无代码签名证书）

- 首次运行安装包/绿色包可能出现 SmartScreen「已保护你的电脑」提示；发布说明与安装说明需写明
  「更多信息 → 仍要运行」。这不是更新器故障。
- 清单 Ed25519 校验是硬门槛；`WinVerifyTrust` 只记录，不阻断（P0 降级模式）。
- 内网受管客户端可选：自签证书 + 组策略分发根证书；只对受管机器有效，不作为通用方案。
- 严格模式开关：`XIAOTU_RELAYUP_STRICT_SIGNATURE=1`。将来购买证书后可切换为强制平台签名。

## 7. relayup 0.3.1

本剧本当前使用 relayup v2 源码（`D:\projects\relayup`）重编的 `relayup_app.exe`；xiaotu 自己采集
`WinVerifyTrust` 结果并写入意图标记/日志，不依赖 0.3.1 的签名降级开关。

0.3.1 发布后：

```powershell
cd D:\projects\relayup
git fetch --tags
git checkout v0.3.1   # 以实际 tag 为准
# 重新执行本剧本；windows_e2e.ps1 会从当前源码重编 relayup_app
```

若 0.3.1 的降级开关改变了 `UpdateOptions`/updater 参数，先按它的发布说明调整
`server/src/relayup_bridge.cpp` 的 `require_*` 传参，再跑成功/失败两条链路。

## 8. 本次实跑记录（2026-11-30，`pc@192.168.2.200`）

| 项 | 成功链路 | 失败回滚链路（最终代码） |
| --- | --- | --- |
| 安装响应 | 200，`install_elapsed_ms=7034` | 200，`install_elapsed_ms=7098` |
| drain | `inflight=0`，约 7.0 s | `inflight=0 elapsed_ms=6874 timeout_ms=30000` |
| WAL | 82432 → 0 | 82432 → 0 |
| 更新前备份 SHA-256 | `641868a8…0c858a` | `4672122b…8509688` |
| 新进程 | `new_process_start` → `probe_passed` → `ready_ack` → `committed` | `new_process_start` → `probe_failed`（`XIAOTU_RELAYUP_PROBE_FAIL=1`） |
| 回滚 | 无 | `rollback_begin` → `rollback_restored`，约 8.5 s 恢复 build 28 |
| app.exe SHA-256 | 等于新包 `622270ae…` | 等于旧包 `bbeb97f3…`，不等于新包 `21057845…` |
| 意图标记 | 已清理 | 已清理 |
| 数据 | 更新前单据与慢上传单据都在 | 更新前单据与慢上传单据都在 |
| 回滚留档 | 无 | `rollback-20261130-173711.db` |

失败链路是在最终代码上重新编译 old/new 后跑的；`app_hash_matches_expected=true`、
`AFTER_BUILD=28`、`intent_exists=false` 均由脚本强校验，不再只看驱动是否退出 0。

## 9. 用户手工验收（12600K）

| 项 | 记录 |
| --- | --- |
| 机器 | i5-12600K（用户口述） |
| 时间 | 2026-11-30（记录日期；用户未提供具体时刻） |
| 更新路径 | **未提供（待补）** |
| 操作 | 用户在真机上手动执行应用内更新 |
| 结果 | 能正常更新（用户口述） |
| 备注 | 非脚本复跑，未提供日志、版本与路径；本记录不作为 relayup 路径的验证依据 |

1.0.34 已按本文第 2–4 节完成两条路径实跑，结果见第 10 节。

## 10. v1.0.34 双路径实跑（2026-11-30）

环境：12600K 构建机，`D:\projects\xiaotu-inventory`；old=build 30，new=build 31；
测试服务监听 `127.0.0.1:18080`，数据目录 `D:\xiaotu-relayup\data`。

| 链路 | 配置 | 结果 | 关键证据 |
| --- | --- | --- | --- |
| relayup 成功 | 不写 `engine`、不设环境变量，走代码默认 | 通过 | `engine=relayup`；install 200；drain 6878ms；WAL 82432→0；backup `1ebdadb1…`；build 30→31；`probe_passed`/`ready_ack`/`committed`；intent 已清；两条业务数据都在 |
| relayup 失败回滚 | 同上，`XIAOTU_RELAYUP_PROBE_FAIL=1` | 通过 | install 200；drain 6904ms；WAL 90672→0；build 30→31→30；`probe_failed`→`rollback_restored`；丢弃库 `rollback-20261130-191932.db`；intent 已清；两条业务数据都在 |
| legacy 回退 | `config.toml` 写 `[update] engine = "legacy"`，不设环境变量 | 通过 | `engine=legacy`；install 200；build 30→31；替换 312ms；慢上传完成后才退出；`app_hash_matches_expected=true`；两条业务数据都在 |

说明：

- relayup 成功链路的驱动 `install_elapsed_ms=7124`、`restart_elapsed_ms=8547`；失败链路分别为 7052ms、8525ms。drain 的 6.9s 来自 8 秒慢上传先跑了 1 秒，收敛条件是 `inflight==0`，不是 30 秒上限。
- legacy 链路的驱动 `install_elapsed_ms=312` 只覆盖“准备替换”，`restart_elapsed_ms=7142` 才包含旧进程退出、替换和重启；它没有更新前备份与探针回滚，这是旧路径的既有行为，回退只作为退路，不作为新默认。
- 本次实跑发现并修复了 legacy 验签兼容问题：服务端按旧参数 `--file <下载文件>` 调用，`manifest_v2.py` 原先只认 `--artifact role=path`，导致 1.0.33 及更早的 legacy 更新在“下载并校验”阶段报 `UPDATE_SIGNATURE_INVALID`。现已让 `verify` 同时接受 `--file`（按哈希/大小命中清单任一产物），并加入 selftest。
- Windows 产物仍未签名；`platform_signature=unsigned`、`winverifytrust=-2146762496` 只记录不拒绝，与既定策略一致。
