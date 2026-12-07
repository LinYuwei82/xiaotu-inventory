# 小兔进销存 2.0：独立新仓 · 一次性重写方案

> 体检日期：2026-12-05  
> 1.x 源仓：`/Users/lin/Projects/xiaotu-inventory`  
> 源基线：`main@b1d3582c53e11c195f711187e6bb05a516d16f40`  
> 1.x：`1.0.43` / build 42 / schema v40  
> 2.0：`VERSION.txt=2.0.0`；build 从旧线最大已发布值之后继续，当前建议 43，首次发布前重算  
> Fenestra 参考提交：`f9463c415762f76e589b0eef2c84a8740f42d3bb`，实施时锁定  
> 当前状态：**方案调整，尚未复制仓库、修改 remote、删除代码、打 tag 或发布**。  
> 配套附录：[文件级实现与拆分清单](重构方案-文件级映射.md)。

## 一、最终路线

### 1.1 仓库与产品线

- 以指定提交完整复制 `.git`、历史和 tag 为独立新仓；核对后删除旧 `origin`/`github`，只保留新仓远端。
- 旧仓只维护 1.x，不接收 Fenestra/Vue 3 重写；新仓独立演进，不与 1.x 持续双向合并。
- 单次安全修复如需跨线，只能人工移植并重新验证，不建立长期同步机制。
- 新仓 `2.0.0` 是 2.x 首版；没有 2.x 历史用户，因此**不做 1.x 数据、旧更新协议和旧前端兼容**。
- 不提供 1.x→2.x 自动升级，不提供 2.x→1.x 降级，不共享更新通道。

### 1.2 “一次性重写”的准确含义

2.0 首版只保留一套产品架构：

```text
Vue 3 + TypeScript + Vite
        ├─ 桌面模式：回环 HTTP / JSON + Fenestra 原生 IPC
        └─ 网络模式：--server 向受支持浏览器提供 HTTP / JSON，无 IPC
                              ↓
        现有 C++ server + core + SQLite（保留业务语义）
```

一次性重写：

1. **全部前端**：删除旧 `web/` 产品入口，所有页面用 Vue 3 实现。
2. **全部桌面壳**：删除旧 Win32/WebView2、macOS WebView 和进程/更新壳代码，只保留 Fenestra 入口。
3. **全部更新层**：删除 relayup/Sparkle/旧更新器和 schema v2 决策链，直接使用 Fenestra 签名信封、v1 profile、下载校验、防重放、渠道与 ApplyStrategy。

明确不做：

- 不保留双前端、双壳、双更新器开关；
- 不做新旧路由灰度、旧页面回退开关或新旧更新协议双读；
- 不做 1.x 账套导入、原地升级、旧备份恢复或旧 schema checksum 兼容；
- 不保留旧浏览器 DOM/JS UI，但**保留 `--server` 网络部署能力**，由同一 C++ server 向受支持浏览器提供新的 Vue 前端；桌面模式仍使用回环地址；
- 不新增公有云 SaaS、内置公网穿透或自动 TLS 等未确认的网络产品形态；
- 不为了“以后可能兼容”保留抽象层、适配器或历史迁移包袱。

“一次性”指**产品只有一次切换、没有长期双轨**；开发过程仍可按业务模块提交和验证，不是要求一个巨型 commit。

### 1.3 业务范围

按“对齐 1.x 全部现有功能”执行，而不是只做骨架：

- 主数据、分类、条码、导入导出、停用/合并；
- 采购、销售、退货、订单、其他出入库、调拨、盘点、成本调整；
- 库存余额/流水、期初、成本与负库存策略；
- 收付款、应收应付、对账、核销/冲销；
- 采购/销售/库存/利润/账龄/资金等报表与导出；
- 用户、角色权限、审计、设置、备份恢复、打印模板；
- edition 能力与额度限制；
- About、诊断、更新和桌面生命周期。

保留 C++ `core/server` 的事务、幂等、乐观锁、权限、审计、成本、库存和备份规则。若还要重写 core/server 或重新设计业务模型，属于另一个量级的全系统重写，不在本方案的“前端、壳、更新层”范围内。

## 二、体检结论与保留边界

### 2.1 规模

按第一方源码、脚本、SQL、样式统计（排除第三方/构建/依赖）：473 个文件、约 83,629 行，35 个文件超过 500 行。C++/JS/CSS 口径为 412 个文件、约 69,099 行，其中 27 个超长。

重点：

- `tests/core_smoke.cpp` 4,407 行、`tests/api_smoke.cpp` 1,671 行；
- `shell/win/main.cpp` 1,962、`shell/mac/webview.mm` 1,180；
- `core/src/document_persist.cpp` 1,034、`backup.cpp` 966、`update.cpp` 903；
- `tools/release/guard.py` 1,502、`manifest_v2.py` 811；
- 旧前端约 25 个固定页面入口、8 个 codegen 主数据页、约 121 处 HTML 字符串注入点。

完整文件映射见附录。旧 `web/shell/update` 不按长期维护代码投入拆分；可直接删除并以 Git 历史/旧仓为参考。核心和测试中的超长文件在实现对应模块时拆分。

### 2.2 直接复用

- `core`：单据、库存、成本、往来、权限、备份、打印和迁移最终结构。
- `server`：HTTP 路由、guard、Session/CSRF、幂等、错误码、导入导出和文件下载。
- `tools/codegen/schema`：主数据、权限、edition 的单一事实源；代码生成目标改为 Vue/TS。
- 现有核心/API/备份/并发测试：作为业务回归安全网。

### 2.3 不顺延到 2.0 的旧包袱

- v001–v040 历史迁移和旧账套升级测试；
- 旧 schema v2 manifest、灰度/白名单/强制/最低 OS/账套升级的专有字段；
- Sparkle appcast、relayup、旧 downloader/helper、旧安装器更新逻辑；
- 旧前端全局 state、手工 DOM、旧模板生成器和旧浏览器兼容代码；
- 旧 Windows Inno 脚本与旧 macOS 壳打包路径。

## 三、分叉与发布硬门禁

“不兼容”不等于“不隔离”。以下门禁仍必须执行，否则复制来的工作流可能把 2.0 包发到 1.x stable，或两版互相覆盖数据。

### G0：冻结源与未提交资产

1. 重新核对源 commit、工作树、两个旧远端和 tag；若 main 前进，重新确认是否仍以 `b1d3582` 为基线。
2. 先在新远端**禁用 GitHub Actions / Gitee Go 自动流水线**，或将新仓设为私有且确认无任何启用的 tag 触发器。**禁止直接 `git push --mirror`**：镜像会推送全部旧 `xiaotu-v1*` tag，可能触发复制来的发布工作流并上传旧 feed。
3. 先备份当前旧仓未提交的方案、经验库、README 和 pre-commit 修改；在本地完整复制 `.git` 与工作树，核对历史、tag 和文件，保留这些未提交资产到新仓。
4. 首次推送只推已清理的默认分支/新分支，不推旧 tag；确认所有旧发布 workflow 已删除或禁用、新远端无运行任务后，再按需同步历史 tag 作为只读历史。
5. 确认新仓副本与新远端安全后，再按已确认方式还原旧仓 `README.md`、`tools/hooks/pre-commit`，删除旧仓新增的 `experience/` 和方案文档；旧仓不 commit、不 push、不 tag。

### G1：断开 upstream

- 新仓删除 `origin`、`github` 等旧 URL，只添加新仓 origin。
- 新增 `FORK.json`：源仓地址、源 commit、复制日期、product=`xiaotu2`、legacy max build、目标平台；不记录密钥。
- 禁止从新仓向旧仓 push；不建立 1.x/2.x 同步工作流。

### G2：发布工作流、密钥和目标环境隔离

**首次打任何 2.0 tag 前必须完成：**

1. 禁用从旧仓复制的 `xiaotu-v*` 自动发布、shell-feed 回滚和其他上传工作流；只保留明确面向 `xiaotu2` 的新流水线。
2. 清除旧 Release 仓库、旧 Gitee/GitHub token 目标、旧 OSS 路径和旧 tag 触发。
3. 2.x feed 使用 `xiaotu2/` 前缀，推荐独立 bucket 或独立 prefix + 独立 RAM；新凭据不能写 `xiaotu/`。
4. 更新清单使用 **2.x 全新 Ed25519 密钥与 key id**，旧私钥不复制到新 CI；客户端只内置 2.x 公钥。
5. OS 代码签名证书可按发布主体复用，但 GitHub/Gitee/OSS/CDN 权限必须逐项核对，不能与旧发布目标混用。新 CI 使用独立 runner group/标签或明确的环境隔离；旧自托管机器上的全局 `XIAOTU_*`、OSS、relayup 和签名环境变量不能被新作业意外继承，作业需打印实际生效的 target 与 credential identity（不打印秘密值）。
6. 发布 guard 硬校验：`product=xiaotu2`、expected repository、tag 前缀、feed host/path、公钥 key id、平台、安装形态、version/build。
7. 首次只允许 dry-run 到测试 prefix；打印仓库、tag、产物、OSS key、feed URL、key id 和 build，并只读回读旧 1.x stable，确认内容/ETag 未变化。

未完成 G2，不打 tag、不执行非 dry-run 发布、不上传安装包或清单。

### G3：版本、tag、build 与 release_seq

- `VERSION.txt=2.0.0`。
- `BUILD.txt` 不从 1 重置。已核对旧仓 GitHub/Gitee 最大 tag build 和线上 stable 最大 build 均为 42；当前建议从 **43** 开始。首次发布前重新计算：旧仓全部正式 tag、旧线各平台 stable/beta 线上 build 的最大值 + 1。
- 新 tag 建议 `xiaotu2-v2.0.0+<build>`；旧 `xiaotu-v1.*` 仅为历史，不触发新流水线。
- 2.x `release_seq` 直接使用持续递增的 build；同一渠道/平台/安装形态的清单不得回退 seq，同一 seq 不得对应不同 version/artifact 证据。
- **每次对外发布必须递增 `VERSION.txt` 的 SemVer**（至少 patch）。Fenestra `Version` 只有 `major.minor.patch`，`check_now` 仅在 `info.version < current_version` 时拒绝降级，并不负责判断“是否有新版”，也不比较 build；`2.0.0 + build 43 → 2.0.0 + build 44` 不能被当成可靠的新版本发现机制。
- `update_controller` 在 `check_now` 成功后自行比较 `info.version` 与当前 SemVer：更高才提示/下载，相同则显示“已是最新”，更低按降级错误处理。若同一 SemVer 需要重发不同 artifact，必须先撤回/提升版本，不能靠同版本递增 build 触发更新。
- 修改复制来的 `release_tag.py`、`check_version_bump.py`、`gen_build.py`：区分 legacy tags 与 2.x tags，删除读取旧 `xiaotu` feed 的默认行为。
- 现有版本检查在本地 SemVer 更高时会提前返回、跳过 build 检查；必须改为**版本与 build/seq 单调性都校验**，并加入 `2.0.0 + build 回退` 的失败测试。

### G4：应用身份与数据隔离

虽然 2.x 不兼容 1.x 数据，仍必须避免误写和覆盖安装：

| 项目 | 1.x 保持 | 2.x 使用 |
|---|---|---|
| product / feed | `xiaotu` | `xiaotu2` |
| macOS bundle | `com.simem.xiaotu` | `com.simem.xiaotu2` |
| 数据目录 | `com.simem.xiaotu` | `com.simem.xiaotu2` |
| Windows mutex / 窗口类 / AUMID | 旧值 | `xiaotu2` 独立值 |
| Mac Keychain service | `com.simem.xiaotu.local-remember` | `com.simem.xiaotu2.local-remember` |
| NSIS AppId / UpgradeCode | 旧 GUID | 新生成并固定的 GUID |
| 安装目录/卸载项/更新缓存 | 旧路径 | 独立路径，不覆盖 1.x |
| WebView 用户数据目录 | 旧壳默认/自有目录 | 显式设为 2.x 数据目录下 `webview/`，隔离 Cookie、localStorage、缓存和会话；不能只靠 bundle id 推断 |
| 配置、备份、下载、诊断和崩溃目录 | 旧值 | 默认均位于 2.x 可写数据目录；导出由用户显式选择目标 |

C++ namespace `xiaotu`、表名和内部 HTTP header 可保留，不做无收益全局改名。

## 四、数据库：2.x 全新初始基线

由于没有 2.x 用户且不兼容 1.x 数据：

1. 从当前 v40 全新迁移后的最终结构生成 2.x `v1` 初始 schema，包含必要系统种子数据，不包含任何客户业务数据。基线按表域拆成 `core/migrations/v1_schema/` 下有固定顺序的 SQL 片段，每个文件 ≤500 行；这些片段共同组成唯一的 v1 基线，不是 v1、v2、v3 历史迁移，也不能为了凑行数把同一表定义随意切碎。
2. 删除 `v001–v040` 历史迁移链、1.x 导入/升级/校验和兼容代码及历史迁移测试。
3. `PRAGMA user_version=1`；2.x 后续新变更从 `v2` 开始顺序递增，不再使用此前讨论的 `v1000+`，因为 2.x 不再读取或接受 1.x 迁移链。
4. **仅靠 `user_version=1` 无法区分 2.x v1 与 1.x v1**。必须在初始 schema 的受保护元数据表中写入 `product=xiaotu2`、`schema_line=2`、`baseline=v40` 和创建时间；启动先校验 product/schema_line，再校验版本。发现是 1.x 库、缺少产品指纹、未知 line 或更高版本时明确拒绝，不尝试修复、不回退、不打开 1.x `app.db`。
5. 新安装只创建空账套；没有“从 1.x 导入”向导，也不自动扫描旧数据目录。
6. 备份/恢复只服务 2.x：现有恢复逻辑会把低版本备份迁移到当前 schema，2.x 必须先读取备份并校验 `product=xiaotu2/schema_line=2`，再决定是否允许 2.x 内部升级；1.x 备份即使 `schema_version<=目标值` 也必须拒绝。备份 manifest/状态文件同步写入 product 与 SemVer，恢复前验证 SQLite integrity、指纹和版本，不能只比较数字。

实施时必须验证“v40 最终结构 → 2.x v1 baseline”包含全部表、索引、触发器、视图和必要种子，不能简单把 40 个 SQL 文件名合并，也不能生成一个超过 500 行的巨型 `v1_schema.sql`。基线加载器在一个事务内按序执行全部 v1 片段，再写入并校验产品指纹与 `user_version=1`；用全新建库、对象级 diff、核心 smoke、API smoke 和备份恢复测试证明等价。

## 五、一次性重写实现方案

### 5.1 前端

新建 `frontend/`，Vue 3 + TypeScript strict + Vite + Vue Router + Pinia（仅客户端状态）+ Vitest + ESLint。

- `app/`：启动、路由、权限、错误边界、edition 能力。
- `api/`：HTTP、CSRF、API version、401、超时、幂等 request_id、在途写、下载。
- `components/`：表格、查询、分页、表单、金额/数量、状态、反馈、打印。
- `features/`：按采购、销售、库存、财务、报表、主数据、系统、打印、更新、About 分域。
- `native/`：Fenestra IPC 唯一入口；仅桌面模式加载，网络浏览器通过能力检测使用 HTTP 能力，不注入或伪造 native fallback。
- `styles/`：设计 token、基础样式和组件样式，按域拆分。

必须保留旧前端的关键行为：

- 写请求重试复用原 `request_id`；
- 乐观锁 version 冲突、重复提交、超时和在途写计数；
- 服务端权限/edition/额度仍是最终边界；
- 金额、数量、税率和成本使用服务端定点/字符串约定，不用 JS Number 重新实现舍入；
- 报表全量合计、分页、流式导出、打印和纸张设置；
- 草稿自动保存、退出/更新前 flush、未保存关闭确认；
- 打印模板与自定义 HTML/CSS 的 XSS 风险单独处理，不使用未经消毒的 `v-html`。

`tools/codegen` 的 schema 继续作为单一事实源，新增 Vue/TS API、路由、列表和表单生成目标；删除旧 `page.js.j2`，不保留两套生成结果。

### 5.2 Fenestra 壳

新建 `desktop/`，根 CMake 只构建 Fenestra 产品入口，不设 legacy shell 开关。

职责拆分为：

- `main.cpp` / `app_bootstrap.*`：只做装配；
- `server_process.*`：启动 2.x server、endpoint 握手、健康检查、停止和崩溃诊断；
- `product_identity.*`：版本、build、路径、bundle、mutex、feed、公钥；
- `window_lifecycle.*`：单实例、关闭拦截、草稿/在途写、退出清理；
- `native_commands.*`：文件/目录、外部链接、诊断、打印/PDF；
- `about_controller.*`：Fenestra `AboutOptions` / `about.open`；
- `update_controller.*`：check/download/apply/relaunch 状态机与 IPC 事件。

普通 HTTP 主页面需显式引入与锁定 Fenestra 版本匹配的 IPC 引导脚本；不能把 `@fenestra-js/client` 当成引导脚本。About 直接使用框架页面，并展示 2.0.0、build、schema、数据/日志目录、更新与诊断动作。

生产由 server 同源托管 `frontend/dist`；开发由 Vite 代理 `/api` 到回环 server，不放宽生产 CORS/Host/CSRF。

增加主文档导航白名单：只允许当前回环 server、已配置的 Vite 开发 origin 和框架内置 `__fenestra` 资源；外部 HTTP/HTTPS 交系统浏览器，其他协议拒绝。Fenestra 当前 Mac 主要拦截 link-activated、Windows 拦截 NewWindowRequested，不能覆盖所有脚本触发的 `location.href`，需在 F1 实测并补应用层导航策略。IPC capability 按最小权限注册；打印预览/自定义模板使用隔离 iframe 或无脚本渲染上下文，禁止远程脚本、远程资源和未消毒 HTML，避免模板拿到主页面 IPC 或会话。

### 5.3 更新层：直接使用 Fenestra

删除旧更新协议适配，不实现 schema v2 profile。使用：

- Fenestra `parse_envelope` + Ed25519 keyring；
- 内置 schema v1 `ManifestProfile`；
- `UpdateConfig.manifest_url/public_key/current_version/state_file/channel`；
- `check_now` / `download_async` 的 SHA-256、大小、取消、重试、防重放和防降级；
- `make_app_bundle_strategy`、`make_nsis_strategy`、`make_green_tree_strategy`；
- `pre_apply` 保存草稿、等待/取消在途写、停止接单和必要备份；
- 安装成功并释放 2.x 单实例后 `relaunch`，保留启动参数。

更新状态统一为：`idle/checking/up-to-date/available/downloading/verifying/ready/installing/error`。About 与设置页订阅同一状态，不各自实现检查逻辑。

### 5.4 已确认：网络部署与 Windows 30 天免登

**网络部署不是待删分支。** 2.0 保留现有实际 CLI：`--server`、`--listen <地址>`、`--port <端口>`；默认值与参数校验以当前 `cli_main.cpp` 为准（网络模式默认 `0.0.0.0:8080`），并保留 `--data`、`--config` 等组合能力。`deployment.network` 仍是 full/hidden 能力：全功能版可启动网络模式、最多 30 个账号并启用 RBAC 与数据权限；社区版直接以 `FEATURE_UNAVAILABLE` 拒绝启动，不能悄悄退回单机或仅靠隐藏菜单限制。

- 同一 server 同时提供 `/api/*` 和新的 Vue `dist`；网络浏览器支持登录、刷新、现有 hash 深链、业务 API、下载和 HTTP 打印流程，不承诺保留旧页面 DOM、脚本或浏览器兼容代码。
- 远程浏览器没有 Fenestra IPC：文件/目录对话框、系统凭据、About 原生窗口、窗口控制、桌面更新等入口必须按运行能力隐藏或给出明确的“仅桌面端可用”状态，不得报错、假装成功或退回旧桥。
- 网络模式继续执行 Session/CSRF、Host/Origin、登录失败锁定、RBAC、数据权限、edition 和额度校验；合法局域网主机名/IP 不得被 Host 白名单误伤。部署文档必须说明可信网络、防火墙、绑定地址和反向代理/TLS 责任，不把 `0.0.0.0` 暴露等同于公网安全方案。
- 删除旧 `/api/update*` 后，网络部署不保留旧业务自动更新协议；Fenestra 更新只服务桌面安装包。网络服务由运维人员更新并重启，不新增另一套远程更新器。

**Windows 30 天免登完整保留，不是只保留设置页。** 该能力只用于单机模式且已设置本机口令；网络模式继续使用普通浏览器登录与服务端会话，不读取本机系统凭据，也不把长期 token 写入持久 Cookie、localStorage 或浏览器 IndexedDB。

- 服务端保留 `local_remember_token` 表及“只存随机 token 哈希、30 天有效期、单枚有效凭据、到期/时钟回拨/失效拒绝”的语义；2.x v1 schema 包含该表，但不迁移 1.x token，升级到 2.x 后需重新登录一次。
- 桌面端优先通过 Fenestra `Runtime`/`Platform` 的 `secret_write/secret_read/secret_delete` 使用 Windows 凭据管理器和 macOS Keychain；使用独立 service `com.simem.xiaotu2.local-remember`，不得复用 1.x 条目。若 F1 证明当前实现不满足打包或权限要求，在原生适配器中改用 Windows Credential Manager/DPAPI；禁止明文配置、脚本文件或 localStorage 保存长期凭据，禁止保存原始口令。
- 只暴露范围明确的 `credentials.remember.get/set/clear` IPC，不注册通用 secret 读写接口，不记录 token、口令或凭据内容。写入失败必须明确提示“设置已保存但免登未生效”，不能显示已开启自动登录。
- 启动链路必须完整迁移：读取 health/本机门禁状态 → 必要时从系统凭据读取 token → `POST /api/local/remember` 换 Session → 获取 `/api/me` 并进入主界面。一次性启动 URL token 不用于免登；网络错误不得误删有效凭据，只有 401/`REMEMBER_TOKEN_INVALID` 等明确失效才清除本地条目并回到口令页。
- 登录页/设置页的“30 天内免输 / 每次启动都要输入”、保存、清除本机记忆和状态提示均保留。关闭免登或清除记忆必须同时撤销服务端 token 并删除系统凭据；普通 logout 只销毁当前 Session，不暗中改变 1.x 对长期凭据的保留语义。账号失效、token 过期、时钟回拨和服务端撤销必须拒绝自动登录。改密/重置等其他事件是否扩大撤销范围，沿用现有服务端策略并补回归测试，不在 UI 重写中暗中修改业务口径。

### 5.5 首版功能清点：页面之外的能力

“对齐全部功能”不能只对照 25 个菜单。以下无独立页面的能力必须进入功能清单和验收：

- 首次启动、内置 admin 空口令/强制改密、首次本机口令设置与跳过；登录失败锁定、空闲会话、绝对会话上限和 CSRF。
- 本机 30 天免登：按第 5.4 节完整迁移设置、启动自动登录、系统凭据、服务端 token 哈希、撤销与失效处理，macOS 和 Windows 均验收。
- `--server`、`--listen`、`--port` 网络入口，以及 `--data`、`--config`、`--backup`、`--backup-daily`、`--restore`、`--set-password`、`--partner-preview`、`--version` 等维护入口。网络服务和无窗口运维能力均须保留，尤其是忘记口令和恢复备份；只移除旧静态页面与旧更新路由，不删除网络启动、绑定和生命周期分支。
- 每日自动备份、retention、备份状态/失败提示、恢复前安全备份、恢复后退出、数据库写锁与磁盘可写探测。
- 伙伴重复预览/合并日志、成本重算、期初阻断、负库存开关、信用额度模式和成本含税口径等设置。
- 单据草稿定时保存、在线/离线横幅、窗口 dirty 标记、关闭/系统关机拦截、在途写 drain、二次启动聚焦和必要的文件打开事件。
- 诊断信息、日志路径、server 版本/API 能力、edition 限额、编译器/运行时信息；诊断中移除旧 relayup 字段，替换为 Fenestra updater 状态。
- 打印目标/列、内置模板、自定义模板、纸张/方向/边距/缩放、连续纸、页眉页脚、公司信息、多页表格和 PDF 导出。
- 商品/往来单位导入导出、条码、XLSX/CSV 编码、公式/超长文本防护和大报表流式下载。
- 键盘操作、焦点陷阱、Esc 关闭、表格快捷操作、中文输入法、金额/数量输入、日期与本地时区。

**edition 决策已确定**：按 `docs/EDITIONS.md` 保留社区版/全功能版及现有 `editions.json` 单一事实源。社区版仅单机、1 个账号、不启用 RBAC，`--server` 启动和直接调用网络能力均被拒绝；全功能版保留网络部署、最多 30 个账号、RBAC 与数据权限。部署形态和版本能力仍是两个维度，不新增第三套“网络版”分支或独立数据库。

### 5.6 平台与安装形态

首版只交付：

| 平台 | 手动分发包 | 自动更新包/策略 |
|---|---|---|
| macOS arm64 | 签名、公证的 DMG | 顶层仅含 `.app` 的 ZIP + `make_app_bundle_strategy` |
| Windows x64 | NSIS Setup.exe | 同一 NSIS 安装包 + `make_nsis_strategy`，校验 installed path/exe/version |
| Windows x64 绿色版 | 便携 ZIP | 解压到暂存目录后使用 `make_green_tree_strategy`，整树替换并保留 `.old` |

不交付 macOS Intel/universal、Windows x86/ARM、Linux、独立移动应用或公有云 SaaS，也不承诺保留旧浏览器 UI。第 5.4 节的全功能版 `--server` 浏览器访问属于网络部署能力，不等于另交付一个独立浏览器产品。

**绿色版需补一个薄 `PortableZipInstaller`**：Fenestra 下载的是文件，不会自动解 ZIP；该模块负责 ZIP 完整性/路径穿越检查、解压到 `.new`、校验可执行文件，再调用绿色树策略。NSIS 和 macOS 不重复实现安装器。

不同平台/形态使用不同 manifest URL 和独立状态文件，例如：

```text
xiaotu2/updates/stable/macos-arm64.json
xiaotu2/updates/stable/windows-x64-nsis.json
xiaotu2/updates/stable/windows-x64-portable.json
```

如需 beta，路径增加 `beta`。每份清单只描述一个 artifact 的 `url/sha256/size/version/release_seq/channel`，避免把 NSIS 包错误应用到绿色目录。

## 六、代码规模、上帝函数与上帝类：硬门禁

以下规则适用于 2.x 第一方手写维护的 C++/TypeScript/Vue/JavaScript、SQL、脚本和测试源文件。**任何单文件物理行数不得超过 500 行**；Vue SFC 的 `<script>`、`<template>`、`<style>` 合并计算，不以拆成多个无关文件规避。第三方代码、依赖、二进制资源、lockfile 和构建产物不属于第一方维护文件；代码生成器的模板同样受限，若生成物超过 500 行，必须修改生成器或拆分输出，不给本项目生成代码、测试 fixture 或 SQL “永久豁免”。

### 6.1 函数：禁止上帝函数

- 新增/重构函数目标 ≤60 行、圈复杂度 ≤10；**函数体超过 80 行或圈复杂度超过 15 即不合格，必须拆分**。行数从函数签名到函数结束计算，包含空行和注释，不能靠删空行或把逻辑藏进嵌套 lambda 规避。
- 一个函数只完成一个清晰用例或一个内聚步骤。不得把参数解析、鉴权、输入校验、SQL/事务、库存/成本计算、审计、文件 IO、HTTP 响应和错误清理串成一个超长过程；即使不足 80 行，只要同时承担多个变化原因，也按上帝函数处理。
- 按“用例入口 → 校验 → 事务命令 → 查询/DTO → 响应/展示”提取有业务含义的辅助函数；辅助函数不得只是把同一段代码机械搬到另一个文件后逐层转发。
- 嵌套 lambda、局部类和超长条件分支同样计入职责与复杂度；`switch`/条件树按业务策略、映射表或多态处理器拆分，不以单一巨型分支覆盖所有单据类型。

### 6.2 类、组件与模块：禁止上帝类

- 类/结构体、Vue 组件、Pinia store 和后端模块必须有单一、明确的职责。禁止一个对象同时管理启动装配、HTTP 路由、数据库访问、事务、业务规则、文件系统、打印、更新状态和页面导航。
- 量化预警线：生产类/结构体/组件目标 ≤200 行、≤10 个公开方法、≤8 个构造或 setter 协作依赖；达到 300 行、15 个公开方法或 12 个协作依赖即视为上帝类信号，必须拆分，不能仅以“已经分文件”通过评审。**C++ 类的行数和方法数按声明及全部 TU 中的方法定义合计**，把方法拆到多个 `.cpp` 不会降低类规模；Vue 组件按其 SFC、子组件和 composable 的整体职责判断，不能用“每个文件都很短”掩盖一个组件控制整个页面。纯 DTO/行映射、无业务逻辑的生成类型不计方法数；`app_bootstrap` 等组合根可注入较多依赖，但只允许装配和生命周期连接，不得编写业务分支或直接执行 SQL。
- Repository/Service/Controller/Store 按领域和用例拆分：路由注册不写业务 SQL，repository 不处理 HTTP，Vue 页面不直接拼 API 请求和重复实现金额规则，Pinia store 不成为跨业务域的全局垃圾桶。
- 通用组件只负责展示与交互；单据编辑器拆成列表、行表格、明细表单、校验和草稿 composable；报表按查询、筛选、表格、导出分模块；更新控制器拆成状态机、版本策略、下载/安装适配和 IPC DTO。
- 禁止通过无限增加 `Manager`、`Helper`、`Util`、`Common` 方法形成事实上的上帝模块。共享代码必须有稳定边界和明确调用方，依赖方向为 `app → features → domain/application → infrastructure`，不得形成循环或跨层反向依赖。

### 6.3 度量、基线与验收

- F1 提供统一的 `tools/quality/code_metrics.py`（或等价 AST 检查）及 CI 命令，输出文件行数、函数行数/复杂度、类/组件规模和依赖清单。ESLint 启用 `max-lines`、`max-lines-per-function`、`max-statements`、`complexity`、`max-depth`、`max-params`、`max-classes-per-file`；C++ 接入 clang-tidy `readability-function-size`、`readability-function-cognitive-complexity`，并由项目脚本补齐类/模块规模门禁。
- 新文件、新函数、新类从第一个 PR 起执行硬门禁。复制来的存量超长文件只允许在 `file_baseline.json` 中临时登记，记录责任工作包、目标文件和清理批次；基线只能缩小、不能增长，修改到某模块时同步拆分其上帝函数/类，F7 前全部清零。**不存在永久存量豁免。**
- PR 必须附变更前后度量结果；CI 阻止新增 >500 行文件、超阈值函数/类和新增依赖环。代码评审同时检查职责、重复代码和调用链，不能只看数字达标；通过无意义转发、空壳类或复制代码降行数同样不予合入。
- 核心拆分先做纯移动，保持 SQL、错误码、审计和事务顺序不变；每个拆分后的模块都要有原业务测试或新增针对性测试。

## 七、实施工作包（只有一套产品入口）

1. **F0 隔离**：新仓、断 upstream、工作流/feed/key/身份/build 门禁。
2. **F1 功能基线与技术 spike**：冻结页面、隐藏功能、CLI、edition、API 和原生能力清单；在全量页面前完成一个“登录→商品→采购单→审核→打印”的纵向验证。
3. **F2 删除旧入口**：从构建中移除旧 `web/`、`shell/`、relayup/Sparkle 和旧更新 target；保留 Git 历史供查阅，不设开关。
4. **F3 新数据基线**：生成带 `product/schema_line` 指纹的 2.x v1 schema，精简迁移加载器，更新核心/API 测试初始化。
5. **F4 平台闭环**：Fenestra 启动 server、Vue 空壳、会话/CSRF/API client、About、单实例、WebView 数据目录和退出清理；先验证文件对话框、打印、Keychain/凭据与关闭拦截。
6. **F5 全量前端**：按业务域一次覆盖全部 25 个入口、8 个主数据页及第 5.5 节隐藏能力；桌面与网络浏览器共用业务页面，并通过能力适配层区分 native/HTTP 能力。可分 PR 提交，但不合入旧页面回退。
7. **F6 更新与打包**：三种 artifact、三类 manifest、NSIS/绿色/macOS 策略、签名公证、运行时依赖、安装失败诊断、手动恢复和 relaunch；先在测试通道验证，不依赖页面全部完成才发现安装问题。首版不做自动回滚；若以后新增，需单独增加启动健康探针与恢复状态机。
8. **F7 清理与验收**：删除未使用 legacy 代码/依赖/脚本，拆分超长核心与测试文件，完成双平台全量回归和 2.x beta/stable 发布。

每个工作包的详细文件动作见附录。

### 7.1 F1 必做的技术验证

1. **HTTP 同源 + IPC**：桌面 server 托管 Vue 产物、一次性 token、Cookie/CSRF、IPC 引导脚本、刷新和深链启动参数均正常。
2. **网络部署**：全功能版以 `--server --listen <局域网地址> --port <端口>` 启动，另一台机器的受支持浏览器完成登录、刷新、深链、采购单查询/提交、下载和打印；社区版相同命令被 `deployment.network` 拒绝。验证 Host/Origin、Session/CSRF、RBAC、账号额度和网络模式无 IPC 时的能力降级。
3. **关闭与在途写**：dirty 窗口、草稿保存、在途请求 drain、二次启动聚焦、更新前退出与 relaunch 能按顺序工作；macOS Cmd+Q 和 Windows 关机/关闭分别验证。网络服务的停止、活动请求 drain 与每日备份调度单独验证，不能套用桌面窗口退出逻辑。
4. **打印与凭据**：同一采购单在两平台完成预览、纸张/边距/多页表格、PDF 保存；Mac Keychain 与 Windows 凭据管理器/DPAPI 完成写入、读取、删除和失败提示，重启后分别用有效/过期/撤销 token 验证自动登录。
5. **更新三形态**：用测试版本完成 SemVer 新老判断、v1 验签、下载、NSIS 静默安装、绿色 ZIP 安全解压替换、macOS app 替换和安装失败恢复。任何一项不通过，先调整宿主/打包方案，不进入全量页面复制。
6. **规模门禁**：用存量超长文件和一个新垂直切片试跑文件行数、函数规模/复杂度、类/组件依赖检查，确认 C++、Vue/TS 和 Python 均能在 CI 中准确归因，基线只减不增。

## 八、验证与发布验收

### 隔离

- 新仓无旧 upstream；新 tag 不触发旧 workflow。
- 2.x 只访问 `xiaotu2` feed，只信任 2.x key；错误签名、跨 channel、低 SemVer、replay、低 seq 必须拒绝。
- **Fenestra v1 清单本身没有 product/major 字段**，不能宣称框架会自动拒绝“签名有效但 product/major 错误”的清单。product 隔离依靠独立 feed/key/状态文件与发布 guard；若要在客户端强制 product/major，必须先验证 envelope 旁挂 metadata 是否被签名覆盖，再由 `update_controller` 显式校验，否则不得把“错误 product 自动拒绝”写成验收项。
- 旧 1.x stable 内容未变化；两版可同时安装/运行，单实例、Keychain、数据和卸载互不影响。

### 数据

- 2.x v1 空库包含全部最终表/索引/种子；核心 smoke、API smoke、备份恢复通过。
- 2.x 不读取、不升级 1.x `app.db`；陌生/高版本库明确拒绝。
- 备份恢复、损坏库、空间不足、恢复中断有明确错误，不破坏现有 2.x 数据。

### 业务

- 全部页面逐项对照 1.x：权限、edition、空态、错误、分页、筛选、导出、打印。
- 单据新建/草稿/编辑/审核/反审核/删除、幂等重试、乐观锁、并发取号、负库存、成本与退货。
- 库存余额=流水、单据/往来/资金一致；报表合计与导出等价。
- 审计、request id、错误码和更新维护闸门不丢失。

### 网络部署与免登

- 全功能版 `--server` 的默认/显式 `--listen`、`--port`、非法参数、端口占用和停止行为通过；桌面单机仍只监听回环地址。社区版网络启动返回明确错误，直接调用被隐藏的网络/RBAC 能力也被服务端拒绝。
- 至少使用一台远程受支持浏览器验证登录、多用户、RBAC/数据权限、刷新、hash 深链、API、下载、打印和会话过期；Host/Origin、CSRF、登录锁定和 30 账号上限有正反向用例。
- 网络浏览器不出现无效的文件对话框、系统免登、About 原生窗口或桌面更新入口；直接调用不存在的 Fenestra IPC 不得导致页面崩溃。
- macOS Keychain 与 Windows 凭据存储均验证：勾选后重启自动登录；关闭免登、清除记忆、服务端撤销、token 过期、时钟回拨和损坏凭据均回到口令页；网络短暂中断不删除有效凭据，诊断与日志不含原始 token/口令。
- 网络浏览器不写入长期免登 token；普通 logout 只结束当前 Session，原有“长期凭据是否保留”的行为有测试锁定。

### 桌面与更新

- macOS arm64 与 Windows x64 干净环境；中文/空格路径、端口占用、server 崩溃、退出无残留。
- About 的 SemVer/build/release_seq/schema/路径正确，扩展字段、链接和动作可用；诊断包不含 token、密钥和隐私。
- `2.0.0→2.0.1` 能提示新版；同 SemVer 不同 build 不被误判为新版；低 SemVer、重复 seq、错误 channel/key 拒绝。
- macOS ZIP 更新、NSIS 静默安装及版本回读、绿色 ZIP 解压/整树替换均实测；NSIS 不更新绿色目录，反之亦然。
- 断网、取消、哈希错误、签名错误、磁盘不足、安装器失败、版本回读失败和重启均有证据；绿色版验证 `.old` 备份存在且可手动恢复。
- **首版不承诺自动回滚，也不把 `.old` 等同于自动回滚**：框架不提供统一的“新版启动/数据库健康检查失败后自动恢复”。首版做到安装失败不删除用户数据、错误可诊断、可重新下载/安装，并提供 `.old` 手动恢复说明；自动回滚不进入 2.0 验收，后续如新增必须另做启动探针与恢复状态机。
- 更新前草稿/在途写处理完成；重启后单实例、版本和数据库健康检查正常。

### 性能与规模

- 启动到可交互、列表分页、大包导出、并发压测与 1.x 基线比较。
- 所有第一方维护文件 ≤500 行，无永久豁免；存量基线只减不增并在 F7 清零。
- 无超过第 6.1 节阈值的上帝函数，无第 6.2 节定义的上帝类/上帝组件；函数规模、认知/圈复杂度、公开方法、协作依赖和依赖环报告可查，评审无机械转发或复制降行数。

## 九、风险与建议

1. **一次性全量前端的集成面大**：按业务域分 PR、共享 API/组件先行，但所有 PR 都直接进入唯一新前端，不做旧入口开关。
2. **删除历史迁移可能漏种子/索引**：从 v40 最终实际数据库导出结构并做对象级 diff 和全量 smoke。
3. **绿色版更新不是框架全自动，`.old` 也不是自动回滚承诺**：必须实现 ZIP 安全解压、安装形态匹配和失败恢复说明；自动健康检查/回滚需另建状态机。
4. **manifest 单 artifact 模型**：按平台/形态拆分 URL，不把多平台字段硬塞进 Fenestra v1；v1 无 product/major 字段，隔离依赖 feed/key，客户端额外校验必须有签名 metadata 依据。
5. **SemVer 与 build 职责不同**：每次发布递增 SemVer，build 只作单调 release_seq；不能用 `2.0.0+43/44` 充当应用版本更新。
6. **Fenestra 能力不是零适配**：框架有 dirty/quit guard、单实例、secret store、WebView2 user data 配置和 PDF 命令，但打印纸张/边距、Windows 免登凭据、更新前停服与三形态安装编排仍需本项目实现和实测。
7. **Windows 干净环境依赖**：安装包需检测/引导 WebView2 Evergreen Runtime，并明确 MSVC/OpenSSL 等动态依赖的静态链接或随包分发；绿色版同样要有运行时检查与错误提示，不能只在开发机验证。
8. **数据库指纹不可省略**：`user_version=1` 不能区分 1.x 与 2.x，必须校验 `product/schema_line`。
9. **build 与 release_seq 回退**：发布工具同时检查 SemVer、build、seq，禁止复制旧线上状态作为 2.x 初值。
10. **500 行目标可能诱发机械拆分**：同时检查上帝函数/类、公开方法与协作依赖、依赖方向和重复代码；数字达标不等于设计合格。
11. **业务文档可能过期**：每个模块以当前 core/server、路由测试和黄金账套为准，不按旧缺口清单直接改业务口径。
12. **网络模式扩大攻击面**：保留 `--server` 后必须验证 Host/Origin、CSRF、RBAC、数据权限和绑定地址；部署说明不得把局域网监听描述成公网安全访问。
13. **系统凭据行为具有平台差异**：Fenestra secret store 的 Windows 实现、服务账户上下文、凭据损坏和删除失败需真机验证；不能用静态接口存在替代自动登录验收。

## 十、实施参数与发布前外部信息

**以下产品与技术范围均已确定，不再作为待确认项：**独立新仓、`xiaotu2` / `com.simem.xiaotu2`、build 延续、无 1.x 数据/协议兼容、无新旧双开关、仅 macOS arm64 与 Windows x64 NSIS/绿色版、Fenestra 原生更新；保留 C++ `core/server` 并对齐 1.x 全部功能；数据库从 v40 最终结构重建为 2.x v1；保留 `--server` 网络部署及现有 edition/RBAC 边界；完整保留 Windows/macOS 30 天免登；执行 500 行和禁止上帝函数/上帝类硬门禁；首版不做自动回滚。

实施参数按以下默认建议固化，实际执行时只核对环境值，不重新讨论产品范围：

1. 新仓本地路径默认 `/Users/lin/Projects/xiaotu-inventory-2`；若该路径已占用，再指定其他路径。
2. 可先只建本地仓并完成 F0–F1；首次推送前提供/确认新 GitHub/Gitee 远端，并先禁用旧 tag 自动流水线。
3. 更新 OSS 优先使用独立 bucket；若复用旧 bucket，必须使用独立 `xiaotu2/` prefix 和只有该路径写权限的独立 RAM/凭据，禁止写入旧 `xiaotu/` 目标。
4. Fenestra 以 `f9463c415762f76e589b0eef2c84a8740f42d3bb` 为参考，F1 锁定到新仓依赖清单；真机验证不通过时按第 7.1 节调整适配，不静默删减网络、免登或质量门禁。

本次文档更新不代表已经复制仓库、修改 remote 或还原旧仓；实际分叉和旧仓清理仍按 G0 的顺序与安全条件执行。
