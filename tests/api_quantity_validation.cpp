#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_quantity_validation(ApiContext& api, ApiState& state) {
  auto& client = *api.client;
  const auto& item_body = state.item_body;
  // 整数形态的数量也要受 100 万单位上限约束：否则 qty*price 溢出会写出错误金额。
  {
    nlohmann::json huge{
        {"doc_type", "PUR_IN"},
        {"warehouse_id", 1},
        {"doc_date", "2026-03-05"},
        {"partner", "溢出供应商"},
        {"save_as_draft", true},
        {"lines", nlohmann::json::array({{{"item_id", item_body.value("id", 0LL)},
                                          {"qty", 100000000000000LL},
                                          {"price_cents", 999999999999LL}}})},
    };
    const auto created = client.Post("/api/documents", huge.dump(), "application/json");
    check(created && created->status == 400, "整数数量超出上限应被拒绝");
  }

}

}  // namespace xiaotu::test_api
