#include "core_stage.h"

namespace xiaotu::test_core {

struct DocListContext {
  const fs::path& dir;
  fs::path list_dir = dir / "doc-list";
  xiaotu::Db ldb{list_dir / "app.db", 2};
  xiaotu::gen::ItemService list_items{ldb};
  xiaotu::gen::WarehouseService list_warehouses{ldb};
  xiaotu::gen::EmployeeService list_employees{ldb};
  xiaotu::DocumentEngine engine{ldb};
  xiaotu::gen::ItemRow list_item;
  std::int64_t list_warehouse = 0;
  xiaotu::gen::EmployeeRow zhang;
  xiaotu::gen::EmployeeRow li;
  xiaotu::DocumentEngine::Created jan;
  xiaotu::DocumentEngine::Created feb;
  xiaotu::DocumentEngine::Created mar;
  xiaotu::DocumentEngine::Created percent;
  xiaotu::DocumentEngine::Created underscore;
  xiaotu::DocumentEngine::Created draft;
  std::function<xiaotu::DocListPage(std::string,std::string,std::string,std::string,
                                    std::int64_t,std::int64_t,int,int)> query;
  static fs::path make_list_dir(const fs::path& root) {
    auto path = root / "doc-list";
    fs::create_directories(path);
    return path;
  }
  explicit DocListContext(const fs::path& root) : dir(root), list_dir(make_list_dir(root)) {}
};

void doc_list_initialize(DocListContext& c) {
  auto& ldb=c.ldb;
        xiaotu::migrate(ldb);
        check(ldb.schema_version() == 40, "列表筛选库应迁到 v40");
        // 幂等：每次启动都会跑 migrate，已应用的 v40 只能跳过。
        xiaotu::migrate(ldb);
        check(ldb.schema_version() == 40, "重复迁移应保持 v40，不重复建 token 表");
        ldb.read([&](xiaotu::Conn& conn) {
          bool has_type_date = false;
          bool has_type_status = false;
          // 注：读连接在迁移前已打开，先做一次普通查询让连接加载最新 schema；
          // 内嵌 SQLite 的 PRAGMA index_list 不会自己触发这次加载。
          {
            xiaotu::Stmt warmup(conn, "SELECT COUNT(*) FROM doc_header;");
            warmup.step();
          }
          xiaotu::Stmt indexes(conn, "PRAGMA index_list('doc_header');");
          while (indexes.step()) {
            const std::string name = indexes.text(1);
            if (name == "idx_doc_header_type_date") has_type_date = true;
            if (name == "idx_doc_header_type_status") has_type_status = true;
          }
          check(has_type_date && has_type_status,
                "v37 后 doc_header 应有类型+日期与类型+状态索引");
          // v38：备注列存在、NOT NULL、默认空串；老库升级后历史行不应出现 NULL。
          xiaotu::Stmt remark_col(
              conn,
              "SELECT type, \"notnull\", dflt_value FROM pragma_table_info('doc_header')"
              " WHERE name = 'remark';");
          check(remark_col.step() && remark_col.text(0) == "TEXT" && remark_col.i64(1) == 1 &&
                    remark_col.text(2) == "''",
                "v38 后 doc_header.remark 应为 TEXT NOT NULL DEFAULT ''");
          xiaotu::Stmt remark_null(conn, "SELECT COUNT(*) FROM doc_header WHERE remark IS NULL;");
          check(remark_null.step() && remark_null.i64(0) == 0,
                "v38 后历史单据备注应为空串而不是 NULL");
        });

        // 老数据默认空：按老列写入（不带 remark）的历史行应自动落空串。
        ldb.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt legacy(
              conn,
              "INSERT INTO doc_header (id, doc_no, doc_type, doc_date, warehouse_id, status,"
              " created_at)"
              " VALUES (?, 'OLD-REMARK-1', 'PUR_IN', '2026-01-01', 1, 'APPROVED',"
              " '2026-01-01 00:00:00');");
          legacy.bind(1, xiaotu::next_id()).run();
        });
        ldb.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt old(conn,
                           "SELECT remark FROM doc_header WHERE doc_no = 'OLD-REMARK-1';");
          check(old.step() && old.text(0).empty(), "按老列写入的历史行备注应为空串");
        });
}

void doc_list_seed(DocListContext& c) {
  auto& ldb=c.ldb; auto& list_items=c.list_items; auto& list_warehouses=c.list_warehouses;
  auto& list_employees=c.list_employees; auto& engine=c.engine;
  auto& list_item=c.list_item; auto& list_warehouse=c.list_warehouse;
  auto& zhang=c.zhang; auto& li=c.li; auto& mar=c.mar;
        c.list_item =
            list_items.create(xiaotu::gen::ItemRow{.code = "L001", .name = "列表商品"});
        c.list_warehouse = list_warehouses.list().at(0).id;
        c.zhang =
            list_employees.create(xiaotu::gen::EmployeeRow{.code = "L-E1", .name = "张三"});
        c.li =
            list_employees.create(xiaotu::gen::EmployeeRow{.code = "L-E2", .name = "李四"});

        const auto make_sale = [&](const std::string& date, const std::string& customer,
                                   std::int64_t salesperson_id, std::int64_t qty,
                                   std::int64_t price_cents, std::string remark = "") {
          xiaotu::DocInput sale;
          sale.doc_type = "SAL_OUT";
          sale.warehouse_id = list_warehouse;
          sale.doc_date = date;
          sale.partner = customer;
          sale.salesperson_id = salesperson_id;
          sale.remark = std::move(remark);
          sale.lines.push_back(
              xiaotu::DocLineInput{.item_id = list_item.id, .qty = q(qty),
                                   .price_cents = price_cents});
          return engine.save_and_approve(sale);
        };

        xiaotu::DocInput stock_in;
        stock_in.doc_type = "PUR_IN";
        stock_in.warehouse_id = list_warehouse;
        stock_in.doc_date = "2026-01-01";
        stock_in.partner = "列表供应商";
        stock_in.lines.push_back(
            xiaotu::DocLineInput{.item_id = list_item.id, .qty = q(100),
                                 .price_cents = 100});
        engine.save_and_approve(stock_in);

        c.jan = make_sale("2026-01-05", "客户甲", zhang.id, 2, 1234, "加急单");  // 2468
        c.feb = make_sale("2026-02-10", "客户乙", li.id, 1, 5000);    // 5000
        c.mar = make_sale("2026-03-01", "客户甲", zhang.id, 1, 800);  // 800
        engine.reverse(mar.id);
        c.percent = make_sale("2026-02-12", "折扣%客户", 0, 1, 900);  // 900
        c.underscore = make_sale("2026-02-13", "客户_特殊", 0, 1, 700);

        xiaotu::DocInput list_draft;
        list_draft.doc_type = "SAL_OUT";
        list_draft.warehouse_id = list_warehouse;
        list_draft.doc_date = "2026-02-11";
        list_draft.partner = "客户甲";
        list_draft.salesperson_id = zhang.id;
        list_draft.lines.push_back(
            xiaotu::DocLineInput{.item_id = list_item.id, .qty = q(1), .price_cents = 1500});
        c.draft = engine.save_draft(list_draft);
}

void doc_list_check_filters(DocListContext& c) {
  auto& query=c.query; auto& jan=c.jan;
        check(query("", "", "", "", 0, 0, 1, 20).total_count == 6,
              "SAL_OUT 共 6 张（含草稿与已反审核）");
        check(query("客户甲", "", "", "", 0, 0, 1, 20).total_count == 3,
              "关键字应匹配往来单位");
        check(query("张三", "", "", "", 0, 0, 1, 20).total_count == 3,
              "关键字应匹配业务员名称快照");
        check(query("加急", "", "", "", 0, 0, 1, 20).total_count == 1,
              "关键字应命中表头备注");
        check(query("加急", "", "", "", 0, 0, 1, 20).rows.at(0).remark == "加急单",
              "列表行应带回表头备注");
        check(query("客户", "2026-02-01", "2026-02-28", "", 0, 0, 1, 20).total_count == 4,
              "日期闭区间内命中四张客户名称含「客户」的销售单");
        check(query(jan.doc_no, "", "", "", 0, 0, 1, 20).total_count == 1,
              "关键字应能按完整单号精确命中");
        check(query("", "2026-02-01", "2026-03-31", "", 0, 0, 1, 20).total_count == 5,
              "日期闭区间应包含 2 月与 3 月的五张单据");
        check(query("", "", "", "draft", 0, 0, 1, 20).total_count == 1,
              "draft 应只返回草稿");
        check(query("", "", "", "approved", 0, 0, 1, 20).total_count == 4,
              "approved 应只返回已审核未反审核的单据");
        check(query("", "", "", "reversed", 0, 0, 1, 20).total_count == 1,
              "reversed 应映射到 VOIDED");
        check(query("", "", "", "all", 0, 0, 1, 20).total_count == 6,
              "status=all 应不过滤");
        check(query("", "", "", "", 2000, 3000, 1, 20).total_count == 1,
              "金额闭区间应只命中 2468 分的单据");
        check(query("客户甲", "2026-02-01", "2026-02-28", "draft", 1000, 2000, 1, 20)
                      .total_count == 1,
              "组合条件应同时生效");
        // LIKE 特殊字符按字面匹配，不能退化成全表匹配。
        check(query("%", "", "", "", 0, 0, 1, 20).total_count == 1,
              "关键字 % 应只匹配名称里真的含 % 的单据");
        check(query("_", "", "", "", 0, 0, 1, 20).total_count == 1,
              "关键字 _ 应只匹配名称里真的含 _ 的单据");
}

void doc_list_check_pagination(DocListContext& c) {
  auto& query=c.query; auto& draft=c.draft; auto& feb=c.feb; auto& jan=c.jan;
  auto& percent=c.percent; auto& underscore=c.underscore;
        const auto first_page = query("", "", "", "", 0, 0, 1, 2);
        const auto second_page = query("", "", "", "", 0, 0, 2, 2);
        const auto third_page = query("", "", "", "", 0, 0, 3, 2);
        check(first_page.rows.size() == 2 && second_page.rows.size() == 2 &&
                  third_page.rows.size() == 2,
              "page_size=2 时每页应为 2 行");
        check(first_page.total_count == 6 && second_page.total_count == 6 &&
                  third_page.total_count == 6,
              "total_count 不应随 offset 变化");
        check(first_page.total_amount_cents == 2468 + 5000 + 800 + 900 + 700 + 1500,
              "合计金额应为筛选结果逐行之和");
        check(first_page.total_amount_cents == second_page.total_amount_cents &&
                  second_page.total_amount_cents == third_page.total_amount_cents,
              "合计金额不应随分页变化");
        bool descending = first_page.rows.at(0).id > first_page.rows.at(1).id &&
                          second_page.rows.at(0).id > second_page.rows.at(1).id;
        check(descending, "分页按 id 倒序输出");
        check(query("", "2026-02-01", "2026-02-28", "", 0, 0, 1, 1000).page_size == 100,
              "page_size 超过 100 应截断为 100");
        check(query("", "", "", "", 0, 0, 0, 0).page == 1 &&
                  query("", "", "", "", 0, 0, 0, 0).page_size == 20,
              "page/page_size 非法值应回到 1 / 20");
        check(draft.id > 0 && feb.id > jan.id && percent.id > 0 && underscore.id > 0,
              "测试单据应全部落库");
        (void)percent;
        (void)underscore;
}

void stage_document_list(const fs::path& dir) {
  DocListContext c(dir);
  doc_list_initialize(c);
  doc_list_seed(c);
  // query 保留原参数顺序与默认值。
  c.query = [&c](std::string keyword, std::string from, std::string to,
                 std::string status, std::int64_t min_cents,
                 std::int64_t max_cents, int page, int page_size) {
    return c.engine.list_page(xiaotu::DocListQuery{
        .doc_type = "SAL_OUT", .keyword = std::move(keyword), .date_from = std::move(from),
        .date_to = std::move(to), .status = std::move(status),
        .amount_min_cents = min_cents, .amount_max_cents = max_cents,
        .page = page, .page_size = page_size});
  };
  doc_list_check_filters(c);
  doc_list_check_pagination(c);
}

}  // namespace xiaotu::test_core
