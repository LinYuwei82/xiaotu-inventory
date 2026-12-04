# partner 统一收口方案（设计稿，待批准）

> 状态：**待批准**。批准前不改任何代码。
> 代码基准：`main` @ `ce6ddfd`（1.0.42 / build 39，schema v40，2026-12-04 取证）。
> 前置文档：[客户供应商合表方案.md](客户供应商合表方案.md)（历史归档，v28–v30 的设计与落地记录）。本方案是它的**第四步（界面收口与旧表下线）**续作，并把该文档 §5.3、§6.1、§8 的待办落到当前代码坐标上。
> 关联台账：[缺口清单.md](缺口清单.md) 第 2.1 节、第五节第 3 项、第七节不确定项。

---

## 0. 结论速览

1. **写入端的键已经收口了**。单据审核与期初导入统一产出 `P:{partner_id}`，档案缺失时按需补建（`partner_key_for_archive`，[core/src/partner_resolve.cpp:198](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_resolve.cpp#L198)）。缺口清单第 2.1 节「剩余缺口」的表述过窄，第七节不确定项「销售链路未切换」已与代码不符，属文档漂移，随本方案一并订正。
2. **真正的收口对象是档案主数据的事实来源**：新建/改名/停用/删除客户或供应商，仍然只写 `customer`/`supplier` 两张旧表，`partner` 靠滞后补建或干脆不建。
3. 取证发现**三处真实数据漂移**（第 3 节），不是"以后再优化"，而是会导致已删客户在下拉里重现、改名后报表与台账名不一致的现存缺陷。收口的第一价值是修这三处。
4. **推荐"镜像双写"而非"视图替换"**（第 2 节 A/B 选型）：`partner` 升为事实来源，`customer`/`supplier` 降级为镜像，旧表不重命名、不建视图、不删列。理由是当前 schema 已发布到 v40，历史 `C:`/`S:` 键与三处报表 JOIN 都依赖旧表可读，方案 B 让每一步都可单独回滚。
5. 前端**零改动**可达成收口：`/api/customers`、`/api/suppliers` 的路径、请求体、页面全部保留，只在服务端把落库目标换成 `partner` + 镜像。不引入「往来单位」新菜单（那是产品变化，需另行确认）。
6. 分五阶段（S0–S4），每阶段一个可回滚点、一组验收判据。**S0+S1 就能消掉第 3 节的全部缺陷**，S2 之后才是收益递减的读取侧改写，可按交付窗口截断。

---

## 1. 当前边界：已走 partner / 仍走旧表

以下每一行都是本轮读代码确认的，不是继承自归档文档的描述。

### 1.1 已经走 partner 的部分

| 位置 | 符号 | 事实 |
| --- | --- | --- |
| [core/src/partner_resolve.cpp:198](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_resolve.cpp#L198) | `partner_key_for_archive` | 能找到或补建出 partner 就产出 `P:{partner_id}`，否则退 `T:{名称}` / `T:（未指定）` |
| [core/src/partner_resolve.cpp:85](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_resolve.cpp#L85) | `ensure_partner_for_archive` | 客户沿用原 id、供应商取新 id 并写 `partner_legacy_map`；3 轮回环 + `INSERT OR IGNORE` 保幂等，抢不到映射就清孤儿行；`origin='AUTO_ARCHIVE'` |
| [core/src/partner_resolve.cpp:210](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_resolve.cpp#L210) | `partner_dimension_key` / `partner_key_aliases` | `P:`/`C:`/`S:` 统一折成 partner 维度并沿 `merged_into` 折算；别名集合覆盖历史键 |
| [core/src/document_persist.cpp:319](file:///Users/lin/Projects/xiaotu-inventory/core/src/document_persist.cpp#L319) | `insert_header` | 客户侧 `doc_header.partner_id` 经映射写 partner.id；`customer_id` 保留档案 id |
| [core/src/document_validate.cpp:90](file:///Users/lin/Projects/xiaotu-inventory/core/src/document_validate.cpp#L90) | `enforce_credit_limit` | 额度以 `partner.credit_limit_cents` 为准，档案缺失才回落镜像；已占用沿合并链汇总 |
| [core/src/document_persist.cpp:184](file:///Users/lin/Projects/xiaotu-inventory/core/src/document_persist.cpp#L184) | `merged_open_ar_ap_cents` | 递归 CTE，深度上限 32 防成环 |
| [core/src/report_service_finance.cpp:47](file:///Users/lin/Projects/xiaotu-inventory/core/src/report_service_finance.cpp#L47) | `ar_ap_aging` | `key_dim` CTE 把历史 `C:`/`S:` 折成 `P:` 再分组，名称优先取 `partner.name` |
| [core/src/customer_service.cpp:62](file:///Users/lin/Projects/xiaotu-inventory/core/src/customer_service.cpp#L62) | `set_customer_credit_limit` | 额度唯一写入点：写 partner 同时镜像回 customer |
| [server/src/partner_routes.cpp:93](file:///Users/lin/Projects/xiaotu-inventory/server/src/partner_routes.cpp#L93) | `register_partner_routes` | `/api/partners`（只读清单，带 `merged_into` 与 `supplier_ids`）、`merge-preview`、`merge`、`undo`、`merge-log` |
| [web/app/core_api.js:148](file:///Users/lin/Projects/xiaotu-inventory/web/app/core_api.js#L148) | `loadMergedTraders` / `filterMergedTraders` | 前端读 `/api/partners` 隐藏已合并档案，在 `api()` 层拦截 `/api/customers`、`/api/suppliers` |
| [core/migrations/v036_doc_header_partner_id_backfill.sql](file:///Users/lin/Projects/xiaotu-inventory/core/migrations/v036_doc_header_partner_id_backfill.sql) | — | 只回填 `partner_id = 0 AND customer_id > 0` 且能精确映射的行，不按名称硬匹配 |

### 1.2 仍走旧表的部分（收口面）

| # | 位置 | 现状 | 收口后 |
| --- | --- | --- | --- |
| 1 | [tools/codegen/schema/masterdata.json:68](file:///Users/lin/Projects/xiaotu-inventory/tools/codegen/schema/masterdata.json#L68) / [:90](file:///Users/lin/Projects/xiaotu-inventory/tools/codegen/schema/masterdata.json#L90) | `customer`、`supplier` 两条独立表定义，各自生成 DAO/Service/Routes/Page | 新增 `partner` 条目；两条旧条目改为"API 不变、落库走 partner" |
| 2 | [core/src/gen/customer_dao.cpp:64](file:///Users/lin/Projects/xiaotu-inventory/core/src/gen/customer_dao.cpp#L64)、[supplier_dao.cpp:63](file:///Users/lin/Projects/xiaotu-inventory/core/src/gen/supplier_dao.cpp#L63) | 生成层直接 `INSERT/UPDATE customer|supplier` | 保留，但只作镜像写入 |
| 3 | [server/include/xiaotu/services.h:52](file:///Users/lin/Projects/xiaotu-inventory/server/include/xiaotu/services.h#L52) | `gen::SupplierService supplier` 直连生成层，**供应商完全没有手写层** | 加 `SupplierService` 手写包装（对齐客户的既有结构） |
| 4 | [core/src/document_persist.cpp:128](file:///Users/lin/Projects/xiaotu-inventory/core/src/document_persist.cpp#L128) | `archive_name` 读 `customer`/`supplier` 校验可用性并取名 | 改读 `partner`（含 `merged_into = 0`） |
| 5 | [core/src/report_service.cpp:71](file:///Users/lin/Projects/xiaotu-inventory/core/src/report_service.cpp#L71)、[report_service_purchase.cpp:52](file:///Users/lin/Projects/xiaotu-inventory/core/src/report_service_purchase.cpp#L52) / [:216](file:///Users/lin/Projects/xiaotu-inventory/core/src/report_service_purchase.cpp#L216) | `LEFT JOIN supplier s ON s.id = h.partner_id` | 见第 4 节 R3：经映射折到 partner 取名，保留名称快照回落 |
| 6 | [core/src/settlement_repository.cpp:65](file:///Users/lin/Projects/xiaotu-inventory/core/src/settlement_repository.cpp#L65) | `partner_name` 按 `C:`/`S:`/`P:` 分别查三张表 | **有意不改**（第 5 节不做项 2） |
| 7 | [core/src/masterdata_io.cpp:138](file:///Users/lin/Projects/xiaotu-inventory/core/src/masterdata_io.cpp#L138) / [:779-821](file:///Users/lin/Projects/xiaotu-inventory/core/src/masterdata_io.cpp#L779) | 导出已 `LEFT JOIN partner` 取额度；导入仍写生成 DAO | 导入切 partner 写入点，Excel 模板与列定义不变 |
| 8 | [core/src/partner_preview.cpp:225](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_preview.cpp#L225) / [:244](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_preview.cpp#L244) / [:286](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_preview.cpp#L286) | 归并预览扫旧表找候选 | 改扫 `partner`，旧表扫描保留为兼容分支 |
| 9 | [masterdata.json:73](file:///Users/lin/Projects/xiaotu-inventory/tools/codegen/schema/masterdata.json#L73) / [:95](file:///Users/lin/Projects/xiaotu-inventory/tools/codegen/schema/masterdata.json#L95) | `max_partners` 配额 = 两表 `COUNT` 相加 | 改单表 `COUNT(*) FROM partner` |
| 10 | [tools/codegen/generate.py:218](file:///Users/lin/Projects/xiaotu-inventory/tools/codegen/generate.py#L218) | 只有 `nav_group`，**无 `no_nav` / `nav_page`** | 需扩展（第 6 节） |
| 11 | [web/gen/pages.json](file:///Users/lin/Projects/xiaotu-inventory/web/gen/pages.json) | 仅 `customer`、`supplier` 两条导航 | 不新增条目（结论 5） |
| 12 | 前端单据/收付款/报表下拉：[order.js:26](file:///Users/lin/Projects/xiaotu-inventory/web/app/order.js#L26)、[pages.js:31](file:///Users/lin/Projects/xiaotu-inventory/web/app/pages.js#L31)/46/60/84/99、[finance.js:121](file:///Users/lin/Projects/xiaotu-inventory/web/app/finance.js#L121)、[salesreport.js:72](file:///Users/lin/Projects/xiaotu-inventory/web/app/salesreport.js#L72)、[report.js:161](file:///Users/lin/Projects/xiaotu-inventory/web/app/report.js#L161) | 全部取 `/api/customers`、`/api/suppliers` 的**档案 id** | 保持不变（后端镜像保证 id 有效） |

### 1.3 一个必须先讲清的语义分裂

`doc_header.partner_id` 这一列现在装两种东西：

- 销售类单据：写入前经 `find_partner_for_archive` 映射 → **partner.id**（[document_persist.cpp:329-334](file:///Users/lin/Projects/xiaotu-inventory/core/src/document_persist.cpp#L329)）；
- 采购类单据：`archive_partner_id = input.partner_id` 未映射 → **supplier 档案 id**（同一函数，客户分支之外的路径）。

它没有被破坏功能——销售读 `h.customer_id`，采购读 `h.partner_id` 并 JOIN supplier，各自自洽。但任何"按 `partner_id` 查 partner"的新代码都会在采购侧取空。本方案的处理是 **R3 改造**（第 4 节），而不是回填改写历史列。

---

## 2. 架构选型：镜像双写（B）vs 视图替换（A）

| | **方案 A：视图替换**（合表方案 §4.2 第 5/6 项原案） | **方案 B：镜像双写**（本方案推荐） |
| --- | --- | --- |
| 做法 | v41 把 `customer`/`supplier` 改名 `*_legacy`，建同名只读视图；供应商视图的 `id` 取 `partner_legacy_map.legacy_id` | 旧表保留原样，`partner` 为事实来源，同一写事务内同步镜像行 |
| 报表 JOIN | 零改动（视图同名同列） | 零改动（镜像保真） |
| 漏改的写入路径 | 直接报错（合表方案 §1.3 认为这是优点） | 静默写旧表，靠 S0 的对账断言与 S4 的收尾校验兜住 |
| id 空间 | 供应商仍需持续分配 legacy id，映射不能停；视图 `id` 不是真列，索引退化 | 客户 partner.id = customer.id（v28 已 1:1），供应商沿用现有映射，无新 id 语义 |
| 老库升级 | 已发布到 v40，改名是破坏性 DDL，回退只能靠备份文件 | 加列/补行，不删不改名 |
| 可分步性 | 视图必须在一次迁移里到位，中途状态少 | 每个读取侧改点独立可回滚 |
| 回滚成本 | 高（需还原表名与视图） | 低（停掉镜像调用即可，数据无双主） |

**推荐 B**，且 B 是 A 的子集：B 完成后如果将来仍想要"写旧表即报错"的硬闸，可以在 S4 之后单独做一次视图替换，届时窗口内已无业务写入。

B 的代价要写明白：**双写窗口期长**，镜像一致性必须可验证，否则等于把"两套数据"的问题从"partner 滞后"变成"partner 与镜像字段漂移"。第 7 节的对账 SQL 就是为此存在。

---

## 3. 三处真实数据漂移（S1 的必修项）

这三条是本轮取证的新发现，缺口清单未记录，属现存缺陷而非规划项。

| # | 缺陷 | 取证 | 用户可见后果 |
| --- | --- | --- | --- |
| **F1** | 客户改名/改联系人/停用**不回写 partner**：`CustomerService::update` 只调 `set_customer_credit_limit` | [core/src/customer_service.cpp:112-122](file:///Users/lin/Projects/xiaotu-inventory/core/src/customer_service.cpp#L112) | 账龄、欠款 Top N 的名称走 `COALESCE(NULLIF(p.name,''), MAX(t.partner_name))`（[report_service_finance.cpp:64](file:///Users/lin/Projects/xiaotu-inventory/core/src/report_service_finance.cpp#L64)）→ partner 里的旧名压过台账快照，改完名报表仍是旧名 |
| **F2** | 删除客户**不动 partner**：`CustomerService::remove` 直接 `base_.remove(id)` | [core/src/customer_service.cpp:124](file:///Users/lin/Projects/xiaotu-inventory/core/src/customer_service.cpp#L124) | `/api/partners` 只按 `is_deleted = 0` 过滤（[partner_repository.cpp:75](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_repository.cpp#L75)）→ 已删客户在 partner 侧仍"存在"，任何以 partner 为准的读取会重现它；额度也仍占在合并链里 |
| **F3** | **供应商侧零同步**：无 `SupplierService` 手写层，create/update/delete 全走生成层 | [server/include/xiaotu/services.h:52](file:///Users/lin/Projects/xiaotu-inventory/server/include/xiaotu/services.h#L52)，`grep partner core/src/supplier_service.cpp` 无此文件 | 未被单据引用过的供应商在 partner 里根本没有行；被引用的那份是首次开单时的 `AUTO_ARCHIVE` 快照，之后改供应商资料永不更新 |

F1/F3 同根：**partner 只在额度或首次引用时被写**。F2 同根但方向相反：**partner 从不被删**。

---

## 4. 分阶段落地

每阶段独立可发布，末列是回滚方式。阶段内改动不得跨阶段混提（code 与 docs 分笔，按既有约定）。

### S0 · 基线固化与对账断言（只读，零行为变更）

- 新增 `core/src/partner_reconcile.{h,cpp}`：一组纯查询函数，返回第 7 节 C1–C5 的差集计数。
- 新增测试 `tests/partner_smoke.cpp`（沿用 `check(bool, message)` + 具名函数的既有惯例）：构造"新建客户/新建供应商/改名/停用/删除/合并"六种序列，断言当前**已知的** F1–F3 行为，并在 S1 完成后翻转为正确断言。
- 老库升级冒烟：从含未补建档案的 v40 库升到目标版本，记录 partner 覆盖率基线数值到本文件 §11。
- 回滚：删测试与新文件，无生产影响。

### S1 · partner 升为档案事实来源（核心，修 F1/F2/F3）

- 新增手写层 `core/src/partner_archive.{h,cpp}`，提供唯一入口：
  - `upsert_customer_partner(Conn&, customer_id, fields)` / `upsert_supplier_partner(Conn&, supplier_id, fields)`：有则更新全部镜像字段（名/联系人/电话/税号/地址/status/is_deleted/额度），无则补建（复用 `ensure_partner_for_archive` 的幂等与取号逻辑，把 `origin` 从 `AUTO_ARCHIVE` 提升为 `ARCHIVE_SYNC`，避免与"自动补建"语义混用）。
  - `drop_partner_for_archive(Conn&, side, archive_id)`：仅当该 partner 未被任何 `merged_into`/`partner_legacy_map`/`ar_ap_entry`/`settlement` 引用时软删，否则只同步 `is_deleted`。**不做硬删**，历史键必须还能解析。
- `CustomerService::update` 追加 `upsert_customer_partner`；`remove` 改为事务内 `gen::CustomerService::remove` + `drop_partner_for_archive`；`create` 已有额度写入，统一改为走 `upsert_*`（`origin` 传 `MANUAL`，因为它是用户显式建的档案）。
- 新建 `core/src/supplier_service.{h,cpp}`（对齐 customer 的结构），`server/include/xiaotu/services.h` 的 `gen::SupplierService supplier` 换成它；内部仍复用生成 DAO 做单表写。
- 编码唯一性：`partner.code` 有 `uk_partner_code` 硬约束（[v028](file:///Users/lin/Projects/xiaotu-inventory/core/migrations/v028_partner_table_1to1.sql)），旧表各自唯一但两表间可同码。`upsert_*` 冲突时沿用既有 `-C{id}` / `-S{id}` 后缀策略（[partner_resolve.cpp:99/145](file:///Users/lin/Projects/xiaotu-inventory/core/src/partner_resolve.cpp#L99)），并在返回体里带上 `code_conflict_note` 供界面提示。**不改旧表的 code 值**。
- 回滚：撤掉三处手写层的调用点，partner 退回"按需补建"模式；已写入的数据仍是合法 partner 行，无脏数据。

### S2 · 数据补齐迁移（v41）

- `core/migrations/v041_partner_backfill.sql`：
  - 为所有 `is_deleted = 0` 且 partner 无对应行的客户补 `partner`（同 id，`is_customer=1`，`origin='ARCHIVE_SYNC'`）；
  - 为所有无映射的供应商补 partner 新 id + `partner_legacy_map`（`side='supplier'`）；
  - 名称/税号全一致的重复档案**不自动合并**（合表方案 §0 结论 4）。
- 已发布的 v028–v040 一律不动（checksum 校验）。
- 迁移器不自动备份（沿用既有约定），发布前人工全量备份的 SOP 见合表方案 §4.1，本方案照抄执行。
- 回滚：v41 只 INSERT，回滚 = 按 `origin='ARCHIVE_SYNC'` 且无任何引用的行删除；判据见 §7 C6。

### S3 · 读取侧改指 partner

按"改动小、影响可测"排序，允许只做到其中任一步：

| 步 | 改点 | 说明 |
| --- | --- | --- |
| R1 | `document_persist.cpp:128 archive_name` | 改读 `partner`（带 `status=1 AND is_deleted=0 AND merged_into=0`），旧表查询保留为回落分支，覆盖 v41 之前的异常行 |
| R2 | `masterdata_io.cpp` 导入写入点 | 供应商导入补 `upsert_supplier_partner`；客户导入统一走 `upsert_*` 而不是 `set_customer_credit_limit` 单点。Excel 模板列不变，编码冲突处理不变 |
| R3 | 采购报表三处 JOIN（§1.2 #5） | 用 `partner_legacy_map` 折一次：`LEFT JOIN partner_legacy_map m ON m.side='supplier' AND m.legacy_id = h.partner_id LEFT JOIN partner p ON p.id = COALESCE(m.partner_id, h.partner_id)`，取名 `COALESCE(NULLIF(p.name,''), NULLIF(h.customer,''), '未指定供应商')`。这样老数据（supplier id）与新数据（若采购也改存 partner id）都能显示。**本步不改 `doc_header.partner_id` 的写入语义**，见 §5 不做项 3 |
| R4 | `partner_preview.cpp` 候选扫描 | 主扫 `partner`，旧表扫描降为兼容分支 |
| R5 | `masterdata.json` 配额 | `max_partners` 改 `SELECT COUNT(*) FROM partner WHERE is_deleted = 0 AND status = 1` |
| 回滚 | 逐步独立，任一步单独 revert 不影响其他 | R3 每改一处跑 `tests/report_smoke.cpp` 的逐行+合计对账 |

### S4 · codegen 与导航（收益最低，可推迟到下个版本）

- 前置：`generate.py` 支持 `no_nav` / `nav_page`（第 6 节，预计 30 行内）。
- `masterdata.json` 加 `partner` 条目（`no_nav: true`，API `/api/partners` 与既有只读路由合并，权限沿用 `customer.read`/`customer.write`），把 `customer`/`supplier` 两条的 DAO 生成关掉、页面改为 `nav_page` 映射。
- **任何情况下不手改 `core/src/gen/*`、`server/src/gen/*`、`web/gen/*`**（合表方案 §5.3 的红线，本方案继承）。
- 回滚：删 schema 条目重跑 `generate.py`，生成物回到当前状态。
- 判定：若 S1–S3 后 `/api/partners` 已无 CRUD 需求，S4 只为消除"生成层仍在描述旧表"的概念分裂，**不是功能缺口**。

---

## 5. 明确不做

1. **不删/不改名 `customer`/`supplier` 表，不建只读视图**。历史 `C:`/`S:` 键与三处报表 JOIN 依赖旧表可读，v40 已发布，改名是破坏性 DDL。
2. **不改 `settlement_repository.cpp:65 partner_name` 的三分支**。`C:`/`S:` 历史键必须继续查旧表；折成单表会让历史收付款记录显示为空名。
3. **不回填 `doc_header.partner_id` / `ar_ap_entry.partner_id` / `settlement.partner_id`**。这些列存的是下单时的档案 id，是历史事实（合表方案 §10 v30 记录已定）。§1.3 的语义分裂用 R3 的读取侧折算处理，不用数据改写处理。若将来要统一，属独立决策项（D3）。
4. **不自动合并同名档案**，仍由人工在归并预览里确认。
5. **不做净额合并、跨方向核销、账期计算、多公司隔离**（合表方案 §9）。
6. **不改打印模板与对账单版式**。
7. **不引入「往来单位」新菜单/新页面**（产品变化，需另议，见 D2）。

---

## 6. 生成器改造（S4 前置）

`generate.py` 现只识别 `nav_group`（[generate.py:218-227](file:///Users/lin/Projects/xiaotu-inventory/tools/codegen/generate.py#L218)）。需加两个 schema 能力：

```jsonc
// partner 条目：只生成 DAO/Service/Routes，不进导航
"no_nav": true

// customer 条目：导航与页面保留，数据源指向 partner
"nav_page": {
  "key": "customer", "role": "customer",
  "api": "/api/partners", "permission": "customer.read"
}
```

- `no_nav` 命中时跳过 `pages.json` 条目生成；
- `nav_page` 命中时用给定 `key/api/permission/title` 生成页面与 `pages.json` 条目，DAO 仍按 `table` 走。
- 改完必须 `python3 tools/codegen/generate.py --check` 无漂移（CI 门禁），并把 `generated_sources.cmake` 的增减一并纳入同笔提交。

---

## 7. 验收核对（S1/S2 完成后逐条跑）

前缀分布与差集，全部应为 0（除标注"允许非 0"的项）：

```sql
-- C1 partner 覆盖完整：有档案无 partner
SELECT COUNT(*) FROM customer c LEFT JOIN partner p ON p.id = c.id
 WHERE c.is_deleted = 0 AND p.id IS NULL;                      -- 期望 0
SELECT COUNT(*) FROM supplier s LEFT JOIN partner_legacy_map m
  ON m.side = 'supplier' AND m.legacy_id = s.id
 WHERE s.is_deleted = 0 AND m.partner_id IS NULL;               -- 期望 0

-- C2 镜像字段漂移（F1 回归闸）
SELECT COUNT(*) FROM customer c JOIN partner p ON p.id = c.id
 WHERE c.is_deleted = 0 AND (p.name <> c.name OR p.status <> c.status
   OR p.is_deleted <> c.is_deleted OR p.credit_limit_cents <> c.credit_limit_cents);  -- 期望 0
SELECT COUNT(*) FROM supplier s JOIN partner_legacy_map m
  ON m.side = 'supplier' AND m.legacy_id = s.id JOIN partner p ON p.id = m.partner_id
 WHERE s.is_deleted = 0 AND (p.name <> s.name OR p.status <> s.status
   OR p.is_deleted <> s.is_deleted);                            -- 期望 0

-- C3 已删档案仍在 partner 清单（F2 回归闸）
SELECT COUNT(*) FROM partner p WHERE p.is_deleted = 0 AND p.is_customer = 1
  AND NOT EXISTS (SELECT 1 FROM customer c WHERE c.id = p.id AND c.is_deleted = 0);  -- 期望 0

-- C4 写入端键前缀（合表方案 §8 第 8 条）
SELECT COUNT(*) FROM ar_ap_entry
 WHERE partner_key NOT LIKE 'P:%' AND partner_key NOT LIKE 'T:%';  -- 允许非 0（历史行），新增区间应为 0

-- C5 合并链完整性
SELECT COUNT(*) FROM partner a JOIN partner b ON a.merged_into = b.id
 WHERE a.merged_into <> 0 AND b.merged_into <> 0 AND a.id = b.merged_into;  -- 期望 0（无二元环）

-- C6 v41 回滚定位（仅回滚时使用）
SELECT COUNT(*) FROM partner WHERE origin = 'ARCHIVE_SYNC';
```

功能测试：

- `tests/partner_smoke.cpp`：F1/F2/F3 六序列断言（S0 建，S1 翻转）。
- `tests/report_smoke.cpp`：账龄、对账单、欠款 Top N、销售/采购明细与汇总**逐行 + 合计**在每一步前后一致（v36 已有的对账模式复用）。
- `tests/opening_smoke.cpp`：期初 `P:` 键与补建路径。
- `tests/api_smoke.cpp`：`max_partners` 配额（[:1253](file:///Users/lin/Projects/xiaotu-inventory/tests/api_smoke.cpp#L1253) 用例）在 R5 后计数不变；已删客户不出现在 `/api/partners`。
- `generate.py --check` 无漂移。

---

## 8. 待裁定（请逐条给结论，未定不动手）

| # | 问题 | 我的推荐 | 代价 |
| --- | --- | --- | --- |
| **D1** | F1/F2/F3 三个现存缺陷，是**独立小步先修**（S1 单独成一版发布），还是与 S2/S3 合在一版？ | 先单独修 S1：它是缺陷修复，风险最低、用户可感知（改名即时生效、删客户不再重现） | 拆两版多一次出包与灰度 |
| **D2** | 界面是否最终要出现「往来单位」统一页？ | 不做。保留客户/供应商两个页面，后端切源 | 用户看不到"同一单位既是客户又是供应商"的合并视图 |
| **D3** | `doc_header.partner_id` 的采购/销售语义分裂（§1.3）：只做 R3 读取侧折算，还是统一成 partner.id 并加迁移回填？ | 只做折算。历史列是事实快照，二次回填的收益不抵风险 | 该列长期双语义，需在开发参考里写明"禁止直接按此列 JOIN partner" |
| **D4** | 供应商是否要 `credit_limit_cents`（应付方向额度）？ | 不做，保持客户侧专属（`CHECK` 与 `enforce_credit_limit` 都只卡销售出库） | 无 |
| **D5** | `origin` 新增 `ARCHIVE_SYNC` 值是否需要？还是继续复用 `AUTO_ARCHIVE`？ | 新增。"用户建的档案"与"单据引用时补的影子"要能区分，否则 v41 回滚判据（C6）与后续对账无法界定范围 | 多一个枚举值，`partner.origin` 无 CHECK 约束，安全 |

---

## 9. 工作量与顺序

| 阶段 | 预估 | 前置 | 可发布 |
| --- | --- | --- | --- |
| S0 | 0.5 天 | 无 | 否（纯测试） |
| S1 | 1.5–2 天 | S0 | 是 |
| S2 (v41) | 0.5 天 + 老库升级实测 | S1 | 是 |
| S3 (R1–R5) | 各 0.5 天，可截断 | S2 | 是 |
| S4 | 1 天 | R5 之后 | 是 |

建议顺序：S0 → S1 → **发一版** → S2 → S3(R1,R2) → S3(R3–R5) → S4（可推迟）。

---

## 10. 随本方案要订正的文档（批准后再改）

1. [docs/缺口清单.md](缺口清单.md) 第 2.1 节「剩余缺口」改写为本方案的准确边界，并把 F1/F2/F3 列为独立子项。
2. 同文件第七节不确定项「客户侧是否已计划全面切换到 `partner`：…但销售链路未切换」→ 已切（`P:` 键 + v36 回填），删除或订正为"已定分阶段，见本方案"。
3. 同文件第五节第 3 项「partner 统一收口」补充"已定方案，见 partner统一收口方案.md"。
4. [docs/开发参考.md](开发参考.md) 主数据章节补一条硬约束：`doc_header.partner_id` 不得直接 JOIN `partner`（D3 结论落地）。
5. [docs/客户供应商合表方案.md](客户供应商合表方案.md) 顶部"历史归档"标注已存在，追加一行指针指向本方案即可，不改归档正文。

---

## 11. 实测记录（执行时填写）

- 老库升级基线（S0）：待填 C1/C6 数值。
- S1 后：待填 C2/C3 归零确认。
- S2 后：待填 v41 迁移耗时与补建行数。
- S3 每步：待填报表逐行对账结论。
