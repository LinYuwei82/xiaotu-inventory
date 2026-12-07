#include "xiaotu/migrations.h"

#include "migrations_data.h"

#include <cstdio>
#include <iterator>
#include <limits>
#include <map>
#include <string>

#include "xiaotu/error.h"

namespace xiaotu {
namespace {

// 各版本脚本已移至 core/migrations/vNNN_*.sql，构建期由 CMake 生成为
// kEmbeddedMigrations；下面保留原文的版本说明，便于排查历史约束与回退口径。

// v2：用户与角色。v1 的表结构保持原样，这里只新增表与内置数据。

// v3：供应商档案，并让单据可以引用供应商（名称快照保留在 doc_header.customer）。

// v4：计量单位档案。商品保留 unit 文本快照，新增 unit_id 指向档案，老数据 unit_id=0 继续按文本读取。

// v5：审计日志。只追加，不提供修改与删除；不建外键，对象被删除后仍可追溯。

// v6：调拨单需要调入仓库；0 表示非调拨单据。

// v7：客户档案、单据客户引用、应收应付台账与核销（只追加）。

// v8：自定义打印模板。模板只保存展示配置（纸张、页边距、字号、页眉页脚、列显示），
// 不保存 SQL、脚本或查询条件；列配置用子表，删除模板时一并软删除。

// v9：销售订单。订单复用 doc_header/doc_line，只增加订单状态与转出库映射，
// 不改旧表结构、不回填历史单据。

// v10：会话持久化。只新增表，不改既有表；表中只存令牌散列，不存明文令牌，
// 数据库文件泄露也不等于登录态泄露。csrf 需要回传给页面，按原样保存。

// v11：数量改为 4 位定点整数（×10000），金额仍为分。
// 盘点实盘数可能为 0，原 doc_line 的 CHECK (qty > 0) 会挡住，因此重建该表放宽为 qty >= 0；
// 重建时保留 v9 的 converted_qty / source_order_line_id 与全部索引。

// v12：资金账户与收付款单。纯增量：新增账户表、给 settlement 加列，
// 不修改任何历史金额、单号与核销分摊；老记录 account_id=0 表示「未指定账户」。

// v13：成本调整单。仓库与调整原因下沉到明细行；
// stock_ledger 允许「数量 0、金额非 0」的调整流水，因此两张表都重建。

// v14：结存数量/金额不得为负。只加触发器兜底，不重建表、不改历史数据；
// 历史负结存留给盘点单修正，迁移不做静默归零。

// v15：盘点流水拆分盘盈/盘亏方向。历史行按 qty 符号回填标签（方向是事实，不是推断），
// 只改 biz_type，不动数量与金额；反审核回冲行按其 qty 反推原方向。

// v16：其他出入库的业务类型。历史单据不猜业务含义，统一归入「其他」，
// 保证报表按类型归集时既不漏统计也不出现空值；非其他出入库单据保持空串。

// v17：商品分类、条码与税率。分类用 parent_id + path 冗余，按前缀匹配整棵子树，
// 不递归；层数由数据库放开、界面按产品约定卡三层。条码本版一商品一码，
// 同时建好 item_barcode 预留一商品多码的扩展位（暂不写入）。

// v18：职员档案与单据业务员。职员是业务档案，不强制绑定登录账号（user_id 预留），
// 与社区版「1 个账号、10 名职员」的额度口径一致。业务员落在单据表头，
// 销售订单 / 销售出库 / 销售退货适用，保存名称快照避免改名影响历史单据。

// v19：客户/供应商税号与客户信用额度。额度存整数分，0 表示不限制（最常见的新客户
// 场景），负数由服务层拒绝；是否硬拦由 config.toml 的 [sales] credit_limit_mode 决定。

// v20：应收应付期初。期初直接写 ar_ap_entry 并打标记，doc_id 固定为 0，
// 因此把原来「一张单据一条台账」的唯一索引放宽为只约束真实单据。

// v21：修正 item_barcode 预留位的自相矛盾。v17 给 item_id 建了唯一索引，
// 等于一商品只允许一行码，与「预留一商品多码」的注释冲突；这里改成普通索引。
// 条码本身的全局唯一（uk_item_barcode_code）保持不变；表当前无数据，行为不变。

// v22：系统参数。只存少量本来就该由用户维护、且有代码消费的键：
// 公司抬头（名称/电话/地址）会作为打印模板占位符并作为默认抬头。
// 表用 key/value 存字符串，键白名单在 SettingService 里维护，避免变成任意配置表。

// v23：负库存开关。默认 '0'（一律拒绝）。v14 的两个触发器改成带条件：
// 只有 app_setting 里显式写 '1' 才放行负结存，开关缺失或任何其他值都按拒绝处理，
// 默认路径不存在绕过；应用层仍保留 ensure_available 给出更友好的报错。

// v24：会话超时口径改为「空闲 30 分钟 + 绝对 12 小时」。
// 空闲窗口沿用滑动续期，绝对上限由 created_at 控制，两者都可调。

// v25：一商品多码正式启用。把现有 item.barcode 回填成主码行，升级不丢码；
// 之后 item.barcode 作为主码镜像由应用层同步，item_barcode 存全部码。

// v26：含税价第一步。单据行保存税率（整数万分比）、含税标记与算好的不含税/税额；
// 全部整数分，不引入浮点。历史单据按 0 税回填：net = amount、tax = 0。

// v27：打印纸型与缩放。paper_kind 区分单页纸与连续纸（针式），
// scale_mode 区分按纸宽自适应与原始尺寸；连续纸固定原始尺寸，不跟随缩放。

// v28：客户/供应商合表第一步——建 partner 与旧编号映射，只做 1:1 搬运，不做任何合并。
// customer / supplier 原地保留、继续可读写；partner_key 仍为 C:/S:/T:，本轮不切 P:，
// doc_header / ar_ap_entry / settlement 的引用一律不动。合并动作与键改写留到后续步骤。

// v29：partner 来源标记。自动补建（档案首次被单据/期初引用）写 AUTO_ARCHIVE，
// 历史迁移、手工与后续合并产生的记录保持 MANUAL；老数据由默认值补齐，不出现空标记。

// v30：客户/供应商合并动作。日志只追加，记录合并目标、源档案快照、映射快照、
// 源档案名下的全部历史键与当时的台账/核销水位，作为能否撤销的判定依据。
// 合并本身只写 partner.merged_into 与目标角色位，不改任何业务表的历史键。

// 单据幂等与乐观锁：request_id 空串不占唯一位（部分索引），历史行 version=0。

// v32：登录失败锁定与强制改密。锁定时刻沿用本地时间文本，与其它时间字段可比。

// v33：库存成本口径。默认 INCLUSIVE（按价税合计入账），与既有行为一致；
// changed_at 记录最近一次切换时间，空串表示从未切换。

// v34：审计来源可追溯。历史行两个字段为空串，不回填、不伪造。

// v35：批次与保质期仅为将来预留。当前不写入、不显示、不参与计算，也不建索引；
// 历史行与后续新写入的行都保持空串，测试负责防止将来误写。

// v36：历史销售单据 partner_id 回填。只填 partner_id = 0 且 customer_id > 0 的行，
// 映射沿用客户档案到 partner 的既有口径（partner.id = customer.id 且 is_customer = 1，
// 沿 merged_into 折到保留档案，与 find_partner_for_archive 一致）；有值不动，
// 无 partner 档案与 T: 文本单位（customer_id = 0）一律保持 0，不按名称硬匹配。
// 本迁移不改结构、不动其它表，可单独回退：回填前已有 0 行无法与回填行区分，
// 因此以 server 启动时的迁移前自动备份（backups/pre-v{旧版本}）恢复为准；
// 若只撤版本记录：DELETE FROM schema_migration WHERE version = 36; PRAGMA user_version = 35;

// v37：单据列表统一筛选与合计的索引。v1 的 idx_doc_header_type_date 只覆盖
// (doc_type, doc_date)，这里重建为 (doc_type, doc_date DESC, id DESC) 以匹配
// 「按类型 + 日期区间 + 倒序分页」；另加状态筛选索引，供「草稿 / 已审核 / 已反审核」
// 与类型组合使用。只改索引，不动表结构与数据。
// 回退：DROP INDEX idx_doc_header_type_status;
//       DROP INDEX idx_doc_header_type_date;
//       CREATE INDEX idx_doc_header_type_date ON doc_header(doc_type, doc_date);
//       DELETE FROM schema_migration WHERE version = 37; PRAGMA user_version = 36;

// v38：单据表头备注。六类业务单据共用一列，历史行一律空串，不回填。
// 长度上限与空值校验在 DocumentEngine 的 validate_document 里做（200 个字符），
// SQLite 侧的 NOT NULL DEFAULT '' 只兜底结构，不替代业务校验。
// 回退：ALTER TABLE doc_header DROP COLUMN remark;（SQLite 3.35+）
//       DELETE FROM schema_migration WHERE version = 38; PRAGMA user_version = 37;

// v39：单机版「本机免输」长期凭据。只存随机 token 的哈希与签发/到期时间，
// 不存原始口令或其派生值。与 app_session 独立：改口令不会顺带删除它，
// 需要用户在系统参数页显式「清除本机记忆」。
// 回退：DROP TABLE local_remember_token; DELETE FROM schema_migration WHERE version = 39;

// v40：放宽 stock_ledger 金额约束。v13 的 CHECK(amount_cents <> 0) 会误伤
// 合法的零金额流水：赠品/其他入库单价 0、零成本库存出库（移动加权成本为 0）、
// 盘盈行单价 0。新约束只拒绝数量与金额同时为 0 的无意义流水；
// 成本调整单 qty=0 且金额非 0 的流水保持合法。
// 回退：从迁移前备份恢复；若只撤版本记录：
// DELETE FROM schema_migration WHERE version = 40; PRAGMA user_version = 39;

std::string checksum_of(std::string_view sql) {
  std::uint64_t hash = 1469598103934665603ULL;
  for (const unsigned char ch : sql) {
    hash ^= ch;
    hash *= 1099511628211ULL;
  }
  char buffer[17];
  std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
  return std::string(buffer);
}

}  // namespace

const std::vector<Migration>& all_migrations() {
  static const std::vector<Migration> migrations = [] {
    std::vector<Migration> out;
    out.reserve(std::size(kEmbeddedMigrations));
    for (const EmbeddedMigration& item : kEmbeddedMigrations) {
      out.push_back(Migration{item.version, item.name, item.sql});
    }
    return out;
  }();
  return migrations;
}

std::string_view partner_id_backfill_sql() {
  for (const EmbeddedMigration& item : kEmbeddedMigrations) {
    if (item.version == 36) {
      return item.sql;
    }
  }
  return {};
}

namespace {

// 全新库的基线脚本：把发布过的迁移按顺序拼接后一次执行。
// 空库没有历史数据需要回填，逐版执行与一次执行得到的结构完全一致，
// 区别只在写事务次数（每次提交都要落盘）。
std::string baseline_sql(int target_version) {
  std::string sql;
  for (const Migration& migration : all_migrations()) {
    if (migration.version > target_version) {
      break;
    }
    sql += migration.sql;
    sql += '\n';
  }
  return sql;
}

// 是否已有业务表：用于区分「全新库」与「早期版本创建、尚无迁移记录的库」。
bool has_user_schema(Db& db) {
  bool found = false;
  db.read([&](Conn& conn) {
    Stmt stmt(conn, "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'warehouse';");
    found = stmt.step();
  });
  return found;
}

void insert_migration_record(Conn& conn, const Migration& migration,
                             const std::string& checksum) {
  Stmt record(conn,
              "INSERT INTO schema_migration (version, name, checksum, applied_at)"
              " VALUES (?, ?, ?, ?);");
  record.bind(1, static_cast<std::int64_t>(migration.version))
      .bind(2, migration.name)
      .bind(3, checksum)
      .bind(4, now_text())
      .run();
}

void rollback_quietly(Conn& conn) {
  try {
    exec_sql(conn, "ROLLBACK;");
  } catch (...) {
  }
}

// 全新库基线：单事务建到指定版本并登记全部版本记录。
void run_baseline(Db& db, int latest) {
  const std::string sql = baseline_sql(latest);
  db.write_raw([&](Conn& conn) {
    exec_sql(conn, "BEGIN IMMEDIATE;");
    try {
      exec_sql(conn, sql);
      for (const Migration& migration : all_migrations()) {
        if (migration.version > latest) {
          break;
        }
        insert_migration_record(conn, migration, checksum_of(migration.sql));
      }
      exec_sql(conn, "PRAGMA user_version = " + std::to_string(latest) + ";");
      exec_sql(conn, "COMMIT;");
    } catch (...) {
      rollback_quietly(conn);
      throw;
    }
  });
}

// 逐版执行一个迁移，并沿用 v13 前零金额流水的 ignore_check_constraints 抑制窗口。
void apply_migration(Db& db, const Migration& migration, const std::string& checksum,
                     bool& ledger_check_suppressed) {
  db.write_raw([&](Conn& conn) {
    exec_sql(conn, "BEGIN IMMEDIATE;");
    try {
      if (migration.version == 13 && !ledger_check_suppressed) {
        Stmt probe(conn, "SELECT 1 FROM stock_ledger WHERE amount_cents = 0 LIMIT 1;");
        if (probe.step()) {
          exec_sql(conn, "PRAGMA ignore_check_constraints = ON;");
          ledger_check_suppressed = true;
        }
      }
      exec_sql(conn, migration.sql);
      insert_migration_record(conn, migration, checksum);
      exec_sql(conn, "PRAGMA user_version = " + std::to_string(migration.version) + ";");
      if (migration.version == 40 && ledger_check_suppressed) {
        exec_sql(conn, "PRAGMA ignore_check_constraints = OFF;");
        ledger_check_suppressed = false;
      }
      exec_sql(conn, "COMMIT;");
    } catch (...) {
      if (ledger_check_suppressed) {
        try {
          exec_sql(conn, "PRAGMA ignore_check_constraints = OFF;");
        } catch (...) {
        }
        ledger_check_suppressed = false;
      }
      rollback_quietly(conn);
      throw;
    }
  });
}

void seed_default_fund_account(Db& db) {
  db.write_raw([&](Conn& conn) {
    exec_sql(conn,
             "INSERT OR IGNORE INTO fund_account"
             " (id, code, name, kind, account_no, bank_name, opening_cents,"
             "  sort_order, status, is_deleted, created_at, created_by,"
             "  updated_at, updated_by)"
             " VALUES (1, 'CASH', '现金', 'CASH', '', '', 0, 10, 1, 0,"
             "         datetime('now', 'localtime'), 'system',"
             "         datetime('now', 'localtime'), 'system');");
  });
}

void ensure_migration_table(Db& db) {
  db.write_raw([&](Conn& conn) {
    exec_sql(conn,
             "CREATE TABLE IF NOT EXISTS schema_migration ("
             "  version    INTEGER PRIMARY KEY,"
             "  name       TEXT NOT NULL,"
             "  checksum   TEXT NOT NULL,"
             "  applied_at TEXT NOT NULL"
             ");");
  });
}

std::map<int, std::string> load_applied(Db& db) {
  std::map<int, std::string> applied;
  db.read([&](Conn& conn) {
    Stmt stmt(conn, "SELECT version, checksum FROM schema_migration ORDER BY version;");
    while (stmt.step()) {
      applied[static_cast<int>(stmt.i64(0))] = stmt.text(1);
    }
  });
  return applied;
}

// 已应用的迁移返回 true；脚本被改动则直接拒绝（不同版本程序会写出不同库结构）。
bool skip_applied_migration(const Migration& migration,
                            const std::map<int, std::string>& applied,
                            std::string& checksum) {
  checksum = checksum_of(migration.sql);
  const auto existing = applied.find(migration.version);
  if (existing == applied.end()) {
    return false;
  }
  if (existing->second != checksum) {
    throw AppError("MIGRATION_CHECKSUM",
                   "迁移脚本 v" + std::to_string(migration.version) + " 的内容与数据库记录不一致");
  }
  return true;
}

// 程序降级打开更高版本库：旧代码不了解新结构，继续写入会破坏数据。
void ensure_not_too_new(int current_version, int target_version) {
  if (current_version > target_version) {
    throw AppError("DATABASE_TOO_NEW",
                   "数据库结构版本 v" + std::to_string(current_version) +
                       " 高于当前程序支持的 v" + std::to_string(target_version) +
                       "，请升级程序后再打开");
  }
}

}  // namespace

void migrate_to(Db& db, int target_version) {
  ensure_not_too_new(static_cast<int>(db.schema_version()), target_version);

  ensure_migration_table(db);
  std::map<int, std::string> applied = load_applied(db);

  // 全新库走基线：单事务建到最新版本并登记全部版本记录，避免 40 次写事务提交；
  // 老库（有业务表或已有版本记录）仍逐版升级，迁移前的探测与回填逻辑保持不变。
  const int latest = target_schema_version();
  bool baselined = false;
  if (applied.empty() && target_version >= latest && !has_user_schema(db)) {
    run_baseline(db, latest);
    baselined = true;
  }

  // v12 及更早的老库里，零金额流水是合法数据（旧 CHECK 只约束 qty <> 0），
  // 而 v13 重建 stock_ledger 时新增的 CHECK(amount_cents <> 0) 会让拷贝整批失败，
  // 升级被拦停。已发布脚本不允许修改，这里在 v13 执行前探测违例老流水：
  // 存在时打开 ignore_check_constraints，并保持到 v40 用放宽约束重建表后再关闭。
  // 必须跨步骤保持：违例行落在 v13 重建出的新表里，v15 还会按方向 UPDATE 盘点流水。
  bool ledger_check_suppressed = false;
  for (const Migration& migration : all_migrations()) {
    if (baselined || migration.version > target_version) {
      break;
    }
    std::string checksum;
    if (skip_applied_migration(migration, applied, checksum)) {
      continue;
    }
    apply_migration(db, migration, checksum, ledger_check_suppressed);
  }

  // 只有全新数据库才预置「现金」账户；升级库保持账户为空，由用户按实际情况建档，
  // 历史 settlement 一律 account_id=0，不把旧数据强行挂到现金上。
  // fund_account 是 v12 建的，只迁到低版本时不预置。
  if (applied.empty() && target_version >= 12) {
    seed_default_fund_account(db);
  }
}

void migrate(Db& db) {
  const int latest = target_schema_version();
  const int current = static_cast<int>(db.schema_version());
  if (current > latest) {
    throw AppError("DATABASE_TOO_NEW",
                   "数据库结构版本 v" + std::to_string(current) +
                       " 高于当前程序支持的 v" + std::to_string(latest) +
                       "，请升级程序后再打开");
  }
  migrate_to(db, std::numeric_limits<int>::max());
}

int target_schema_version() {
  const auto& migrations = all_migrations();
  return migrations.empty() ? 0 : migrations.back().version;
}

}  // namespace xiaotu
