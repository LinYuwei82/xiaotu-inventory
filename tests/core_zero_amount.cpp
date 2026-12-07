#include "core_stage.h"

namespace xiaotu::test_core {

struct ZeroAmountContext {
  fs::path dir;
  xiaotu::Db db{dir / "app.db", 2};
  xiaotu::gen::ItemService items{db};
  xiaotu::DocumentEngine documents{db};
  xiaotu::gen::ItemRow gift;
  std::int64_t warehouse = 0;
  explicit ZeroAmountContext(const fs::path& root) : dir(root / "zero-amount") {
    fs::create_directories(dir);
  }
};

static void approve_zero_cost_documents(ZeroAmountContext& c) {
  xiaotu::migrate(c.db);
  check(c.db.schema_version() == 40, "零金额库应迁到 v40");
  xiaotu::gen::WarehouseService warehouses(c.db);
  c.gift = c.items.create(xiaotu::gen::ItemRow{.code = "Z001", .name = "赠品"});
  c.warehouse = warehouses.list().at(0).id;
  xiaotu::DocInput gift_in;
  gift_in.doc_type = "OTH_IN";
  gift_in.biz_category = "GIFT";
  gift_in.warehouse_id = c.warehouse;
  gift_in.lines.push_back(xiaotu::DocLineInput{.item_id = c.gift.id,
                                                .qty = q(3), .price_cents = 0});
  check(c.documents.save_and_approve(gift_in).id > 0, "单价 0 的赠品入库应能审核");
  xiaotu::DocInput sale;
  sale.doc_type = "SAL_OUT";
  sale.warehouse_id = c.warehouse;
  sale.partner = "散客";
  sale.lines.push_back(xiaotu::DocLineInput{.item_id = c.gift.id,
                                            .qty = q(1), .price_cents = 500});
  check(c.documents.save_and_approve(sale).id > 0, "零成本库存的销售出库应能审核");
  c.db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt ledger(conn,
                        "SELECT COUNT(*) FROM stock_ledger WHERE amount_cents = 0"
                        " AND qty <> 0;");
    check(ledger.step() && ledger.i64(0) >= 2,
          "赠品入库与零成本出库都应留下零金额数量流水");
  });
}

static void check_zero_amount_constraints(ZeroAmountContext& c) {
  bool all_zero_rejected = false;
  c.db.write([&](xiaotu::Conn& conn) {
    xiaotu::Stmt bad(conn,
                     "INSERT INTO stock_ledger (id, doc_id, doc_line_id, biz_type,"
                     " biz_time, warehouse_id, item_id, qty, amount_cents, created_at)"
                     " VALUES (?, 0, ?, 'CST_ADJ', '2026-01-01 00:00:00', ?, ?, 0, 0,"
                     " '2026-01-01 00:00:00');");
    bad.bind(1, xiaotu::next_id()).bind(2, xiaotu::next_id())
        .bind(3, c.warehouse).bind(4, c.gift.id);
    try { bad.run(); } catch (const xiaotu::AppError&) { all_zero_rejected = true; }
  });
  check(all_zero_rejected, "数量与金额同时为 0 的流水应被拒绝");
  c.db.write([&](xiaotu::Conn& conn) {
    xiaotu::Stmt ok(conn,
                    "INSERT INTO stock_ledger (id, doc_id, doc_line_id, biz_type,"
                    " biz_time, warehouse_id, item_id, qty, amount_cents, created_at)"
                    " VALUES (?, 0, ?, 'CST_ADJ', '2026-01-01 00:00:00', ?, ?, 0, 5,"
                    " '2026-01-01 00:00:00');");
    ok.bind(1, xiaotu::next_id()).bind(2, xiaotu::next_id())
        .bind(3, c.warehouse).bind(4, c.gift.id).run();
  });
  c.db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt kept(conn,
                      "SELECT COUNT(*) FROM stock_ledger WHERE qty = 0 AND amount_cents = 5;");
    check(kept.step() && kept.i64(0) == 1, "成本调整式零数量非零金额流水应保留");
  });
}

void stage_zero_amount(const fs::path& dir) {
  ZeroAmountContext c(dir);
  approve_zero_cost_documents(c);
  check_zero_amount_constraints(c);
}

}  // namespace xiaotu::test_core
