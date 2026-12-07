#include "api_test_support.h"

namespace xiaotu::test_api {

static void seed_stream_document(xiaotu::Db& db, std::int64_t item_id) {
  xiaotu::DocumentEngine engine(db);
  xiaotu::DocInput input;
  input.doc_type = "OTH_IN";
  input.warehouse_id = 1;
  input.doc_date = xiaotu::today_text();
  input.partner = "冒烟期初";
  input.lines.push_back(xiaotu::DocLineInput{.item_id = item_id,
                                              .qty = xiaotu::qty_from_int(5),
                                              .price_cents = 1000});
  engine.save_and_approve(input);
}

static void check_ledger_csv(httplib::Client& client) {
  const auto csv = client.Get("/api/reports/stock-ledger?format=csv&limit=1");
  check(csv && csv->status == 200 &&
            csv->get_header_value("Content-Type").rfind("text/csv", 0) == 0,
        "库存流水流式 CSV 应返回 200");
  if (!csv) return;
  check(csv->body.rfind("\xEF\xBB\xBF", 0) == 0, "CSV 应带 UTF-8 BOM");
  check(csv->body.find("100000") == std::string::npos,
        "流式导出不应再出现 100000 行上限提示");
  check(csv->body.find("其他入库") != std::string::npos,
        "库存流水 CSV 应包含导出期间的流水行");
  check(csv->body.find("合计") != std::string::npos, "CSV 应包含合计行");
}

static void check_ledger_xlsx(httplib::Client& client) {
  const auto xlsx = client.Get("/api/reports/stock-ledger?format=xlsx");
  check(xlsx && xlsx->status == 200 &&
            xlsx->get_header_value("Content-Type").find("spreadsheetml") != std::string::npos,
        "库存流水流式 XLSX 应返回 200");
  if (!xlsx) return;
  const auto table = xiaotu::read_first_sheet(xlsx->body);
  check(!table.rows.empty(), "XLSX 应包含表头与数据行");
  bool has_header = false;
  bool has_total = false;
  for (const auto& row : table.rows) {
    if (!row.cells.empty() && row.cells[0] == "时间") has_header = true;
    if (!row.cells.empty() && row.cells[0] == "合计") has_total = true;
  }
  check(has_header && has_total, "XLSX 应包含表头与合计行");
}

void stage_export_stream(ApiContext& api, ApiState& state) {
  // 不再有 100000 行截断，导出忽略分页参数并按全量输出。
  seed_stream_document(api.db, state.item_body.value("id", 0LL));
  auto& client = *api.client;
  check_ledger_csv(client);
  check_ledger_xlsx(client);
  const auto purchase = client.Get("/api/reports/purchase-detail?format=csv");
  check(purchase && purchase->status == 200 && purchase->body.find("采购明细") != std::string::npos,
        "采购明细导出应走流式且包含标题");
  const auto sales = client.Get("/api/reports/sales-detail?format=csv");
  check(sales && sales->status == 200 && sales->body.find("销售明细") != std::string::npos,
        "销售明细导出应走流式且包含标题");
}

}  // namespace xiaotu::test_api
