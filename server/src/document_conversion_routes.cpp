#include "document_routes_internal.h"

#include <cstdint>
#include <string>

#include "xiaotu/context.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_util.h"
#include "xiaotu/permissions.h"
#include "xiaotu/services.h"

namespace xiaotu {

using namespace document_route_detail;

void register_document_conversion_routes_9(httplib::Server& server, Services& services) {
  server.Post(R"(/api/documents/(\d+)/convert)",
              guard("document.write",
                    [&services](const httplib::Request& req, httplib::Response& res) {
                      const auto id = parse_id(req.matches[1].str());
                      const nlohmann::json body = json_body(req);
                      OrderConvertInput input;
                      input.warehouse_id = body.value("warehouse_id", std::int64_t{0});
                      input.doc_date = body.value("doc_date", std::string{});
                      input.confirm_credit = body.value("confirm_credit", false);
                      input.request_id = body.value("request_id", std::string{});
                      if (body.contains("lines") && body["lines"].is_array()) {
                        for (const auto& item : body["lines"]) {
                          input.lines.push_back(OrderConvertLine{
                              .order_line_id = item.value("order_line_id", std::int64_t{0}),
                              .qty = item.contains("qty") ? parse_qty_field(item["qty"])
                                                          : std::int64_t{0},
                              .price_cents = item.value("price_cents", std::int64_t{-1}),
                          });
                        }
                      }
                      const OrderConversion conversion = services.docs.convert_order(id, input);
                      json_ok(res, nlohmann::json{{"doc_id", conversion.doc_id},
                                                  {"doc_no", conversion.doc_no},
                                                  {"order_status", conversion.order_status}});
                    }));
}

void register_document_conversion_routes_10(httplib::Server& server, Services& services) {
  server.Post("/api/cost-adjustments/drafts",
              guard("document.write",
                    [&services](const httplib::Request& req, httplib::Response& res) {
                      const nlohmann::json body = json_body(req);
                      if (!body.contains("lines") || !body["lines"].is_array() ||
                          body["lines"].empty()) {
                        throw AppError("INVALID_INPUT", "请选择要生成调整单的差异行");
                      }
                      DocInput input;
                      input.doc_type = "CST_ADJ";
                      for (const auto& item : body["lines"]) {
                        const std::int64_t item_id =
                            item.value("item_id", std::int64_t{0});
                        const std::int64_t warehouse_id =
                            item.value("warehouse_id", std::int64_t{0});
                        const auto result =
                            services.cost_recalc.recalculate(item_id, warehouse_id);
                        const CostRecalcRow* found = nullptr;
                        for (const auto& row : result.differences) {
                          if (row.item_id == item_id && row.warehouse_id == warehouse_id) {
                            found = &row;
                            break;
                          }
                        }
                        if (found == nullptr) {
                          throw AppError("NO_DIFFERENCE", "该商品与仓库没有成本差异");
                        }
                        if (found->qty_diff != 0) {
                          throw AppError("QTY_DIFF", "数量差异请使用盘点单处理");
                        }
                        if (found->amount_diff_cents == 0) {
                          throw AppError("NO_DIFFERENCE", "该商品与仓库没有金额差异");
                        }
                        DocLineInput line;
                        line.item_id = item_id;
                        line.qty = 0;
                        line.price_cents = 0;
                        line.warehouse_id = warehouse_id;
                        line.adjust_cents = found->amount_diff_cents;
                        line.adjust_reason =
                            item.value("reason", std::string("成本重算差异"));
                        input.lines.push_back(line);
                      }
                      const auto created = services.docs.save_draft(input);
                      json_ok(res, nlohmann::json{{"id", created.id},
                                                  {"doc_no", created.doc_no}});
                    }));
}

void register_document_conversion_routes_11(httplib::Server& server, Services& services) {
  server.Post(R"(/api/documents/(\d+)/close)",
              guard("document.write",
                    [&services](const httplib::Request& req, httplib::Response& res) {
                      const auto id = parse_id(req.matches[1].str());
                      services.docs.close_order(id);
                      json_ok(res, nlohmann::json{{"ok", true}});
                    }));
}

void register_document_conversion_routes(httplib::Server& server, Services& services) {
  register_document_conversion_routes_9(server, services);
  register_document_conversion_routes_10(server, services);
  register_document_conversion_routes_11(server, services);
}

}  // namespace xiaotu
