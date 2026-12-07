#include "core_stage.h"

namespace xiaotu::test_core {

struct ConcurrencyContext {
  MainFixture& f;
  xiaotu::gen::ItemRow concurrent;
  xiaotu::gen::ItemRow reverse_item;
  xiaotu::DocumentEngine::Created reverse_doc;
  std::vector<std::int64_t> draft_ids;
  std::latch start{1};
  std::latch reverse_start{1};
  std::atomic<int> approved{0};
  std::atomic<int> insufficient_count{0};
  std::atomic<int> unexpected{0};
  std::atomic<int> reversed{0};
  std::atomic<int> reverse_rejected{0};
  std::atomic<int> reverse_unexpected{0};
  std::vector<std::thread> threads;
  std::vector<std::thread> reverse_threads;
  explicit ConcurrencyContext(MainFixture& fixture) : f(fixture) {}
};

static void prepare_approvals(ConcurrencyContext& c) {
  auto& f = c.f;
  auto& items = f.items;
  auto& documents = f.documents;
  auto& warehouse_list = f.warehouse_list;
  c.concurrent = items.create(xiaotu::gen::ItemRow{.code = "CC1", .name = "并发商品"});
  f.make_doc("PUR_IN", c.concurrent.id, q(10), 100);
  for (int index = 0; index < 8; ++index) {
    xiaotu::DocInput draft;
    draft.doc_type = "SAL_OUT";
    draft.warehouse_id = warehouse_list.at(0).id;
    draft.doc_date = kToday;
    draft.lines.push_back(xiaotu::DocLineInput{.item_id = c.concurrent.id,
                                               .qty = q(3), .price_cents = 500});
    c.draft_ids.push_back(documents.save_draft(draft).id);
  }
}

static void run_approvals(ConcurrencyContext& c) {
  auto& documents = c.f.documents;
  c.threads.reserve(c.draft_ids.size());
  for (const std::int64_t doc_id : c.draft_ids) {
    c.threads.emplace_back([&c, doc_id]() {
      c.start.wait();
      try {
        c.f.documents.approve(doc_id);
        ++c.approved;
      } catch (const xiaotu::AppError& error) {
        if (error.code() == "STOCK_INSUFFICIENT") {
          ++c.insufficient_count;
        } else {
          ++c.unexpected;
        }
      }
    });
  }
  c.start.count_down();
  for (auto& thread : c.threads) thread.join();
}

static void check_approval_results(ConcurrencyContext& c) {
  auto& f = c.f;
  auto& db = f.db;
  auto& documents = f.documents;
  auto& stock = f.stock;
  check(c.approved.load() == 3, "并发审核应恰好成功 3 张（库存 10 / 每张 3）");
  check(c.insufficient_count.load() == 5, "其余 5 张应因库存不足被拒绝");
  check(c.unexpected.load() == 0, "并发审核不应出现其他错误");
  const auto balance = f.balance_of(c.concurrent.id);
  check(balance.qty == q(1), "并发审核后库存应为 1，不能为负");
  check(balance.amount_cents == 100, "并发审核后结存金额应为 100 分");
  check(stock.ledger(c.concurrent.id).size() == 4,
        "并发审核后应只有 1 条入库与 3 条出库流水");
  int approved_docs = 0;
  int draft_docs = 0;
  std::int64_t draft_entries = 0;
  for (const auto doc_id : c.draft_ids) {
    const auto detail = documents.detail(doc_id);
    if (detail.status == "APPROVED") {
      ++approved_docs;
    } else if (detail.status == "DRAFT") {
      ++draft_docs;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn, "SELECT COUNT(*) FROM ar_ap_entry WHERE doc_id = ?;");
        stmt.bind(1, doc_id);
        if (stmt.step()) draft_entries += stmt.i64(0);
      });
    }
  }
  check(approved_docs == 3 && draft_docs == 5,
        "并发后应保留 3 张已审核、5 张未动的草稿");
  check(draft_entries == 0, "被拒绝的草稿不应留下应收记录");
}

static void prepare_reverse(ConcurrencyContext& c) {
  auto& f = c.f;
  auto& items = f.items;
  auto& documents = f.documents;
  c.reverse_item = items.create(xiaotu::gen::ItemRow{.code = "CC2", .name = "并发反审核商品"});
  f.make_doc("PUR_IN", c.reverse_item.id, q(10), 100);
  xiaotu::DocInput sale;
  sale.doc_type = "SAL_OUT";
  sale.warehouse_id = f.warehouse_list.at(0).id;
  sale.doc_date = kToday;
  sale.lines.push_back(xiaotu::DocLineInput{.item_id = c.reverse_item.id,
                                             .qty = q(4), .price_cents = 500});
  c.reverse_doc = documents.save_and_approve(sale);
  check(f.balance_of(c.reverse_item.id).qty == q(6), "反审核前库存应为 6");
}

static void run_and_check_reverse(ConcurrencyContext& c) {
  auto& f = c.f;
  auto& documents = f.documents;
  c.reverse_threads.reserve(8);
  for (int index = 0; index < 8; ++index) {
    c.reverse_threads.emplace_back([&c]() {
      c.reverse_start.wait();
      try {
        c.f.documents.reverse(c.reverse_doc.id);
        ++c.reversed;
      } catch (const xiaotu::AppError& error) {
        if (error.code() == "INVALID_STATUS") {
          ++c.reverse_rejected;
        } else {
          ++c.reverse_unexpected;
        }
      }
    });
  }
  c.reverse_start.count_down();
  for (auto& thread : c.reverse_threads) thread.join();
  check(c.reversed.load() == 1, "并发反审核应只有一次成功");
  check(c.reverse_rejected.load() == 7, "其余 7 次应因单据已作废被拒绝");
  check(c.reverse_unexpected.load() == 0, "并发反审核不应出现其他错误");
  const auto balance = f.balance_of(c.reverse_item.id);
  check(balance.qty == q(10) && balance.amount_cents == 1000,
        "并发反审核后库存应只回滚一次");
  check(f.stock.ledger(c.reverse_item.id).size() == 3,
        "并发反审核后应只有 1 条入库、1 条出库与 1 条 REVERSE");
}

static void check_reverse_finance(ConcurrencyContext& c) {
  std::int64_t entries = 0;
  std::string status;
  c.f.db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(conn,
                      "SELECT COUNT(*), COALESCE(MAX(status), '') FROM ar_ap_entry"
                      " WHERE doc_id = ?;");
    stmt.bind(1, c.reverse_doc.id);
    if (stmt.step()) {
      entries = stmt.i64(0);
      status = stmt.text(1);
    }
  });
  check(entries == 1 && status == "VOIDED",
        "并发反审核后应收应只有一条且为 VOIDED");
}

void stage_concurrency(MainFixture& f, SharedState&) {
  ConcurrencyContext c(f);
  prepare_approvals(c);
  run_approvals(c);
  check_approval_results(c);
  prepare_reverse(c);
  run_and_check_reverse(c);
  check_reverse_finance(c);
}

}  // namespace xiaotu::test_core
