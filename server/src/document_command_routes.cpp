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

void register_document_command_routes_4(httplib::Server& server, Services& services) {
  server.Post("/api/documents",
              guard("document.write",
                    [&services](const httplib::Request& req, httplib::Response& res) {
                      const nlohmann::json body = json_body(req);
                      const DocInput input = input_from_json(body);
                      // 审计请求号用客户端带来的幂等键；没有就留空，不另生成。
                      if (!input.request_id.empty()) {
                        current_context().audit_request_id = input.request_id;
                      }
                      const bool draft = body.value("save_as_draft", false);
                      const bool confirm_credit = body.value("confirm_credit", false);
                      if (!draft) require_doc_audit(input.doc_type);
                      const auto created =
                          draft ? services.docs.save_draft(input)
                                : services.docs.save_and_approve(input, confirm_credit);
                      nlohmann::json result;
                      result["id"] = created.id;
                      result["doc_no"] = created.doc_no;
                      result["version"] = created.version;
                      json_ok(res, result);
                    }));
}

void register_document_command_routes_5(httplib::Server& server, Services& services) {
  server.Put(R"(/api/documents/(\d+))",
             guard("document.write",
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const auto id = parse_id(req.matches[1].str());
                     const DocInput input = input_from_json(json_body(req));
                     if (!input.request_id.empty()) {
                       current_context().audit_request_id = input.request_id;
                     }
                     services.docs.update_draft(id, input);
                     json_ok(res, detail_to_json(services.docs.detail(id)));
                   }));
}

void register_document_command_routes_6(httplib::Server& server, Services& services) {
  server.Delete(R"(/api/documents/(\d+))",
                guard("document.write",
                      [&services](const httplib::Request& req, httplib::Response& res) {
                        const auto id = parse_id(req.matches[1].str());
                        // DELETE 带不了 body，版本走查询参数；不传按老客户端放行。
                        const std::int64_t version =
                            req.has_param("version")
                                ? std::stoll(req.get_param_value("version"))
                                : -1;
                        services.docs.delete_draft(id, version);
                        nlohmann::json body;
                        body["ok"] = true;
                        json_ok(res, body);
                      }));
}

void register_document_command_routes_7(httplib::Server& server, Services& services) {
  server.Post(R"(/api/documents/(\d+)/approve)",
              guard("document.write",
                    [&services](const httplib::Request& req, httplib::Response& res) {
                      const auto id = parse_id(req.matches[1].str());
                      require_doc_audit(services.docs.detail(id).doc_type);
                      const bool confirm_credit =
                          req.has_param("confirm_credit") &&
                          req.get_param_value("confirm_credit") == "1";
                      services.docs.approve(id, confirm_credit, request_version(req));
                      json_ok(res, detail_to_json(services.docs.detail(id)));
                    }));
}

void register_document_command_routes_8(httplib::Server& server, Services& services) {
  server.Post(R"(/api/documents/(\d+)/reverse)",
              guard("document.write",
                    [&services](const httplib::Request& req, httplib::Response& res) {
                      const auto id = parse_id(req.matches[1].str());
                      require_doc_audit(services.docs.detail(id).doc_type);
                      services.docs.reverse(id, request_version(req));
                      nlohmann::json body;
                      body["ok"] = true;
                      json_ok(res, body);
                    }));
}

void register_document_command_routes(httplib::Server& server, Services& services) {
  register_document_command_routes_4(server, services);
  register_document_command_routes_5(server, services);
  register_document_command_routes_6(server, services);
  register_document_command_routes_7(server, services);
  register_document_command_routes_8(server, services);
}

}  // namespace xiaotu
