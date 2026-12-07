#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_cost_basis(ApiContext& api, ApiState& state) {
  auto& client = *api.client;
  // 成本口径：默认含税；切换后记录生效时间，库存流水报表能读出切换日。
  const auto basis_default = client.Get("/api/settings");
  check(basis_default && basis_default->status == 200 &&
            nlohmann::json::parse(basis_default->body).value("cost_basis", "") == "INCLUSIVE",
        "成本口径默认应为含税价");
  check(basis_default &&
            nlohmann::json::parse(basis_default->body).value("cost_basis_changed_at", "x").empty(),
        "未切换过口径时切换日应为空");
  const auto basis_switched =
      client.Put("/api/settings", R"({"cost_basis":"NET"})", "application/json");
  check(basis_switched && basis_switched->status == 200, "切换成本口径应返回 200");
  const std::string basis_changed_at =
      basis_switched ? nlohmann::json::parse(basis_switched->body)
                           .value("cost_basis_changed_at", std::string{})
                     : std::string{};
  check(!basis_changed_at.empty(), "切换成本口径应写入生效时间并返回");
  const auto ledger_report = client.Get("/api/reports/stock-ledger");
  check(ledger_report && ledger_report->status == 200, "库存流水报表应返回 200");
  if (ledger_report) {
    const auto data = nlohmann::json::parse(ledger_report->body);
    check(data.value("cost_basis", "") == "NET", "库存流水报表应标注当前成本口径");
    check(data.value("cost_basis_changed_at", "") == basis_changed_at,
          "库存流水报表应能读出切换日");
  }
}

}  // namespace xiaotu::test_api
