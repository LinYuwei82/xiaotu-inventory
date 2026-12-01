# xiaotu 服务侧 relayup 适配方案

> 状态：已实现并通过 macOS 构建与 32 项 ctest；Windows 已用真实 relayup v2 跑通成功与失败回滚链路（见 `docs/relayup-Windows实跑剧本.md`）。目标是在不改变已发布 1.0.32 更新路径的前提下，补齐优雅停服、DB checkpoint、更新前备份和真实业务健康探针。1.0.34 起 `relayup` 成为默认更新路径；1.0.35 起旧引擎与就地回退开关全部删除，更新固定走 relayup。1.0.36 起 Windows 桌面壳也由随包 relayup 接管（安装版 `file` / 绿色版 `archive`）；1.0.38 起 relayup 0.3.3 修复非 ASCII 安装路径并加壳侧看门狗。`919ba65` 不回退，1.0.35 视为第三步已执行；观察期顺延到 1.0.35 之后，口径见 [1.0.35-旧更新路径删除清单.md](1.0.35-旧更新路径删除清单.md)。

## 0. 已确认决策

1. 目标更新器是 C++ `/Users/lin/Projects/relayup`（v2 协议），不是 relayup-rs。
2. 接受“跨 schema 回滚丢失更新开始之后的新写入”，但通过“停接单 → drain → checkpoint → 备份 → 探针”把窗口压到只含新版本自身的初始化写；新进程启动顺序固定为：打开库 → 迁移 → 绑定端口但不接单 → 业务探针 → `report_update_ready` 收到 ack 后才 serve。
3. 破坏性迁移（删列、改类型、改名）不得与更新器切换同一版本发布；拆成两个版本，保证旧版本仍能读新库。
4. 回滚不直接覆盖：被丢弃的库另存为 `rollback-<时间戳>.db`，记录 `from_build`、`to_build`、`update_id`、时间窗、丢弃原因。
5. 更新前备份保留默认 3 份。
6. 不做 WAL 归档/双写零丢失方案。
7. **Windows 不购买代码签名证书**：清单 Ed25519 是唯一硬性门槛；`WinVerifyTrust` 结果只记录、不拒绝；“未签名”状态写入更新意图标记（journal）与日志；保留严格模式开关，将来购买证书可切换。macOS 继续保持 Developer ID 签名与公证。
8. 用户侧告知：安装说明与发布说明必须写清首次运行可能遇到 SmartScreen 提示及继续方式。
9. 内网可选缓解：自签证书 + 组策略分发根证书，只对受管客户端有效，不作为通用方案。
10. 现有安装器是 per-user（`PrivilegesRequired=lowest`，`{localappdata}\Programs`），P0 使用 relayup 普通用户模式，不需要提权 helper。

## 1. 现状定位

| 关注点 | 现有实现 | 缺口 |
| --- | --- | --- |
| 更新触发 | `POST /api/update/install`，`server/src/update_routes.cpp:300-341`：下载包后调用 `schedule_update_replace`，800 ms 后 `server_->stop()` | 没有 drain 计数；`maintenance_` 只在健康接口返回，不拦截新请求；没有 checkpoint/备份 |
| 停服 | `HttpServer::stop()`，`server/src/http_server.cpp:272-296`：取消下载任务、join 调度/下载线程、`server_->stop()` | httplib 只关闭监听套接字，没有“停接单 → 等在途请求归零”的服务层闸门 |
| checkpoint | 仅恢复流程里 `PRAGMA wal_checkpoint(TRUNCATE)`，`core/src/backup.cpp:479-483` | 更新/停机路径没有 checkpoint 入口 |
| 备份 | `backup_database()`，`core/src/backup.cpp:388`；每日调度在 `cli_main.cpp` | 更新路径不调用；没有“更新前必备份”的强制约束 |
| 健康 | `GET /api/health`，`server/src/health_routes.cpp:22`：版本/模式/能力/schema 等握手信息 | 没有业务读写探针；没有调用 relayup `report_update_ready()` |
| 实例锁 | `InstanceLock`，启动时持有到进程退出 | 停服期间需继续持锁，避免新实例抢跑 |

relayup v2 的约束（`/Users/lin/Projects/relayup/docs/v2-protocol.md`、`include/relayup/health.h`）：relayup 是嵌入式库，不反向调用 xiaotu HTTP；宿主调用 `apply_and_relaunch()` 后必须自行优雅退出，更新器等待旧 PID 退出、替换并重启新进程；新进程真正可用后调用 `report_update_ready(build)`，失败/超时/提前退出都会触发旧版本回滚。relayup 只回滚二进制，不负责数据库 checkpoint 和备份。

## 2. 职责边界

- **xiaotu 主进程**：决定何时更新；停接单、等在途请求、checkpoint、备份、写更新意图标记，然后调用 relayup `apply_and_relaunch()` 并退出。
- **relayup**：二进制事务、等待旧进程退出、替换、启动新进程、健康超时与二进制回滚。
- **新版本进程**：完成 DB 打开/迁移后执行业务探针，通过后 `report_update_ready()`，收到 ack 才对外服务。
- **旧版本重启**：发现“未提交的更新意图”且当前 build 是 from_build 时，先用更新前备份恢复 DB，再走正常启动。

不新增公网 HTTP 停机接口。relayup 是嵌入式库，停服由 xiaotu 自己触发；避免把“停服”暴露成可被远端调用的 API。

## 3. 成功链路时序

1. **预检**：更新互斥锁；拒绝导入/恢复进行中；检查磁盘空间 ≥ 备份 + 新包；确认当前无未完成更新标记。
2. **停接单**：`accepting_=false`；HTTP 中间件对除 `/api/health` 和内部状态外的请求返回 `503 MAINTENANCE`；关闭新事务入口。
3. **drain**：等待在途 HTTP 请求计数归零（收敛条件 `inflight_ == 0`），上限 30 s；超时则中止更新并恢复接单，不强杀请求。实测 6.9–7.0 s 是在等慢上传完成，不是等 30 s 兜底。暂停每日备份调度和更新下载调度。
4. **checkpoint**：`PRAGMA wal_checkpoint(TRUNCATE)`；确认 `app.db-wal` 为 0 字节；对主库做 fsync。
5. **更新前备份**：调用 `backup_database()`，命名 `pre-update-<from_build>-to-<to_build>`；校验备份可打开、schema 可读、SHA256 记录。
6. **写意图标记**：`<data_dir>/update-intent.json` 原子写入：
   ```json
   {"state":"prepared","from_build":28,"to_build":29,"update_id":"...",
    "backup":"backups/...db","backup_sha256":"...","started_at":"..."}
   ```
   同时写 `update-timeline.jsonl`。
7. **进入 applying**：调用 relayup 前先把标记改为 `state=applying`，避免旧进程在交接瞬间崩溃时回滚后误丢标记。
8. **调用 relayup**：`apply_and_relaunch(staged)`；失败则删除意图标记、恢复接单、返回错误；成功后响应客户端并 `server.stop()`，主线程正常返回 0。
9. **退出**：relayup 检测旧 PID 退出后替换并重启。
10. **新进程探针**：打开 DB（迁移保持现有事务语义）→ 绑定监听端口但不接单 → 执行业务探针 → `report_update_ready(build)` 收到 ack 后才开始 serve。
11. **commit**：收到 relayup ack 后将意图标记改为 `committed` 并删除；备份按保留策略保留 N 份（默认 3）。

## 4. 真实业务健康探针

在对外服务前执行，任一步失败即 `report_update_failure()` 并以非 0 退出：

1. `PRAGMA quick_check` 或等价轻量完整性检查；确认 `schema_version` 等于本程序目标版本。
2. 关键表存在且可读：`item`、`warehouse`、`stock_balance`、`stock_ledger`、`doc_header`、`doc_line`、`app_setting`。
3. 真实写事务：`BEGIN IMMEDIATE` → 向专用 `health_probe` 表（或 `app_setting` 的测试键）写入并读回 → `ROLLBACK`；验证写入路径、锁和回滚都正常，且不留残留。
4. 读取一条库存汇总与一条单据头，验证业务查询链路。
5. 校验更新前备份仍存在且 SHA256 匹配（用于失败回滚）。
6. 左右探针整体限时（例如 5 s），超时视为失败。

不把“`/api/health` 返回 200”当作可用；HTTP 200 只作为附带检查。

## 5. 失败回滚

- **探针失败/超时/新进程提前退出**：relayup 把新二进制移到 `rejected`，恢复 `old` 并重启旧版本。
- **旧版本启动时**：
  - 若存在 `state=applying` 且 `from_build == 当前 build`：用 `backup` 恢复主库；`restore_database()` 在覆盖前生成的现场副本改名为 `rollback-<时间戳>.db` 留档，校验 schema/完整性，成功后删除意图标记并正常启动。
  - 恢复失败：拒绝启动并保留现场，不对外服务；日志与 `update-timeline.jsonl` 记录失败原因。
  - 若 `state=committed`：只清理标记，不恢复。
  - 若 `from_build != 当前 build` 且 relayup handoff 仍活跃：保留标记，交给新进程探针；不在打开数据库前抢先删除。
- **数据边界**：更新开始后到探针失败之间的新写入会随备份恢复丢失；这是跨 schema 回滚的必要代价，需在 UI 明确提示。若目标版本不改 schema，可选择只回滚二进制、不恢复 DB，由标记中的 `schema_changed` 决定。
- 现有 `DATABASE_TOO_NEW` 保护保留：即使恢复流程异常，旧版本也不会打开更高版本库继续写。

## 6. 与旧更新路径的隔离（1.0.34，1.0.35 已收口）

- 新增 `server/src/relayup_bridge.cpp`（C++23 独立静态库）与 `server/src/update_intent.cpp`（C++20）；1.0.34 曾保留旧替换脚本作为 `legacy` 回退。
- Windows 构建默认链接 relayup，并自动查找仓库同级 `../relayup`（也可用 `-DXIAOTU_RELAYUP_DIR` 指定），不再要求显式 `XIAOTU_WITH_RELAYUP=ON`。
- 1.0.35 起旧替换脚本、`[update] engine` 与 `XIAOTU_UPDATE_ENGINE` 已删除，`/api/update/status` 不再返回 `engine`；更新固定走 relayup，回退只能重装 1.0.34。1.0.34 遗留的 `[update] engine` 键会被忽略并写告警，不阻断启动。
- 不新增公网停机接口；停服由安装请求内部触发。
- 探针写事务使用 `app_setting` 的临时键并 `ROLLBACK`，不新增表、不升级 schema；因此 1.0.32 与测试 build 29 的 schema 都是 v40。
- Windows 平台签名：`require_platform_signature/notarization/signing_identity` 默认 false（P0 降级模式）；xiaotu 自己调用 `WinVerifyTrust` 并把 `state`/HRESULT 写入 `update-intent.json` 与日志，只记录不拒绝。严格模式开关为 `XIAOTU_RELAYUP_STRICT_SIGNATURE=1`。

## 7. Windows 验证

在 `pc@192.168.2.200` 上用真实 xiaotu 服务、真实链接的 relayup v2 跑，不使用协议替身；测试驱动只负责登录、造业务数据和慢上传，不参与替换。完整可照抄命令见 `docs/relayup-Windows实跑剧本.md`。

**成功链路（已实跑）**
- old=build 28，new=build 29；清单 Ed25519 校验通过；平台签名状态 `p0-unsigned`。
- 慢上传（约 7 s）在更新开始前已进入在途计数，drain 等待其完成后才 checkpoint：`install_elapsed_ms=7034`。
- WAL：`wal_before=82432` → `wal_after=0`。
- 更新前备份：`app-20261130-164158-pre-update-28-to-29.db`，413696 字节，SHA-256 `641868a8…0c858a`。
- `app\xiaotu-server.exe` 从 old SHA `150aa9c4…` 替换为 new SHA `622270ae…`。
- 新进程 build 29 探针通过 → `ready_ack` → `committed`；意图标记删除；业务数据与慢上传数据均保留。
- 时间线完整：`drain_complete → checkpoint → prepared → applying → handoff_marker_kept → new_process_start → probe_passed → ready_ack → committed`。

**失败链路**
- 启动 old 时设置 `XIAOTU_RELAYUP_PROBE_FAIL=1`，新进程探针必然失败并 `report_update_failure` 退出。
- relayup 恢复 old 并重启；旧版本按 `state=applying + from_build==28` 用备份恢复 DB，生成 `rollback-<时间戳>.db`。
- 校验 old build 28 恢复服务、业务数据与更新前一致、意图标记清理、失败原因与回滚文件可查。

每一步记录实际时间戳、PID、WAL 大小、备份 SHA 和结果；无法测试的项（如真实 relayup helper 安装、0.3.1 严格签名开关）单独标注。

## 8. 实跑条件与缺口

**已具备**
- Windows 构建机 `pc@192.168.2.200`，MSVC BuildTools 14.44 + Ninja，仓库 `D:\projects\xiaotu-inventory`，relayup 源码 `D:\projects\relayup`。
- 测试目录 `D:\xiaotu-relayup`：`app`（安装根）、`tools\relayup_app.exe`、`feed`（清单+签名+新 exe）、`keys`（Ed25519）、`data`（DB/日志/备份）、`work`（journal/staging）。
- admin 口令（初始化时需连续执行两次 `--set-password`，第二次才会清掉 `must_change_password`）。
- 无需管理员会话：安装器 per-user，relayup 普通用户模式即可写 `%LOCALAPPDATA%\Programs`。
- Python 3.11、curl、PowerShell 均可用。

**尚缺/注意**
- relayup 0.3.1 的“签名降级开关”未发布；当前用 0.3.1 之前的 v2 源码重编 updater，xiaotu 侧自行记录 `WinVerifyTrust`，不依赖该开关。0.3.1 发布后按其 tag 重编 `relayup_app.exe` 再跑一遍剧本即可。
- Windows 代码签名证书不采购（已确认）；安装/发布说明需补 SmartScreen 提示；内网自签+GPO 只作为受管客户端可选缓解。
- 真实 relayup helper 提权安装未测，因为 P0 不走 helper；若未来改为 `Program Files` 安装，需要单独验证 helper 身份与提权。

## 9. 已知限制

**增量清单里的中文目标路径（relayup ≤ v0.3.7）**

- 现象：清单 `deltas[].files[].path` / `deletes[]` 含中文时，Windows 上 `install_delta_file` 用 `payload / file.path` 直接由 UTF-8 `std::string` 构造 `path`，按 ANSI（CP936）解释，staging 里出现乱码文件（例如 `中文目录/说明.txt` 变成 `涓枃鐩綍/璇存槑.txt`），最终树哈希不匹配 `HashMismatch`。v0.3.3 与 v0.3.7 行为一致。
- 证据：2026-12-01 在 12600K 上用同一用例对照，v0.3.3 与 v0.3.7 均复现；同时确认树哈希本身已对齐——v0.3.7 对含中文名的目标树算出 `bfd7ce08…`，与 UTF-8 发布侧一致，v0.3.3 算出 `0f082839…`（GBK 字节）。
- 当前影响：xiaotu 安装树没有中文文件名，且 Windows 更新未启用增量（走整包 archive / setup），所以现网不受影响。
- 约束：在 relayup 修复（`install_delta_file` / `apply_delta_deletes` 改用 `path_from_utf8`）前，不要给增量清单引入中文目标路径；发布工具生成 delta 时保持 `path`/`deletes` 全 ASCII。

