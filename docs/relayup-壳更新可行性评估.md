# relayup 壳更新可行性评估（Windows 桌面壳）

> **历史说明（2026-12-01）**：本文第 1 节「壳目前是 mote 模式」描述的是 1.0.24–1.0.35 的基线。1.0.36 起已按本方案落地：安装版 `file` 模式只替换壳 exe，绿色版 `archive` 模式整树替换；1.0.38 起 relayup 0.3.3 修复非 ASCII 安装路径并加壳侧看门狗。落地后的现网口径见 [release-notes-1.0.38.md](release-notes-1.0.38.md) 与 [relayup-1.0.38-发版清单.md](relayup-1.0.38-发版清单.md)。

> 状态：P0 已提交；P1 绿色版整树更新已实现（预检 + 用户文件保护），archive 解压替换、整树
> ready/回滚、真实壳 GUI `installUpdate()` + https v2 清单下载均已在 H255 真机实测（2026-12-01）。
> 范围：只评估把 Windows 桌面壳（`xiaotu-shell.exe`）的自动更新从 mote/Inno 换成 relayup 的可行性，并给出 P0 落地口径。服务端 relayup 链路（`xiaotu-server.exe`）不在改造范围内。

## 结论

技术可行，但不是“换一个更新库”级别的改动。三个硬约束决定了形态：

1. relayup 的 `tree` 模式会整目录 rename 替换安装根，安装版里的 `unins000.exe/.dat` 会被一起换掉，卸载入口失效；因此**安装版只能走 `file` 模式（只替换 `xiaotu-shell.exe`）**。
2. 一个 relayup 清单只有一个 artifact，壳和 server 不能共用一条 feed；必须拆 `xiaotu-shell` 独立源，版本号、灰度桶、work_root 都独立。
3. GUI 进程的就绪语义要新写：relayup 要求新进程在 `health_timeout` 内 `report_update_ready(build)`，否则回滚。壳目前没有链接 relayup，也没有 ready 上报。

P0 采用：**独立 `xiaotu-shell` relayup 源 + `file` 模式只换壳 exe + 壳侧 relayup bridge 与 ready/failure 上报 + 更新前停 server**；Inno 安装包保留，作为多文件/跨 DLL/大版本通道。

## 现状（代码事实）

- 壳当时是 mote 模式（1.0.24–1.0.35）：安装版 `CreateProcess setup.exe /VERYSILENT /CLOSEAPPLICATIONS /RELAUNCH=1`，替换与重启交给 Inno；绿色版 `explorer /select` 打开更新包目录，用户手动覆盖（`shell/win/updater_win.cpp` 的 `IInstaller::install`）。
- 安装版/绿色版由 HKCU 卸载键 `{AppId}_is1` 判定，壳按形态选择 setup 或 portable artifact（`shell/win/updater_win.cpp`）。
- 壳拉起同目录 `xiaotu-server.exe`，并把它挂在 Job Object 上；`WM_CLOSE` 会带走 server 进程树（`shell/win/main.cpp`）。
- 服务端是“v2 清单做判定 + relayup feed 做安装”的两段式，relayup 只替换 `xiaotu-server.exe`，并在启动后做业务探针与 `report_update_ready`（`server/src/relayup_bridge.cpp`、`docs/relayup-适配方案.md`）。
- 桌面安装里 server 的 `[update] manifest_url` 默认为空，即**桌面端目前只有壳在查更新**；网络版只有 server 在更新。两种部署形态互斥。
- relayup 单文件 artifact → `file` 模式只替换 `install_root/relaunch_exe`；`archive=true` → `tree` 模式整目录 rename（`relayup/src/transaction_apply.cpp`）。清单支持 channel、rollout、device_id、最低系统/架构、Ed25519 签名、健康超时与回滚。
- 绿色包内容：`xiaotu-shell.exe`、`xiaotu-server.exe`、`libcrypto/libssl`、`relayup/`。界面由 server 提供，壳本身很小（约 780 KB），壳的修复通常只需换 exe。

## 五个关注点

### 1. 替换时机

relayup 的语义是“宿主决定更新 → 调 `apply_and_relaunch` → 宿主优雅退出 → 更新器等旧 PID 退出后替换并重启”。

壳侧需要新增：

- 更新前停止 server（现有 `WM_CLOSE → shutdown_child` 已经会经 Job Object 带走 server 树）。
- 更新器进程使用 `CREATE_BREAKAWAY_FROM_JOB` 启动，避免被壳的 Job 连坐（server 侧已有先例）。
- 原 `update-launch.json` / `install-result.json` / `apply-state.json` 的结果回传并入 relayup journal；新壳启动后把“成功/已回滚”结果回显一次给前端。
- 壳是单窗口 GUI，无本地编辑态，退出风险低；托盘/最小化场景要保证能真正退出。

### 2. 重启语义

- 新壳必须在 WebView2 初始化、Navigate 成功、server `/api/health` 正常之后再 `report_update_ready(build)`；server 起不来则 `report_update_failure`，由 relayup 回滚壳二进制。
- 壳当前没有链接 relayup。需要新增壳侧 bridge（参照 `server/src/relayup_bridge.cpp`，只保留壳需要的部分），并链接 relayup 的 health 客户端。
- 回滚只回二进制：壳回滚没有数据库问题，这是 file 模式的最大优势。
- WebView2 子进程退出/用户数据目录锁的时序要真机验证；失败会走回滚。
- 不允许壳整树把 server 一起替换：server 的 schema 迁移、checkpoint、备份、意图标记都在 server 侧，壳不能代做。

### 3. 与现有服务端 relayup 链路的关系

- 必须拆产品：`xiaotu-shell` 独立 feed、独立 build、独立 `work_root`/state；不能复用 `updates/stable/relayup`。
- 版本不能共用：服务端热修（如仅 server 的 build 递增）不应让壳误判有壳更新；壳继续用 `/api/health` 的 `min_supported_version` 做兼容闸门。
- relayup 的锁按 `work_root`，不是安装根；两个 updater 各自 work_root 时不互斥。桌面形态保持 server 自更新关闭，只留壳一个入口。
- 更新顺序：壳只负责自己；server 的更新由 server 自己做，壳的 ready 可以等 server health，但不替 server 升级。

### 4. 安装版 vs 绿色版

- 安装版：只能用 `file` 模式。Inno 的卸载器、快捷方式、注册表项都在安装根里，整树替换会破坏卸载。DLL/relayup 组件这类多文件更新仍走 Inno 安装包。
- 绿色版：`tree` 模式天然合适，但 P0 先与安装版统一走 `file` 模式（只换壳 exe），避免用户目录文件被整树替换删除；后续可评估绿色版整树自动更新。
- 绿色版可能位于只读介质/U 盘/网络盘：relayup 要求安装根父目录可写且同卷 rename，失败时回退到现有的“打开更新包目录手动覆盖”。

### 5. 未签名分发

- relayup 默认不强制平台签名；沿用服务端链路的 `allow_untrusted_platform_signature=true`，只记录 `WinVerifyTrust` 结果，信任锚仍是 Ed25519 清单签名。不能开启 `require_signing_identity`。
- 相比 Inno：少一次运行 `setup.exe` 的拦截面；新壳 exe 仍可能被杀软行为拦截。relayup 自己下载不写 MOTW，通常不触发 SmartScreen。
- 杀软锁文件会导致 rename 失败并回滚；需要在 12600K + 真实杀软环境按 journal 验证。

## P0 实施口径

1. **独立源**：新增 `updates/<channel>/shell-relayup/manifest.json` 与 `xiaotu-shell-<version>-win64.exe`；产品名 `xiaotu-shell`，`install_root` 为安装目录，`relaunch_exe=xiaotu-shell.exe`，单文件 artifact。
2. **壳侧 bridge**：新增壳用的 relayup 封装（check / download&stage / apply_and_relaunch / journal 恢复 / ready & failure），复用 relayup 的 `UpdateManager` 与 health 客户端。
3. **更新状态**：保留现有 `updater_win` host object API 与前端协议；状态由 bridge 映射回现有状态字段，避免前端改动。
4. **退出与重启**：安装动作改为“停 server → apply_and_relaunch → 壳退出”；更新器独立于 Job。新壳启动后等 WebView2 + server health 通过再报 ready。
5. **回退通道**：relayup 源不可用、清单为 archive（跨 DLL/大版本）或壳不符合条件时，回落到现有 Inno setup / 绿色包手动覆盖路径。
6. **发布**：发布脚本为壳额外生成并上传 `xiaotu-shell` feed；灰度用 relayup 的 `rollout` + `device_id`。

## P0 实现落点

- 清单与判定：`core/src/update.cpp` 新增 Windows `artifacts.shell` 角色（`prefer_shell` 时优先）；`core/src/update_engine.cpp` 把 `manifest_artifact_role` 透传到状态 JSON。
- 壳桥：`shell/win/shell_relayup.{h,cpp}`（独立 C++23 编译单元，产品 `xiaotu-shell`，`file` 模式，`relaunch_exe=xiaotu-shell.exe`）。
- 安装分流：`shell/win/updater_win.cpp` 在 `manifest_artifact_role=shell` 或文件名为 `xiaotu-shell-*.exe` 时走 relayup，其余走 Inno / 绿色包。
- 启动时序：`shell/win/main.cpp` 默认清单改为 `updates/<channel>/shell/manifest.json`；新壳等 WebView2 导航成功 + server 存活后 `report_update_ready`，启动失败报 failure；server 子进程环境剔除 `RELAYUP_*`，避免抢占健康管道。
- 发布：`publish_windows.sh` 与 `release-windows.yml` 生成/上传壳 v2 清单、壳 relayup feed 与 `xiaotu-shell-<ver>-win64.exe`；`SHELL_UPDATE_MODE=inno` 改发 setup，`skip` 不触发壳更新。
- 回滚：只回 `xiaotu-shell.exe`；server / 数据库不参与壳回滚。

## 验证状态（2026-11-30）

- Windows 构建：`xiaotu-shell.exe`、`xiaotu-server.exe`、core `update_smoke` 全部通过。
- 便携包真机冒烟：本地 shell 清单（签名、build 高于当前）被接受，状态里
  `manifest_artifact_role=shell`、版本/构建号正确；server 子进程正常拉起；
  relayup 配置成功（`relayup/relayup_app.exe` 被识别）。
- 顺带修复：壳的 WinHTTP 传输不解析 URL 显式端口，本地端到端测试无法指向
  `http://127.0.0.1:<port>`；已支持 host:port，生产默认 443/80 行为不变。
- 未在真机验证：relayup 实际替换 `xiaotu-shell.exe`、ready 成功提交、
  ready 超时回滚、旧壳不退导致 updater 等待。这些需要 https 产物源或正式发布，
  建议随下一次 tag 发布在安装版上做回归。

## P1 实施口径（绿色版整树）

- 范围：仅绿色版（`{AppId}_is1` 不存在）走 `tree` 模式；安装版继续 `file` 模式，
  Inno 安装包仍是多文件 / 跨 DLL 版本的通道。
- 产物：v2 壳清单同时带 `shell`（单文件）与 `shell-tree`（根目录即安装根内容的 zip）；
  绿色版优先 `shell-tree`，安装版优先 `shell`。壳侧 relayup 分两条 feed：
  `shell-relayup`（file）与 `shell-relayup-tree`（archive）。
- 可写预检：下载前先检查安装根父目录可写（rename 发生在父目录）；不可写直接
  `READONLY`，不浪费下载，并回退“打开更新包目录手动覆盖”。
- 用户文件保护：暂存后对比“当前安装根文件集合”和“新 payload 文件集合”。安装根里
  任何不在新 payload 中的文件（含符号链接/重解析点）都会让整树替换把它挪走，
  因此直接拒绝（`USER_FILES`）并回退手动覆盖；不静默删除用户文件。
- 更新器位置：整树替换会把 `install_root/relayup` 一起挪走，所以 tree 模式先把
  `relayup_app.exe` 复制到数据目录 `relayup-shell/updater/`，从安装根之外拉起更新器。
- server 一并替换：绿色版以整包为更新单位，新 server 启动时照常跑 schema 迁移；
  新壳等到 server + WebView2 就绪才 `ready`，失败则整树回滚（旧 server 一起回来）。
- 发布：`SHELL_UPDATE_MODE=auto` 在同时有安装包与绿色包时发布 `full`——壳清单写
  `artifacts.setup + artifacts.shell-tree`、**不写 shell**：安装版因没有 shell 可选项
  回落到 setup（Inno 全量，壳与 server 一起换），绿色版仍选 shell-tree 整树替换。
  全量发布不能只写 shell：安装版选到 `shell` 时 relayup `file` 模式只替换
  `xiaotu-shell.exe`，server 会永远停在旧版，服务端业务修复传不到安装版用户。
  只发单文件用 `file`（仅限“只改壳”的紧急热修），没有 setup 的壳专发包用
  `file+tree`，只发安装包用 `inno`，只改服务端用 `skip`。

## P1 验证状态（2026-12-01）

- 单元测试：`tests/shell_tree_precheck_test.cpp` 覆盖可写、payload 缺壳、用户文件、
  符号链接与父目录只读；macOS 与 Windows 均通过。
- 发布工具：`test_make_tree_zip.py` 覆盖顶层目录剥离、根目录归档、越界路径、
  必需文件与 `expanded_size` 一致性；`manifest_v2` / `guard` selftest 通过。
- Windows 构建：`xiaotu-shell.exe`、`xiaotu-server.exe`、core 与预检测试全部通过。
- 真机角色冒烟：同一份壳清单含 `shell` + `shell-tree` 时，安装版选 `shell`，
  绿色版（临时移除再恢复卸载键）选 `shell-tree`，状态里的 URL/字节数与树产物一致。
- H255 真机联动（2026-12-01，`192.168.2.125`，Win11 + VS2022）：从 relayup 源码
  （0.3.2）现编 `relayup_app.exe` / `relayup_sign.exe`，用仓库 `shell/win/shell_relayup.cpp`
  编无界面驱动，直接调用与壳相同的 `shell_relayup_run_update(..., tree_mode=true)`；
  feed 用本机文件目录（`FileSystemProvider`），树归档 46,374 B、展开 105,010 B。
  - 成功链路（ready）：归档解压到 staging payload 且哈希与预期一致 → 整树 rename
    换入 → 新树中的进程调用 relayup `report_update_ready` → journal `committed`、
    `health_passed=true`；安装根 `xiaotu-shell.exe` 为新树哈希、`server.txt`/`version.txt`
    已替换、新增 `lib/added.txt` 存在；旧树完整保留在事务备份目录（旧 exe 哈希一致）。
  - 回滚链路（failure）：新树进程调用 `report_update_failure` → journal `rolled_back`；
    安装根恢复旧树（旧 exe 哈希一致、`server.txt` 恢复、`lib/added.txt` 消失），
    被拒绝的新树留在 `rejected/`，relayup 重启旧 exe（驱动日志第二次启动）。
  - 清理：H255 上的 `C:\xiaotu-tree-e2e`（源码、构建、feed、运行目录、进程）已全部删除；
    12600K 未参与本次验证。
- H255 完整真壳链路（同日第二轮）：在 H255 装 OpenSSL 4.1 后，从 HEAD 编出真实
  `xiaotu-shell.exe`（build 99/100，链接 relayup + WebView2），绿色版布局运行，并在注册表
  伪造“本机装了正式版”的卸载键（`InstallLocation` 指向别处）。本机自签名证书导入
  Root 后起 https 静态源，v2 壳清单同时含 `shell` 与 `shell-tree`。
  - 实测：通过 WebView2 DevTools 协议调宿主对象 `updater_win.checkNow()` → 壳内引擎
    下载 https v2 清单与树产物（`pending_path` 就绪）→ 调 `installUpdate()` → 壳退出、
    relayup 完成整树替换 → 新壳启动、WebView2 导航完成后 `report_update_ready` →
    journal `committed`、`health_passed=true`；安装根为新壳哈希，server 由新壳拉起。
    自动化入口是壳新增的 `XIAOTU_SHELL_WEBVIEW2_ARGS`（仅诊断用，未设置时行为不变）。
  - 同时验证两处缺陷修复：① 预置 2 个历史事务目录，更新后只剩 1 个（启动时按 mtime 收敛）；
    ② 存在安装版卸载键但当前目录与 `InstallLocation` 不一致时，绿色版仍选 `shell-tree`
    （journal `install_mode=tree`），不再误走单文件。
  - 清理：`C:\xiaotu-e2e`、计划任务、自签名证书、伪造卸载键与残留进程均已清除；
    12600K 未参与。
- 仍未覆盖（如实标注）：
  1. 生产域名 + 正式证书的 https 产物源（本次用本机自签名证书，已临时导入 Root）。
  2. 安装版 `file` 模式真实 Inno 升级（本次实跑的是绿色版 `shell-tree`）。
  3. 用真实 WebView2 壳制造 ready 失败/超时的回滚（回滚协议已由上一轮 relayup 健康协议覆盖）。
  4. 多轮连续升级后的长期备份收敛（本轮只验证一轮；逻辑按 mtime 阈值收敛）。

## 验收矩阵

- 安装版：正常升级、壳起不来、ready 超时、旧壳退出不干净、杀软锁文件。
- 绿色版：目录可写、目录只读（应回退手动）、升级后 server 正常拉起。
- 每种场景断言：relayup journal 状态、回滚后旧壳能起、server 由新壳正常拉起、前端只提示一次结果、`updater_win.json` 状态不残留 pending。
