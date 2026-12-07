#include "api_test_support.h"

namespace xiaotu::test_api {

static nlohmann::json make_remark_doc(std::int64_t item_id) {
  return {
      {"doc_type", "PUR_IN"}, {"warehouse_id", 1}, {"doc_date", "2026-03-05"},
      {"partner", "备注供应商"}, {"remark", "加急 URGENT-7788"},
      {"save_as_draft", true},
      {"lines", nlohmann::json::array({{{"item_id", item_id}, {"qty", 1},
                                        {"price_cents", 100}}})},
  };
}

static void check_remark_read_paths(httplib::Client& client, const std::string& path,
                                    std::int64_t id) {
  const auto detail = client.Get(path);
  check(detail && detail->status == 200 &&
            nlohmann::json::parse(detail->body).value("remark", "") == "加急 URGENT-7788",
        "单据详情应带回表头备注");
  const auto legacy = client.Get("/api/documents?doc_type=PUR_IN");
  if (legacy) {
    bool found = false;
    for (const auto& row : nlohmann::json::parse(legacy->body)) {
      if (row.value("id", 0LL) == id) found = row.value("remark", "") == "加急 URGENT-7788";
    }
    check(found, "旧数组响应的列表行也应带表头备注");
  }
  const auto search = client.Get("/api/documents?doc_type=PUR_IN&keyword=URGENT-7788");
  if (!search) return;
  const auto body = nlohmann::json::parse(search->body);
  check(body.value("total_count", 0LL) == 1 && body["rows"].size() == 1 &&
            body["rows"][0].value("remark", "") == "加急 URGENT-7788",
        "关键字应能命中表头备注");
}

static void check_remark_exports(httplib::Client& client, const std::string& path) {
  const auto csv = client.Get(path + "/export");
  check(csv && csv->status == 200 && csv->body.find("备注,加急 URGENT-7788") != std::string::npos,
        "CSV 导出应带备注列与内容");
  const auto xlsx = client.Get(path + "/export?format=xlsx");
  check(xlsx && xlsx->status == 200 && xlsx->body.rfind("PK", 0) == 0,
        "XLSX 导出应正常生成");
}

void stage_document_remarks(ApiContext& api, ApiState& state) {
  auto& client = *api.client;
  const auto item_id = state.item_body.value("id", 0LL);
  auto doc = make_remark_doc(item_id);
  const auto created = client.Post("/api/documents", doc.dump(), "application/json");
  check(created && created->status == 200, "带备注的草稿应创建成功");
  const auto id = created ? nlohmann::json::parse(created->body).value("id", 0LL) : 0;
  check(id > 0, "带备注的草稿应返回 id");
  const std::string path = "/api/documents/" + std::to_string(id);
  const auto bad_version = client.Post(path + "/reverse?version=abc", "{}", "application/json");
  check(bad_version && bad_version->status == 400 &&
            bad_version->body.find("stoll") == std::string::npos,
        "非法 version 应返回 400 且不回显内部异常文本");
  check_remark_read_paths(client, path, id);
  check_remark_exports(client, path);
  doc["remark"] = std::string(201, 'x');
  const auto too_long = client.Post("/api/documents", doc.dump(), "application/json");
  check(too_long && too_long->status == 400 &&
            nlohmann::json::parse(too_long->body).value("code", "") == "INVALID_INPUT",
        "超过 200 个字符的备注应返回 INVALID_INPUT");
}

}  // namespace xiaotu::test_api
