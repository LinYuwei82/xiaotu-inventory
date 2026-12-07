#include "api_test_support.h"

namespace xiaotu::test_api {

static void seed_list_documents(xiaotu::Db& db, std::int64_t item_id) {
  xiaotu::DocumentEngine engine(db);
  engine.save_and_approve(xiaotu::DocInput{
      .doc_type = "PUR_IN", .warehouse_id = 1, .doc_date = "2026-01-05",
      .partner = "列表供应商",
      .lines = {xiaotu::DocLineInput{.item_id = item_id, .qty = xiaotu::qty_from_int(2),
                                     .price_cents = 1234}}});
  engine.save_and_approve(xiaotu::DocInput{
      .doc_type = "PUR_IN", .warehouse_id = 1, .doc_date = "2026-02-10",
      .partner = "列表供应商",
      .lines = {xiaotu::DocLineInput{.item_id = item_id, .qty = xiaotu::qty_from_int(1),
                                     .price_cents = 5000}}});
  engine.save_draft(xiaotu::DocInput{
      .doc_type = "PUR_IN", .warehouse_id = 1, .doc_date = "2026-02-11",
      .partner = "列表供应商",
      .lines = {xiaotu::DocLineInput{.item_id = item_id, .qty = xiaotu::qty_from_int(1),
                                     .price_cents = 1500}}});
}

static void check_legacy_and_paging(httplib::Client& client) {
  const auto legacy = client.Get("/api/documents?doc_type=PUR_IN");
  check(legacy && legacy->status == 200, "无筛选参数时应返回 200");
  if (legacy) {
    const auto body = nlohmann::json::parse(legacy->body);
    check(body.is_array() && body.size() == 3,
          "无新参数时应保持数组响应且包含三张采购入库单");
  }
  const auto paged = client.Get("/api/documents?doc_type=PUR_IN&page_size=2");
  check(paged && paged->status == 200, "带 page_size 应返回 200");
  if (!paged) return;
  const auto body = nlohmann::json::parse(paged->body);
  check(body.is_object() && body.contains("rows"), "带 page_size 应返回对象");
  check(body["rows"].size() == 2, "page_size=2 应只返回两行");
  check(body.value("total_count", 0LL) == 3, "total_count 应为筛选后的总数");
  check(body.value("total_amount_cents", 0LL) == 2468 + 5000 + 1500,
        "total_amount_cents 应为筛选结果逐行之和");
  check(body.value("page", 0) == 1 && body.value("page_size", 0) == 2,
        "应回传当前页码与每页条数");
}

static void check_second_and_explicit_page(httplib::Client& client) {
  const auto second = client.Get("/api/documents?doc_type=PUR_IN&page=2&page_size=2");
  if (second) {
    const auto body = nlohmann::json::parse(second->body);
    check(body["rows"].size() == 1 && body.value("total_count", 0LL) == 3,
          "第二页应只返回一行且 total_count 不变");
  }
  const auto page_api = client.Get("/api/documents/page?doc_type=PUR_IN&page_size=2");
  check(page_api && page_api->status == 200, "显式分页入口应返回 200");
  if (page_api) {
    const auto body = nlohmann::json::parse(page_api->body);
    check(body.is_object() && body["rows"].size() == 2,
          "显式分页入口应始终返回对象且按 page_size 截断");
    check(body.value("total_count", 0LL) == 3, "显式分页入口的 total_count 应一致");
  }
  const auto default_size = client.Get("/api/documents/page?doc_type=PUR_IN");
  if (default_size) {
    const auto body = nlohmann::json::parse(default_size->body);
    check(body.is_object() && body["rows"].size() == 3,
          "显式分页入口不带分页参数时也应返回对象");
  }
}

static void check_status_date_and_amount_filters(httplib::Client& client) {
  const auto drafts = client.Get("/api/documents?doc_type=PUR_IN&status=draft");
  if (drafts) {
    const auto body = nlohmann::json::parse(drafts->body);
    check(body.value("total_count", 0LL) == 1 && body["rows"].size() == 1 &&
              body["rows"][0].value("status", "") == "DRAFT",
          "status=draft 应只返回草稿");
  }
  const auto combined = client.Get(
      "/api/documents?doc_type=PUR_IN&status=approved&date_from=2026-02-01"
      "&date_to=2026-02-28");
  if (combined) {
    const auto body = nlohmann::json::parse(combined->body);
    check(body.value("total_count", 0LL) == 1 &&
              body.value("total_amount_cents", 0LL) == 5000,
          "日期与状态组合应只命中 2 月已审核单据");
  }
  const auto amount = client.Get(
      "/api/documents?doc_type=PUR_IN&amount_min=20.00&amount_max=50.00");
  if (amount) {
    const auto body = nlohmann::json::parse(amount->body);
    check(body.value("total_count", 0LL) == 2 &&
              body.value("total_amount_cents", 0LL) == 2468 + 5000,
          "金额按元接收并换算成分，闭区间应命中两张单据");
  }
  const auto bad_status = client.Get("/api/documents?doc_type=PUR_IN&status=ghost");
  check(bad_status && bad_status->status == 400, "未知状态筛选应明确拒绝");
}

void stage_document_list(ApiContext& api, ApiState& state) {
  // 不带新参数仍返回数组；带 page_size/status/金额/日期时返回分页对象。
  seed_list_documents(api.db, state.item_body.value("id", 0LL));
  auto& client = *api.client;
  check_legacy_and_paging(client);
  check_second_and_explicit_page(client);
  check_status_date_and_amount_filters(client);
}

}  // namespace xiaotu::test_api
