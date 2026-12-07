#include "api_test_support.h"

namespace xiaotu::test_api {

static void check_item_and_primary_barcode(ApiContext& api, ApiState& state) {
  auto& client = *api.client;
  const auto created = client.Post(
      "/api/items", R"({"code":"SMOKE1","name":"冒烟商品","unit_id":1})", "application/json");
  check(created && created->status == 200, "创建商品应成功");
  state.item_body = created ? nlohmann::json::parse(created->body)
                            : nlohmann::json::object();
  const auto& item = state.item_body;
  check(item.value("id", 0LL) > 0 && item.value("code", "") == "SMOKE1",
        "创建商品应返回 id 与编码");
  const auto listed = client.Get("/api/items?q=SMOKE1");
  check(listed && listed->status == 200, "按关键字查询商品应返回 200");
  if (listed) {
    const auto rows = nlohmann::json::parse(listed->body);
    check(rows.is_array() && rows.size() == 1, "按关键字查询应命中一条商品");
  }
}

static void check_saved_and_scanned_barcodes(httplib::Client& client,
                                             const std::string& path) {
  const auto saved = client.Put(path, R"({"barcodes":["6900000000012","6900000000029"]})",
                                "application/json");
  check(saved && saved->status == 200, "保存多个条码应返回 200");
  if (saved) {
    const auto codes = nlohmann::json::parse(saved->body)["barcodes"];
    check(codes.size() == 2 && codes[0].value("primary", false) &&
              codes[0].value("barcode", "") == "6900000000012",
          "第一个条码应为主码");
  }
  const auto scanned = client.Get("/api/items?barcode=6900000000029");
  check(scanned && scanned->status == 200, "按备用码扫码应返回 200");
  if (scanned) {
    const auto rows = nlohmann::json::parse(scanned->body);
    check(rows.is_array() && rows.size() == 1 && rows[0].value("code", "") == "SMOKE1",
          "按备用码扫码应命中同一商品");
  }
  const auto listed = client.Get("/api/items?q=SMOKE1");
  if (listed) {
    const auto rows = nlohmann::json::parse(listed->body);
    check(rows.size() == 1 && rows[0]["barcodes"].size() == 2,
          "列表应回传主码与备用码");
  }
}

static void check_barcode_conflicts(httplib::Client& client, const std::string& path) {
  const auto created = client.Post(
      "/api/items", R"({"code":"SMOKE2","name":"冒烟商品二","unit_id":1})", "application/json");
  const auto item2 = created ? nlohmann::json::parse(created->body) : nlohmann::json::object();
  const auto conflict = client.Put(
      "/api/items/" + std::to_string(item2.value("id", 0LL)) + "/barcodes",
      R"({"barcodes":["6900000000012"]})", "application/json");
  check(conflict && conflict->status != 200 &&
            conflict->body.find("条码已被商品") != std::string::npos,
        "与其他商品条码冲突应被拒绝");
  const auto duplicated = client.Put(
      path, R"({"barcodes":["6900000000036","6900000000036"]})", "application/json");
  check(duplicated && duplicated->status != 200 &&
            duplicated->body.find("条码重复") != std::string::npos,
        "同一商品重复条码应被拒绝");
}

void stage_items_barcodes(ApiContext& api, ApiState& state) {
  check_item_and_primary_barcode(api, state);
  const auto item_id = state.item_body.value("id", 0LL);
  const std::string path = "/api/items/" + std::to_string(item_id) + "/barcodes";
  check_saved_and_scanned_barcodes(*api.client, path);
  check_barcode_conflicts(*api.client, path);
}

}  // namespace xiaotu::test_api
