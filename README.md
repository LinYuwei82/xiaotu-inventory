# 小兔进销存（1.0.42）

> 主仓库在 Gitee：`git@gitee.com:lin-yuwei168/xiaotu-inventory.git`。GitHub 的 `LinYuwei82/xiaotu-inventory` 是同源镜像：Linux 门禁在 Gitee Go；Windows 的 MSVC 构建、**未签名安装包**与 tag 发布由镜像仓库的 `.github/workflows/windows-build.yml` / `release-windows.yml` 承担；macOS 的编译与测试也在镜像里跑，但 dmg 打包、签名与公证仍在本地执行。
>
> 开发、提交与发版都以 Gitee 为准；镜像不接收 PR。
>
> 发布与署名：个人开发者 `si_mem`（已定，见 [docs/待决策清单.md](docs/待决策清单.md) 第 14 条）；版权 `Copyright © 2026 小兔在线`。

macOS 优先的进销存软件：**一套 C++20 代码，两种运行形态**。

- 不带参数启动 = **单机版**：内嵌服务只监听 `127.0.0.1` 的随机端口，生成一次性 token，用系统 WKWebView 打开本地页面。
- `--server` 启动 = **网络版**：监听 `0.0.0.0`，用浏览器访问；使用用户名与口令登录（首次需先给内置管理员设置口令）。

当前仓库版本 1.0.43（构建号 40；版本读仓库根 `VERSION.txt`、构建号读 `BUILD.txt`，发布号用 annotated tag `xiaotu-v<ver>+<build>`）。1.0.43 为待发布的 Windows-only 版本（随包 relayup 升到 v0.4.0）；线上 Windows 段仍是 1.0.42/39 分档灰度中，macOS 段为 1.0.41/38（版本以发布清单为准）。按 [docs/进销存技术方案.md](docs/进销存技术方案.md) 的里程碑口径：M1–M3 与 M5 已完成；M4 除针式套打真机验证外已完成（纸型、边距、缩放与打印列勾选已落地，真机验收仍为阻塞项）；M6 的 macOS `.dmg` 打包脚本已完成，用户手册主体已完成（适用版本 1.0.41，主体校对至 1.0.41；1.0.42 仅更新器变更，功能差异以发行说明为准），Windows 桌面版统一由 `windows-app` preset 构建（服务端 + WebView2 壳），自研更新桥与前端更新卡片均已接入（core 引擎只做检测与状态，下载/校验/安装编排归壳——Windows 走 `shell/win/update_downloader` 与 relayup/Inno 分流，macOS 安装走 Sparkle）；1.0.36 起 Windows 壳端自动更新由随包 relayup 接管，绿色版 `archive` 模式整树替换程序目录，失败自动回滚；1.0.38 起 relayup 0.3.3 修复非 ASCII 安装路径并增加壳侧看门狗，1.0.38 起恢复自动更新；1.0.39 起安装版改为 Inno 全量更新（壳与 server 一起升级，会完整安装一次并重启），壳清单同时提供 setup 与 shell-tree、不再下发 shell 单文件；1.0.41 起随包 relayup 升级到 0.3.7，修复含中文目录的树哈希误判；1.0.43 起随包 relayup 升级到 v0.4.0（可读 v3 统一信封 feed，feed 在 1.0.43 铺开后才切）；线上主清单 Windows 段为 1.0.42/39、macOS 段为 1.0.41/38，均已到 10% 灰度（逐档放量）；1.0.35 及更早（旧路径，行为不稳定）、1.0.36/1.0.37（内置 relayup 0.3.2，中文路径会失败）均建议直接手动安装一次 1.0.42，一键打包用 `tools/package/package_windows.ps1`，安装/卸载真机验收见 [docs/Windows验收清单.md](docs/Windows验收清单.md)，自动化脚本见 [tools/win/README.md](tools/win/README.md)；Windows 代码签名暂不购买证书，签名脚本与 CI 已就绪，详见 [docs/未签名分发注意事项.md](docs/未签名分发注意事项.md)。macOS `.dmg` 已用 Developer ID 签名、公证并 staple。

已打通：**商品（分类 / 条码 / 税率）/ 单位 / 仓库 / 职员 / 客户 / 供应商档案（支持 Excel 批量导入导出，客户/供应商已建立 partner 统一往来台账（档案仍在 customer/supplier，partner 首次引用时补建）并支持合并与撤销）→ 库存、应收、应付、资金账户四类期初导入 → 采购入库、销售出库、采购退货、销售退货、其他入库、其他出库、调拨、盘点、成本调整（草稿与反审核）→ 采购订单 / 销售订单确认与转出库（可记录业务员）→ 库存余额与流水 → 应收应付台账与核销（按 partner 维度归集）→ 收付款单与资金账户 → 往来对账单 → 15 个报表接口（15 类输出）的导出与打印 → 自定义打印模板**，并具备内置 `admin` 用户、三角色权限、审计日志（含来源 IP 与请求号）、单据幂等与乐观锁、登录失败锁定与强制改密、成本口径参数（含税价 / 不含税净额，可切换并标注切换日）、前端离线提示与表单草稿、打印纸型 / 边距 / 缩放与 Cmd+P、报表导出流式化（不再有 10 万行上限）与 macOS `.dmg` 打包。桌面壳提供撤销 / 重做 / 剪切 / 复制 / 粘贴 / 全选编辑菜单；单据录入时商品下拉显示编码、名称与规格，数量框旁显示单位；桌面版支持直接「导出 PDF」。成本重算保持只读核对，差异通过成本调整单落账。

> 文档分工：本 README 只保留产品定位、环境、构建、运行、目录与打包发布；代码生成器、单据引擎、横切逻辑、已知限制与 CI 等开发细节见 [docs/开发参考.md](docs/开发参考.md)，面向使用者的操作说明见 [docs/用户手册.md](docs/用户手册.md)，网络版部署见 [docs/部署与配置.md](docs/部署与配置.md)。

## 0. 数据库结构版本

当前 schema 为 **v40**（启动时自动迁移，已发布迁移不允许修改，校验 checksum）。

| 版本 | 内容 |
| --- | --- |
| v1 | 初始表：商品、仓库、单据主子表、库存流水与余额 |
| v2 | 用户与角色、角色权限表，内置 admin / operator / viewer |
| v3 | 供应商档案 |
| v4 | 计量单位 |
| v5 | 审计日志 |
| v6 | 库存调拨与盘点单据 |
| v7 | 客户档案、应收应付台账与核销，历史销售单回填 `customer_id` |
| v8 | 自定义打印模板主表与列配置子表，新增 `print.template.*` 权限 |
| v9 | 销售订单：`order_status`、`converted_qty`、`source_order_line_id` 与索引 |
| v10 | 会话表 `app_session`：令牌散列、用户、有效期与索引 |
| v11 | 数量改为 4 位定点整数（×10000），`unit.qty_decimals` 控制单位精度，重建 `doc_line` 允许盘点实盘为 0 |
| v12 | 资金账户 `fund_account`；`settlement` 增加账户、结算方式与经办人，老记录 `account_id=0` 表示未指定 |
| v13 | 成本调整单：重建 `doc_line`（明细行仓库、调整金额、调整原因，允许 `qty=0`）与 `stock_ledger`（金额非零）；`cost.adjust` 作为成本调整单审核 / 反审核的写权限，不写 `app_role_permission` 种子行，仅由 admin 的 `*` 覆盖 |
| v14 | `stock_balance` 增加两个非负触发器（`BEFORE INSERT` 与 `BEFORE UPDATE OF qty, amount_cents`）；不重建表、不改历史数据，历史负结存留给盘点单修正 |
| v15 | 盘点流水按方向拆分为 `STK_CNT_IN` / `STK_CNT_OUT`，反审核写对应 `_REVERSE`；按历史数量符号回填 |
| v16 | 其他出入库增加业务类型 `doc_header.biz_category`，历史单据统一回填 `OTHER` |
| v17 | 商品分类 `item_category`（`parent_id` + `path`）、`item.category_id` / `tax_rate_bp` / `barcode`，并预留 `item_barcode` 多码表 |
| v18 | 职员档案 `employee` 与单据业务员 `doc_header.salesperson_id` / `salesperson_name`（仅销售类单据） |
| v19 | 客户 / 供应商税号 `tax_no`，客户信用额度 `credit_limit_cents`（0 视为不限制） |
| v20 | 应收应付期初标记 `ar_ap_entry.opening`，`uk_ar_ap_doc` 放宽为只约束 `doc_id > 0` |
| v21 | `item_barcode.item_id` 的唯一索引改为普通索引，为一商品多码预留；条码全局唯一不变 |
| v22 | 新增 `app_setting` 键值表（公司名称/电话/地址）与 `setting.read` / `setting.write` 权限 |
| v23 | 负库存开关 `allow_negative_stock`（默认关），结存非负触发器改为按开关判断 |
| v24 | 会话超时参数 `session_idle_minutes` / `session_absolute_hours`（默认 30 分钟 / 12 小时） |
| v25 | 把已有 `item.barcode` 回填为主码行，一商品多码正式启用 |
| v26 | 单据行含税字段：`tax_rate_bp` / `price_includes_tax` / `net_cents` / `tax_cents`，历史行按 0 税回填 |
| v27 | 打印模板纸型与缩放：`paper_kind`（`SHEET` / `CONTINUOUS`）与 `scale_mode`（`FIT_WIDTH` / `ORIGINAL`），历史模板默认单页纸、按纸宽自适应 |
| v28 | 客户/供应商合表第一步：建 `partner`（客户/供应商双角色位、税号、信用额度、`credit_days` 占位、`merged_into`）与 `partner_legacy_map`；客户/供应商 1:1 搬入，旧表与 `C:` / `S:` / `T:` 键保持不动，不做合并 |
| v29 | `partner.origin` 来源标记（`AUTO_ARCHIVE` = 档案首次引用时业务补建，`MANUAL` = 历史迁移、手工或合并），默认 `MANUAL` 补齐老数据 |
| v30 | 客户/供应商合并：`partner_merge_log` 记录保留档案、前后快照、映射快照、源档案历史键与台账/核销水位；合并只写 `partner.merged_into` 与角色位，历史键不动 |
| v31 | 单据幂等与乐观锁：`doc_header.request_id`（非空唯一，部分索引）与 `version`（历史行 0）；重复提交返回首次单据，更新类操作按版本校验（冲突返回 `VERSION_CONFLICT`） |
| v32 | 登录安全：`app_user.must_change_password`（管理员重置口令后强制改密）、`failed_count` 与 `locked_until`（连续 5 次错口令锁定 15 分钟） |
| v33 | 库存成本口径：`cost_basis`（`INCLUSIVE` 含税价 / `NET` 不含税净额，默认含税）与 `cost_basis_changed_at`（最近切换时间），只影响新审核单据 |
| v34 | 审计来源：`audit_log.client_ip` 与 `request_id`，记录 HTTP 来源地址与客户端请求号；历史行为空串 |
| v35 | 批次/保质期预留：`doc_line` 与 `stock_ledger` 各加 `batch_no`、`expiry_date`（默认空串），当前不写入、不显示、不参与计算 |
| v36 | 历史销售单据 `doc_header.partner_id` 回填：只填 `partner_id = 0` 且 `customer_id > 0`、能按 `partner` 档案（含合并链）精确映射的行；有值不动，无档案与 `T:` 文本单位保持 0，不按名称硬匹配；不改结构，可单独回退 |
| v37 | 单据列表统一筛选与合计的索引：重建 `idx_doc_header_type_date` 为 `(doc_type, doc_date DESC, id DESC)`，新增 `idx_doc_header_type_status`（`doc_type, status`）；只改索引，不动表结构与数据 |
| v38 | 单据表头备注 `doc_header.remark`（`TEXT NOT NULL DEFAULT ''`，最多 200 个字符）；历史单据一律空串，不回填 |
| v39 | 单机版「本机免输」长期凭据 `local_remember_token`：只存 token 哈希、`issued_at`、`expires_at` 与 `last_used_at`；与 `app_session` 独立，改口令不自动清除 |
| v40 | 放宽 `stock_ledger` 金额约束：v13 的 `CHECK(amount_cents <> 0)` 误伤零金额合法流水（赠品/零成本出库/盘盈单价 0），改为只拒绝数量与金额同时为 0 的行；成本调整 qty=0 金额非 0 不受影响 |

## 1. 环境要求

| 依赖 | 版本 | 说明 |
| --- | --- | --- |
| macOS | 13+ | WKWebView 与 ATS 本地网络例外 |
| Xcode Command Line Tools | 最新 | AppleClang，支持 C++20 |
| CMake | 3.25+ | 使用 Presets |
| Ninja | 任意 | 构建提速 |
| ccache | 任意 | 编译缓存 |
| Python | 3.10+ | 仅代码生成器需要 |
| Jinja2 | 见 `tools/codegen/requirements.txt` | 仅代码生成器需要 |
| OpenSSL | 3.0+ | Ed25519 清单验签（配置阶段 REQUIRED）；macOS 用 `openssl@3`，Windows 用 Chocolatey / vcpkg |

可选：安装 vcpkg 并设置 `VCPKG_ROOT` 后，`nlohmann/json`、`cpp-httplib` 会优先使用 vcpkg 版本；未安装时自动回落到 `third_party/` 内嵌头文件，构建不依赖网络。OpenSSL 不在回落范围内，缺失时配置会直接失败。

```bash
brew install cmake ninja ccache openssl@3
export OPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"   # openssl@3 是 keg-only，需手动指路
```

Windows 只构建服务端与测试时另需 CMake 3.25+、Ninja、Visual Studio 2022 Build Tools（MSVC，C++20）与 OpenSSL 3.0（`choco install openssl`，或 `vcpkg` 并设置 `OPENSSL_ROOT_DIR`）；若要构建 `shell/win` 桌面壳，还需要 WebView2 SDK 与目标机器上的 WebView2 Runtime（见下方「Windows 桌面壳」）。
不需要 Xcode、ccache 或 vcpkg，`cpp-httplib`、`nlohmann/json`、SQLite、Argon2 均已内嵌在 `third_party/`。

## 2. 构建

```bash
# 发布态：前端内嵌进二进制
cmake --preset macos-release
cmake --build --preset release

# 社区版（额度与能力见 docs/EDITIONS.md；不带此参数即全功能版）
cmake --preset macos-release -DXIAOTU_EDITION=community
cmake --build --preset release

# 开发态：前端由本地 dev server 提供，改 web/ 刷新即可
cmake --preset macos-dev
cmake --build --preset dev
```

产物：

```text
build/release/shell/xiaotu-inventory.app
build/dev/shell/xiaotu-inventory.app
```

macOS 产物是 `.app` bundle（图标、Info.plist、前端资源都在 bundle 内），可执行文件位于 `Contents/MacOS/xiaotu-inventory`。
另有一个不依赖 WebView 的命令行产物 `build/release/server/xiaotu-server`，用于网络版与浏览器开发。

构建目标有三个业务目标：`xiaotu_core`（纯业务）、`xiaotu_server`（HTTP 服务与内嵌静态资源）、`xiaotu-inventory`（macOS WKWebView 壳），另有命令行入口 `xiaotu-server` 与 `tests/CMakeLists.txt` 里的一组 ctest 目标（`core_smoke`、`config_smoke`、`session_smoke`、`platform_paths_smoke`、`xlsx_smoke`、`masterdata_smoke`、`opening_smoke`、`report_smoke`、`api_smoke`、`system_shutdown_smoke`、`backup_smoke`、`print_paper_smoke`、`update_*_smoke` 等）。
Preset 对应关系：`macos-release` / `macos-dev` / `macos-community`（构建名 `release` / `dev` / `community`）用于 macOS 全量构建；
`windows-release` / `windows-dev` 用于 Windows，`windows-app` 用于 Windows 桌面版（服务端 + WebView2 壳，产物同 `build/windows`，并设置 `XIAOTU_BUILD_WIN_SHELL=ON`），`linux-ci` 用于 Linux 与 CI（构建目录 `build/ci-linux`）；所有非 macOS preset 的 `XIAOTU_BUILD_SHELL` 均为 `OFF`。
依赖全部内嵌在 `third_party/`（SQLite amalgamation、cpp-httplib、nlohmann/json、phc-winner-argon2 参考实现，均为 CC0 / Apache-2.0 / MIT 许可），构建不依赖网络；安装 vcpkg 后自动优先使用 vcpkg 版本。

单机版壳默认构建。只做服务端 / 业务逻辑开发时，可在任意平台关闭：

```bash
cmake --preset macos-release -DXIAOTU_BUILD_SHELL=OFF
cmake --build --preset release
```

关闭后不配置、不构建 `shell/` 目标，只保留 `core`、`server` 与测试；服务端入口为
`build/release/server/xiaotu-server`。Windows 上请使用下面的 `windows-*` preset 或同样的
`-DXIAOTU_BUILD_SHELL=OFF`。

运行测试：

```bash
ctest --test-dir build/release --output-on-failure
```

### 构建提速

- **Ninja**：所有 preset 均使用 Ninja。
- **ccache**：`CMAKE_C(XX)_COMPILER_LAUNCHER=ccache`，SQLite amalgamation 等大文件只编译一次。
- **vcpkg binary caching**：preset 已设置
  `VCPKG_BINARY_SOURCES=clear;files,<仓库>/.vcpkg-cache,readwrite`，
  依赖二进制缓存在仓库内 `.vcpkg-cache/`（已 gitignore），换构建目录不再重编依赖。
- **开发态不内嵌前端**：`-DXIAOTU_DEV_WEB=ON` 时跳过资源嵌入，缩短链接与启动前的编译时间。

### Windows：只构建服务端与测试

适用于在 Windows 上开发业务逻辑、跑测试、用浏览器访问页面，不需要 WKWebView 与 `.app` 打包。

```powershell
git clone git@gitee.com:lin-yuwei168/xiaotu-inventory.git
cd xiaotu-inventory
git switch -c <机器名>/<主题>   # 例如 macmini/报表 或 macbook/打印模板

cmake --preset windows-release
cmake --build --preset windows-release
ctest --test-dir build/windows --output-on-failure
```

产物为 `build\windows\server\xiaotu-server.exe`。启动网络版：

```powershell
.\build\windows\server\xiaotu-server.exe --server --port 8080 --data D:\xt-data
```

首次先设置管理员口令，再启动并用浏览器访问 `http://localhost:8080/` 登录：

```powershell
$env:XIAOTU_PASSWORD = '你的口令'
.\build\windows\server\xiaotu-server.exe --data D:\xt-data --set-password admin
```

#### Windows 桌面壳（可选）

`shell/win` 是 Win32 + WebView2 工程。桌面版统一用 `windows-app` 预设：一次 configure 同时产出服务端与壳（产物都在 `build\windows`），构建号与编译选项天然一致；CI 与 `tools\package\package_windows.ps1` 都走这条单一入口，再用 Inno Setup 编出**未签名安装包**上传 artifact。签名是参数化空位：配置了证书 secret 才调用 signtool，没有就跳过并在产物说明里标注「未签名」。

前置条件：

- Windows 10/11 x64，Visual Studio 2022 Build Tools（含 C++ 工具集），CMake 3.25+、Ninja。
- **WebView2 SDK**：`shell\win\fetch-webview2.ps1` 会从 NuGet 下载 `Microsoft.Web.WebView2`（默认 1.0.4314.35），内置该版本的 SHA256 并在下载后校验（换版本用 `-Sha256 <hex>` 显式固定），解压到 `shell\win\.cache\webview2`；也可手动把 nupkg 放到该目录后重跑脚本。
- **OpenSSL 3.x**：`find_package(OpenSSL 3.0 REQUIRED)`；不在默认搜索路径时 configure 加 `-DOPENSSL_ROOT_DIR=<安装根>`，构建会把 `bin\libcrypto-*.dll` / `bin\libssl-*.dll` 拷到壳旁边。
- **WebView2 Runtime**：开发机与目标机器都需要。Win11 自带；Win10 可从 <https://go.microsoft.com/fwlink/p/?LinkId=2124703> 安装。Windows 安装包在缺失时默认勾选自动安装（需联网；`/VERYSILENT` 静默安装同样生效），绿色包需手动安装。首次安装耗时基线见 `packaging/win/README.md`（Win10 干净 VM：总 67.6 s，其中 WebView2 64.9 s）。

```powershell
.\shell\win\fetch-webview2.ps1
.\tools\win\build.ps1 -Preset windows-app          # 等价于下面两条
# cmake --preset windows-app
# cmake --build --preset windows-app
```

产物为 `build\windows\server\xiaotu-server.exe` 与 `build\windows\shell\win\xiaotu-shell.exe`，两者需同目录运行。`shell/win` 仍可独立 configure（`cmake -S shell\win -B shell\win\build ...`），但正式出包只用 `windows-app`。细节见 `shell/win/README.md`（含启动日志 `%LOCALAPPDATA%\com.simem.xiaotu\shell-boot.log` 的版本头与 256 KB 轮转）。

前端开发态用 `windows-dev`：

```powershell
cmake --preset windows-dev
cmake --build --preset windows-dev
python -m http.server 5173 --directory web   # 终端 A
.\build\windows-dev\server\xiaotu-server.exe  # 终端 B，无参数 = 浏览器单机模式
```

终端 B 会打印 `http://127.0.0.1:5173/?api=...#t=...`，直接打开即可；改 `web/` 后刷新页面。
`windows-*` preset 已设置 `XIAOTU_BUILD_SHELL=OFF`；不用 preset 时手动加
`-DXIAOTU_BUILD_SHELL=OFF` 即可。

## 3. 运行

### 单机版

```bash
open ./build/release/shell/xiaotu-inventory.app
```

程序会：定位数据目录 → 初始化/迁移数据库 → 绑定 `127.0.0.1:随机端口` → 生成一次性 token → 打开 WKWebView 加载 `http://127.0.0.1:<port>/#t=<token>`。关闭窗口即退出。

### 网络版

首次启动前先给内置管理员设置口令（口令长度 8–128，经 Argon2id 散列存储）：

```bash
XIAOTU_PASSWORD='你的口令' ./build/release/server/xiaotu-server \
  --data /tmp/xt-data --set-password admin
```

然后启动服务：

```bash
./build/release/server/xiaotu-server --server --port 8080 --data /tmp/xt-data
```

端口、监听地址、数据目录、日志级别/目录也可以写在 `config.toml` 里，避免每次拼参数：

```toml
[server]
listen = "0.0.0.0"
port = 8080

[storage]
data_dir = "/var/lib/xiaotu"

[log]
level = "info"
dir = "/var/log/xiaotu"

[sales]
credit_limit_mode = "warn"

[update]
channel = "stable"
rollout_percent = 100
auto_check = true
prefetch = true
# manifest_url = "https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json"
# manifest_file = "/var/lib/xiaotu/update-manifest.json"
```

默认读取 `<数据目录>/config.toml`，也可用 `--config` 或 `XIAOTU_CONFIG` 指定。优先级：**命令行 > 环境变量 > config.toml > 内置默认**。配置文件支持 `[server]`、`[storage]`、`[log]`、`[sales]`、`[update]` 五个段，写错段名/键名会带行号报错。

`[sales]` 段只有一个键：`credit_limit_mode`，`warn`（默认，超信用提示后仍可审核）/ `reject`（超信用直接拒绝）。

`[update]` 服务于网络版更新链路，可用键与默认值：

| 键 | 默认值 | 说明 |
| --- | --- | --- |
| `manifest_url` | 空（不启用） | 厂商清单地址，必须 HTTPS；拉取后验签并缓存 10 分钟，失败回退旧缓存 |
| `manifest_file` | 空（不启用） | 本地/离线清单路径；与 `manifest_url` 同时配置时作为兜底 |
| `channel` | `stable` | 只接受 `stable` / `beta` |
| `min_supported_version` | 空 | 形如 `1.2.3`；低于它的桌面客户端在启动握手时直接展示“必须升级”阻塞页，网络版检查接口同时返回强制升级标记 |
| `rollout_percent` | `100` | 灰度比例，1–100；单机版与网络版都按安装 ID 稳定分桶，强制更新（`mandatory=true`）不受比例限制 |
| `auto_check` | `true` | 网络版服务端启动 30 秒后与每 24h±2h 自动检查更新；运行中不可切换，**改后需重启服务** |
| `prefetch` | `true` | 自动检查发现新版本时后台下载并校验安装包；失败按 60s / 600s 退避重试 2 次；运行中不可切换，**改后需重启服务** |
| `public_key_file` | 空 | 清单验签公钥文件 |
| `verifier_python` | `python3` | 清单验签脚本的解释器 |
| `verifier_script` | 空 | 清单验签脚本路径 |

`auto_check` 与 `prefetch` 只影响自动链路：关闭前者停止后台检查，手动「检查更新」仍可用；关闭后者不自动下载，用户仍可点「下载并校验」。两项在服务启动时读取，运行中不提供切换，修改后需重启；`GET /api/update/status` 只读回显当前取值。

服务端更新链路（网络版）：`GET /api/update/check` 免登录做轻量握手；`GET /api/update/status`、`POST /api/update/download`、`POST /api/update/download/cancel`、`POST /api/update/install` 需要登录，下载、取消与安装仅管理员可用。下载目录固定为 `<数据目录>/updates/`，安装包先按清单 `size` 与 sha256 校验、再用同一验证工具验签，失败会删除文件并写日志；下载前清掉旧包，后台检查确认已是最新且下载空闲时清空目录，取消会终止下载并删除半成品。安装需二次确认：服务端复验安装包后停接单、等待在途请求归零、WAL checkpoint、更新前备份并写更新意图，再调用随包分发的 relayup 替换并重启；新进程通过业务探针后才对外服务，失败由 relayup 回滚二进制、按意图标记用更新前备份恢复数据库（1.0.35 起不再有旧替换脚本与 `[update] engine` 开关；1.0.34 遗留的 `[update] engine` 会被忽略并写告警。`919ba65` 不回退，观察期顺延到 1.0.35 之后，见 `docs/1.0.35-旧更新路径删除清单.md`）。

完整说明、systemd 单元与运维步骤见 [docs/部署与配置.md](docs/部署与配置.md)，示例见 `deploy/config.toml.example`、`deploy/systemd/xiaotu.service`。

Linux 只支持用户级安装（程序与数据放在用户可写目录，不需要 sudo）；系统级安装（`/opt`、`/usr`、包管理器安装、root 运行）不在支持范围，边界见 [docs/发行与安装说明.md](docs/发行与安装说明.md)。

浏览器访问 `http://<本机 IP>:8080/`，用 `admin` 和新口令登录。局域网其他机器访问时把 IP 换成本机地址；若前面有 TLS 反向代理，带上 `X-Forwarded-Proto: https`，会话 Cookie 会自动加 `Secure`。

并发能力有可复现的压测脚本与结论：`tools/loadtest/mixed_load.py` 模拟 10–30 个用户混合读写，核对单据号与库存一致性，方法与实测数据见 [docs/并发压测.md](docs/并发压测.md)。

登录安全现状：

- 会话保存在数据库里，重启服务后仍然有效。**空闲 30 分钟**没有操作即失效，每次访问滑动续期（同一会话最多每分钟写一次库）；同时有**绝对 12 小时**上限，从登录签发时刻起算，期间无论是否活跃，到时都必须重新登录。两个值可在「系统参数」页调整（`session_idle_minutes` / `session_absolute_hours`，默认 30 / 12）。登出、改密、用户停用或删除都会让对应会话立即失效。数据库里只存令牌的散列，不存明文令牌。改数据目录或恢复另一个备份等于换了一个库，旧会话不再存在，需要重新登录。
- 登录失败保护分两层：已存在账号连续 5 次错口令后落库锁定 15 分钟（返回 `429 ACCOUNT_LOCKED`，锁定期内口令正确也不放行），成功登录即清零；不存在的用户名走内存限流（来源 IP + 用户名，5 分钟窗口内 5 次后返回 `429 TOO_MANY_ATTEMPTS`），避免账号枚举。
- 会话 Cookie 为 `HttpOnly`、`SameSite=Strict`；写操作必须带登录响应里的 `csrf`，放在 `X-CSRF-Token` 请求头，否则返回 `403 CSRF_INVALID`。
- 网络版禁用了启动 token 登录，只能用用户名与口令；单机版仍走一次性 token 自动登录。

### 开发态（前端不重新编译）

```bash
# 终端 A：任意静态服务器提供 web/
python3 -m http.server 5173 --directory web

# 终端 B：开发态构建的骨架
open ./build/dev/shell/xiaotu-inventory.app
```

WebView 会打开 `http://127.0.0.1:5173/?api=http://127.0.0.1:<port>#t=<token>`，页面通过 `?api=` 找到后端；改 `web/` 下的文件后刷新窗口即可。也可用 `XIAOTU_DEV_URL` 环境变量指定其他地址。

### 数据位置

- macOS：`~/Library/Application Support/com.simem.xiaotu/app.db`
- `--data <目录>` 可覆盖（测试用）。

**仓库、数据库文件、构建产物都不要放在 iCloud Drive、OneDrive 等同步目录**：同步客户端会并发读写与整文件替换，SQLite 的锁在这些目录上不可靠，可能损坏数据库；构建产物被同步也会拖慢构建。推荐仓库放 `~/Developer/`。

程序启动时会检测数据目录并给出提示：命中 iCloud Drive（`~/Library/Mobile Documents/`）或 OneDrive 时，控制台、日志与界面顶部都会显示告警和迁移指引；只告警不拦截。

同一数据目录同一时间只允许一个实例运行（`<数据目录>/app.lock`，Windows 用命名互斥体、macOS 用 `flock`）。重复启动会提示已有实例的 PID 后直接退出；`--backup`、`--set-password` 与 `--partner-preview` 属于维护命令，不参与该锁，`--restore` 仍要求停服。

### 备份与恢复

- 迁移前自动备份：启动时若数据库版本低于代码内置版本，先用 `VACUUM INTO` 写 `<备份目录>/app-<时间>-pre-v<旧版本>.db`（默认 `<数据目录>/backups`）；备份失败则中止迁移，不带着未备份的数据升级。**粒度是「每次启动迁移前一张整库快照」，不是每版一张**；一次跨多版的升级只有升级前这一个还原点。需要回到中间版本时，用该快照恢复后，再按目标版本手工重放迁移，不能直接跳到中间版本。
- 手动备份：`<程序> --data <数据目录> --backup`，输出快照路径与字节数。
- 每日备份：`<程序> --data <数据目录> --backup-daily`，当天尚未成功备份时才执行，生成 `app-<时间>-daily.db` 并清理旧备份；保留最近 30 份日备份，每个自然月额外保留最新 1 份；manual 与 `pre-*` 备份不参与清理。
- 备份位置：默认 `<数据目录>/backups/`，可用 `[storage] backup_dir` 单独指定：空串或未配置表示沿用默认；相对路径按数据目录解析（不受启动 cwd 影响），绝对路径原样使用。备份与库同盘仍是最脆弱的位置——同一块盘坏了，库和备份一起没；单独指定到另一块物理盘或 NAS 才有意义，且仍建议保留异地副本。备份不加密，加密也不能替代异地。
- 恢复：`<程序> --data <数据目录> --restore <备份文件>`；先做 `PRAGMA integrity_check`，目标已存在时留一份 `pre-restore-*.db`，再覆盖并清理 `-wal` / `-shm`。恢复必须在服务停止时执行。复制或校验失败时会用 `pre-restore-*.db` 自动回滚，不会留下半截库。
- 恢复向导：登录后进入「系统 → 备份与恢复」，可列出备份（时间、大小、schema）并预检查（能否打开、完整性、是否本程序库、schema 兼容性），二次确认后提交。提交即进入维护态（其他写请求返回 503 `MAINTENANCE_MODE`）并优雅退出；下次启动在打开数据库之前复用 `restore_database` 完成替换，成功后写 `restore` 审计，结果在重启后的页面顶部展示。
- 恢复审计：成功与失败都写 `audit_log`（`action=restore`、`entity=database`），`entity_no` 为备份文件名，`detail` 记录来源（命令行 / 网页向导）、恢复到的 schema 版本、`pre-restore-*` 安全备份文件名（成功）或失败原因（失败）。命令行没有登录用户，`actor` 固定为 `cli`，不伪造用户身份；网页向导的 `actor` 为发起恢复的登录用户。
- 快照是一致性单文件，可直接复制到另一台机器后恢复。
- 往来单位归并预览（只读）：`<程序> --data <数据目录> --partner-preview`，可选 `--partner-preview-format text|json|csv`。命令在**迁移之前**执行，只 `SELECT customer / supplier / ar_ap_entry`，不升级结构、不写业务表；按税号、名称+电话、仅名称三档列出候选合并组，并单独列出同一名称存在多个 `partner_key` 的单位。规则来源见 `docs/客户供应商合表方案.md`。

## 4. 走通一次完整链路

界面操作（左侧按「采购 / 销售 / 库存 / 财务 / 报表 / 基础资料 / 系统」分组，同一时间展开一组；报表是独立入口）：

1. 「基础资料 → 商品」→ 新增：编码 `T001`，名称 `测试商品`，单位 `件`。
2. 「采购入库」→ 选择仓库（内置「主仓库」）→ 添加明细行：选商品、数量 `5`、单价 `10.00` → 保存并审核，库存变为 `5`，流水一条 `PUR_IN`。
3. 「销售出库」→ 添加明细行：数量 `2`、单价 `12.34` → 保存并审核，库存变为 `3`，流水追加 `SAL_OUT`，应收台账同步生成。
4. 「库存」看到数量 `3`；对该销售出库点「反审核」后数量回到 `5`，流水追加一条 `REVERSE`（原流水不被删除）。

等价的命令行验证（网络版）：

```bash
XIAOTU_PASSWORD='AdminPassw0rd!' \
  ./build/release/server/xiaotu-server --data /tmp/xt-data --set-password admin
./build/release/server/xiaotu-server --server --port 18080 --data /tmp/xt-data > /tmp/xt.log 2>&1 &
curl -s -c /tmp/xt.cookies -o /tmp/login.json -H 'Content-Type: application/json' \
  -d '{"username":"admin","password":"AdminPassw0rd!"}' http://127.0.0.1:18080/api/login
CSRF=$(python3 -c 'import json;print(json.load(open("/tmp/login.json"))["csrf"])')
curl -s -b /tmp/xt.cookies -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
  -d '{"code":"T001","name":"测试商品"}' http://127.0.0.1:18080/api/items
curl -s -b /tmp/xt.cookies -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
  -d '{"doc_type":"PUR_IN","warehouse_id":1,"doc_date":"2026-11-12",
       "lines":[{"item_id":<上一步返回的 id>,"qty":"5","price_cents":1000}]}' \
  http://127.0.0.1:18080/api/documents
curl -s -b /tmp/xt.cookies -H 'Content-Type: application/json' \
  -d '{"doc_type":"SAL_OUT","warehouse_id":1,"doc_date":"2026-11-12",
       "lines":[{"item_id":<商品 id>,"qty":"2","price_cents":1234}]}' \
  http://127.0.0.1:18080/api/documents
curl -s -b /tmp/xt.cookies http://127.0.0.1:18080/api/stock/balances
```

## 5. 目录结构

```text
xiaotu-inventory/
├── CMakeLists.txt / CMakePresets.json / vcpkg.json
├── third_party/                   # 内嵌依赖（SQLite / cpp-httplib / nlohmann-json / argon2 / miniz）
├── .workflow/MasterPipeline.yml   # Gitee Go 流水线
├── .github/workflows/windows-build.yml  # GitHub 镜像的 Windows MSVC 构建
├── cmake/
│   ├── embed_resources.cmake      # 前端产物 → C++ 资源
│   └── generated_sources.cmake    # 生成器输出的源文件清单（自动生成）
├── core/                          # 纯业务，无平台代码
│   ├── include/xiaotu/
│   │   ├── db.h                   # 单写连接 + 读连接池 + 事务
│   │   ├── document.h             # 单据定义与通用引擎
│   │   ├── print_template.h       # 打印目标注册表、内置默认模板与模板服务
│   │   ├── doc_number.h           # 单据号生成器
│   │   ├── crud.h                 # 软删除、审计字段、唯一性校验
│   │   ├── context.h              # 请求上下文（操作人）
│   │   ├── permissions.h          # 角色权限（启动时从 app_role_permission 载入）
│   │   ├── edition.h              # 版本能力与额度判定
│   │   ├── user_service.h         # 用户 CRUD
│   │   ├── gen/                   # ← 生成物（DAO / Service / 版本能力表）
│   │   └── ...
│   ├── migrations/                # vNNN_*.sql，构建期由 core/cmake/embed_migrations.cmake 嵌入
│   └── src/                       # 手写实现（含 migrations.cpp 加载器）+ src/gen/（生成物）
├── server/                        # HTTP 层
│   ├── include/xiaotu/
│   │   ├── services.h             # 服务组合根
│   │   ├── http_guard.h           # guard("权限码", handler)
│   │   ├── platform_paths.h       # 数据目录（应用标识 com.simem.xiaotu）
│   │   ├── http_json.h / session_store.h
│   │   └── gen/                   # ← 生成物（路由声明）
│   └── src/                       # 手写路由（含 print_routes.cpp）+ cli_main.cpp + src/gen/（生成物）
├── modules/win_encoding/          # UTF-8 / 宽字符边界（POSIX 与 Win32 同语义实现）
├── shell/                         # 平台代码（可关闭）
│   ├── common/                    # 壳与服务的启动握手、endpoint 契约（endpoint.h / host_contract.h）
│   ├── mac/icon/                  # 应用图标 xiaotu.icns（shell/CMakeLists.txt 与 Info.plist 引用）
│   ├── mac/webview.mm             # WKWebView 宿主
│   ├── mac/updater.mm             # Sparkle 更新桥
│   └── win/                       # Win32 + WebView2 壳工程（可用 XIAOTU_BUILD_WIN_SHELL 接入顶层，默认关闭）
├── web/                           # 前端（无构建步骤）
│   ├── index.html / app.js / styles.css   # app.js 仅入口，加载 app/ 下的模块
│   ├── app/                       # ES modules（基础层、单据、订单、报表、打印、更新等）
│   ├── gen/                       # ← 生成物（列表页/表单页 + pages.json）
│   └── tests/                     # 前端 node --test（API 401、原生桥、DOM stub 等）
├── tests/                         # ctest 目标：core/config/session/platform_paths/xlsx/masterdata/opening/report/api/backup/print_paper/update_* 等
├── packaging/                     # Windows 分发打包（win/：Inno Setup 脚本、make-zip.ps1、sign.ps1、首次安装验证）
├── deploy/                        # config.toml 示例、systemd 单元、nginx、备份/更新 cron 与 rollout_whitelist.txt
├── docs/                          # 用户手册、技术方案、部署与配置、并发压测等
└── tools/
    ├── codegen/                   # 代码生成器（Python + Jinja2）
    │   ├── generate.py
    │   ├── schema/masterdata.json # 主数据表结构
    │   ├── schema/editions.json   # 版本能力与额度（社区版 / 全功能版）
    │   └── templates/*.j2
    ├── ci/                        # check.sh 与平台代码泄漏检查
    ├── frontend/                  # 前端 import 循环检查（check_import_cycles.mjs + baseline）
    ├── hooks/                     # 提交钩子（pre-commit 公钥门禁、setup-hooks.ps1）
    ├── loadtest/mixed_load.py     # 并发压测脚本
    ├── nightly/                   # 定时任务（nightly.sh 与 launchd plist）
    ├── relayup/                   # relayup 端到端驱动（e2e_driver.py、windows_e2e.ps1）
    ├── win/                       # Windows 构建/校验辅助（build.ps1、verify.ps1、ui-checks.ps1 等）
    ├── release/                   # 发布：publish_macos.sh、publish_windows.sh / .ps1、publish_release.sh、relayup_manifest.py、make_tree_zip.py + 三仓库共享的 manifest_v2.py / guard.py / gen_build.py / release_tag.py / check_version_bump.py / update_compare_vectors.json 及 .sha256
    └── package/                   # 打包 + selftest：package_macos.sh（dmg）、package_windows.ps1（zip + setup.exe）、manifest_whitelist.py、cleanup_oss_versions.sh、rollout_oss.sh、rollout_tiers.sh（分档放量，回读线上比例）、test_release_scripts.py、test_update_manifest.py
```

## 6. 开发细节

开发相关的实现口径已迁到 [docs/开发参考.md](docs/开发参考.md)，避免 README 随代码演进反复漂移：

- 代码生成器（schema → DAO / 服务 / 路由 / 前端页）与新增一张表的完整流程
- 单据同构引擎（单据定义、审核 / 反审核、库存与订单规则）
- 横切逻辑（权限、审计、单据号、日志、报表口径、导入导出、打印模板、系统参数、对账单）
- 已知限制与口径
- 多机开发流程与 CI（Gitee Go / GitHub 镜像）

构建、运行与发布仍以本 README 为准；数据库结构版本见第 0 节。

## 7. 打包与发布

三个产品：macOS 客户端（`.app`，内含服务端）构建在 `build/release`，最终为 `dist/xiaotu-inventory-<版本>.dmg`；Windows 客户端（服务端 + 壳）构建在 `build/windows`，最终为 `dist/xiaotu-inventory-<版本>-win64-setup.exe` 与 `-win64.zip`，服务端不单独发布。`dist/` 不入库（`.gitignore` 已忽略），只作为本机出包与 CI 的最终输出目录。

### macOS .dmg

一条命令从构建到出可分发的 dmg：

```bash
XIAOTU_SIGN_IDENTITY="Developer ID Application: Yuwei Lin (BMCUC4B6XX)" \
XIAOTU_NOTARY_PROFILE="xiaotu-notary" \
XIAOTU_BUILD=<BUILD.txt 的值> \
XIAOTU_UPDATE_MANIFEST_URL=https://dl.xiaotu.online/xiaotu/updates/stable/manifest.json \
XIAOTU_UPDATE_FEED_URL=https://dl.xiaotu.online/xiaotu/updates/stable/appcast.xml \
XIAOTU_UPDATE_PUBKEY=<Ed25519 公钥 base64> \
tools/package/package_macos.sh
```

- 产物：`dist/xiaotu-inventory-<版本>.dmg`（版本取自仓库根 `VERSION.txt`），内含 `小兔进销存.app` 与指向 `/Applications` 的「应用程序」软链；中间目录由 `mktemp` 创建，不落 `dist/`。
- 签名与公证是硬性前提：`XIAOTU_SIGN_IDENTITY` 与 `XIAOTU_NOTARY_PROFILE` 缺一即退出 1，不再回落到 ad-hoc 签名。
- 构建号 `XIAOTU_BUILD` 等于本项目 `BUILD.txt` 的值，写入 `Info.plist` 的 `CFBundleVersion`；发布时清单 `platforms.macos.build` 取同一个值（`publish_macos.sh` 优先用显式 `BUILD`，未传时回退 `gen_build.py`，仅用于本地验证，正式发布必须显式传 `BUILD.txt` 的值）。

### Windows 绿色包与安装包

```powershell
.\tools\package\package_windows.ps1 -Build <BUILD.txt 的值>
```

产物：`dist\xiaotu-inventory-<版本>-win64.zip`（绿色包）与 `dist\xiaotu-inventory-<版本>-win64-setup.exe`（Inno Setup 安装包，`packaging/win/xiaotu-inventory.iss` 的 `OutputDir` 为 `..\..\dist`）。未传 `-Build` 时脚本回退 `gen_build.py`，仅用于本地验证，不得用于正式发布。

### 发布号与 tag

发布 tag 为 annotated tag `xiaotu-v<semver>+<build>`：版本号只读本项目根 `VERSION.txt`，构建号只读本项目根 `BUILD.txt`，三个项目各自计数、互不影响；CI 的 Windows 发布由 `xiaotu-v*` tag 触发：

```bash
python3 tools/release/release_tag.py create --dry-run   # 断言来源在项目根内、build 大于本项目历史最大值
python3 tools/release/release_tag.py create --push      # 创建并推送 xiaotu-v<ver>+<build>
python3 tools/release/release_tag.py parse --tag xiaotu-v1.0.42+39 --ensure-latest   # CI 校验递增
```

- tag 的 semver 必须等于 `VERSION.txt`，build 必须等于 `BUILD.txt` 且大于本项目已发布的最大 build；tag 不可删除重打。
- 发布前先递增 `BUILD.txt`，否则 `create --dry-run` 会直接报「未大于本项目已发布最大值」。
- CI 由 tag 触发时用 `release_tag.py parse --ensure-latest` 取 `build`；`workflow_dispatch` 手动发布必须手填 build。
- 本地出包时把 `BUILD.txt` 的值传给 `XIAOTU_BUILD` / `-Build`，保证安装包、清单与 tag 一致。

### 发布到 OSS

macOS：`BUILD=<BUILD.txt 的值> PRODUCT=xiaotu tools/release/publish_macos.sh`；Windows：`BUILD=<BUILD.txt 的值> tools/release/publish_windows.sh`（或在 Windows 上用 `publish_windows.ps1`）。脚本上传安装包、用 `tools/release/manifest_v2.py` 生成并签 `dist/manifest.json`、生成 `dist/appcast.xml`、本地验签后上传；OSS bucket 为 `xiaotu-update`，对象前缀 `xiaotu/`，域名 `https://dl.xiaotu.online`。下载页由 `site.js` 读取清单自动同步，脚本不改写 HTML。已发版本补/改发行说明用 `NOTES_ONLY=true`，只上传说明页并重签清单，不重出包。

签名状态：macOS dmg 已用 Developer ID 签名、公证并 staple；Windows 安装包未签名，客户首次打开需按 [docs/客户安装说明.md](docs/客户安装说明.md) 放行 SmartScreen，发版 Checklist 见 [docs/未签名分发注意事项.md](docs/未签名分发注意事项.md)。脚本、签名参数与校验方式见 [tools/package/README.md](tools/package/README.md)。

## 8. 参考

- 用户手册（面向使用者）：`docs/用户手册.md`
- 开发参考（代码生成、单据引擎、横切逻辑、CI）：`docs/开发参考.md`
- 技术方案：`docs/进销存技术方案.md`
- 2.0 独立新仓重构方案（待迁移到新仓，不属于 1.x 已实施改造）：`docs/重构方案-Fenestra-Vue3.md`、`docs/重构方案-文件级映射.md`
- 长期经验库草稿（计划随 2.0 方案迁入新仓）：`experience/README.md` 与 `experience/INDEX.md`
- 数据库结构：`core/migrations/`（当前 v40；`core/src/migrations.cpp` 为加载器）
- API：`/api/health`、`/api/session`、`/api/items`、`/api/items/import`、`/api/items/export`、`/api/items/template`、`/api/warehouses`、`/api/suppliers`、`/api/suppliers/import`、`/api/suppliers/export`、`/api/suppliers/template`、`/api/customers`、`/api/customers/import`、`/api/customers/export`、`/api/customers/template`、`/api/units`、`/api/users`、`/api/audit-logs`、`/api/ar-ap`、`/api/settlements`、`/api/settlements/{id}/reverse`、`/api/reports/stock-balance`、`/api/reports/stock-ledger`、`/api/reports/goods-flow`、`/api/reports/inventory-summary`、`/api/reports/sales-profit`、`/api/reports/sales-summary`、`/api/reports/sales-detail`、`/api/reports/purchase-summary`、`/api/reports/purchase-detail`、`/api/reports/other-flow-summary`、`/api/reports/dashboard`、`/api/reports/ar-ap-aging`、`/api/reports/fund-ledger`、`/api/reports/fund-balances`、`/api/reports/statement`（报表接口加 `?format=csv` 或 `?format=xlsx` 导出）、`/api/documents`、`/api/documents/page`、`/api/documents/{id}`、`/api/documents/{id}/approve`、`/api/documents/{id}/reverse`、`/api/documents/{id}/convert`、`/api/documents/{id}/close`、`/api/cost-adjustments/drafts`、`/api/fund-accounts`、`/api/print-templates`、`/api/print-templates/{id}/default`、`/api/print/targets`、`/api/print/render`、`/api/stock/balances`、`/api/stock/ledger`、`/api/stock/cost-recalc`

`GET /api/documents` 的两种返回形态：不带 `keyword`、`date_from`、`date_to`、`status`、`amount_min`、`amount_max`、`page`、`page_size` 中任一参数时，仍返回原来的 JSON 数组（兼容旧调用）；带任一参数时返回 `{rows, total_count, total_amount_cents, page, page_size}`。关键字覆盖单号 / 往来单位 / 业务员 / 备注四项，日期与金额均为闭区间，`status` 取 `draft` / `approved` / `reversed`，`page_size` 上限 100（默认 20），合计与列表使用同一套 WHERE、不受分页影响。新前端可直接用 `GET /api/documents/page`：参数同上，但始终返回 `{rows, total_count, total_amount_cents, page, page_size}` 对象，不随参数有无切换形态。
