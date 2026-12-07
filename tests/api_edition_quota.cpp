#include "api_test_support.h"

namespace xiaotu::test_api {

void fill_quota_data(xiaotu::Db& db, const std::string& sql, const char* what) {
  db.write([&](xiaotu::Conn& conn) {
    bool ok = true;
    try {
      xiaotu::exec_sql(conn, sql);
    } catch (...) {
      ok = false;
    }
    check(ok, std::string("补足") + what + "额度数据应成功");
  });
}

void expect_quota_exceeded(const httplib::Result& result, const char* label) {
  check(result && result->status == 409 &&
            result->body.find("QUOTA_EXCEEDED") != std::string::npos &&
            result->body.find(label) != std::string::npos,
        std::string("超过") + label + "上限应被拒绝并提示上限");
}

void quota_items(ApiContext& api, const nlohmann::json& item_body) {
  auto& db=api.db; auto& client=*api.client;
  const bool community=api.community;
  if (!community) return;
    const auto health = client.Get("/api/health");
    const auto health_body = health ? nlohmann::json::parse(health->body)
                                    : nlohmann::json::object();
    const auto limit_of = [&](const char* key) {
      return health_body["capabilities"]["quotas"].value(key, std::int64_t{-1});
    };
    const auto count_of = [&](const std::string& sql) {
      std::int64_t value = 0;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn, sql);
        if (stmt.step()) value = stmt.i64(0);
      });
      return value;
    };
    // 商品
    {
      const auto limit = limit_of("max_items");
      const auto current = count_of("SELECT COUNT(*) FROM item WHERE is_deleted = 0 AND status = 1;");
      if (current < limit) {
        const auto ok = client.Post("/api/items",
                                    R"({"code":"QOK-ITEM","name":"额度内商品","unit_id":1})",
                                    "application/json");
        check(ok && ok->status == 200, "商品未到上限时应能新建");
      }
      const auto now = count_of("SELECT COUNT(*) FROM item WHERE is_deleted = 0 AND status = 1;");
      if (now < limit) {
        fill_quota_data(db, "WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n < " +
                    std::to_string(limit - now) + ") INSERT INTO item (id, code, name, created_at,"
                    " updated_at) SELECT 810000000 + n, 'QITEM' || n, '额度商品' || n,"
                    " '2026-01-01 00:00:00', '2026-01-01 00:00:00' FROM seq;",
                "商品");
      }
      const auto rejected = client.Post("/api/items",
                                        R"({"code":"QOVER-ITEM","name":"超限商品","unit_id":1})",
                                        "application/json");
      expect_quota_exceeded(rejected, "商品数");
      check(client.Get("/api/items") && client.Get("/api/items")->status == 200,
            "达到上限后商品列表仍应可读");
    }
}

void quota_warehouses(ApiContext& api, const nlohmann::json& item_body) {
  auto& db=api.db; auto& client=*api.client;
  const bool community=api.community;
  if (!community) return;
    const auto health = client.Get("/api/health");
    const auto health_body = health ? nlohmann::json::parse(health->body)
                                    : nlohmann::json::object();
    const auto limit_of = [&](const char* key) {
      return health_body["capabilities"]["quotas"].value(key, std::int64_t{-1});
    };
    const auto count_of = [&](const std::string& sql) {
      std::int64_t value = 0;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn, sql);
        if (stmt.step()) value = stmt.i64(0);
      });
      return value;
    };
    // 仓库
    {
      const auto limit = limit_of("max_warehouses");
      const auto current =
          count_of("SELECT COUNT(*) FROM warehouse WHERE is_deleted = 0 AND status = 1;");
      if (current < limit) {
        const auto ok = client.Post("/api/warehouses",
                                    R"({"code":"QOK-WH","name":"额度内仓库"})",
                                    "application/json");
        check(ok && ok->status == 200, "仓库未到上限时应能新建");
      }
      const auto now =
          count_of("SELECT COUNT(*) FROM warehouse WHERE is_deleted = 0 AND status = 1;");
      if (now < limit) {
        fill_quota_data(db, "WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n < " +
                    std::to_string(limit - now) + ") INSERT INTO warehouse (id, code, name,"
                    " created_at, updated_at) SELECT 811000000 + n, 'QWH' || n, '额度仓库' || n,"
                    " '2026-01-01 00:00:00', '2026-01-01 00:00:00' FROM seq;",
                "仓库");
      }
      const auto rejected = client.Post("/api/warehouses",
                                        R"({"code":"QOVER-WH","name":"超限仓库"})",
                                        "application/json");
      expect_quota_exceeded(rejected, "仓库数");
    }
}

void quota_partners(ApiContext& api, const nlohmann::json& item_body) {
  auto& db=api.db; auto& client=*api.client;
  const bool community=api.community;
  if (!community) return;
    const auto health = client.Get("/api/health");
    const auto health_body = health ? nlohmann::json::parse(health->body)
                                    : nlohmann::json::object();
    const auto limit_of = [&](const char* key) {
      return health_body["capabilities"]["quotas"].value(key, std::int64_t{-1});
    };
    const auto count_of = [&](const std::string& sql) {
      std::int64_t value = 0;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn, sql);
        if (stmt.step()) value = stmt.i64(0);
      });
      return value;
    };
    // 往来单位（客户 + 供应商合计）
    {
      const char* partner_count =
          "SELECT (SELECT COUNT(*) FROM customer WHERE is_deleted = 0 AND status = 1)"
          " + (SELECT COUNT(*) FROM supplier WHERE is_deleted = 0 AND status = 1);";
      const auto limit = limit_of("max_partners");
      const auto current = count_of(partner_count);
      if (current < limit) {
        const auto ok = client.Post("/api/customers",
                                    R"({"code":"QOK-CUS","name":"额度内客户"})",
                                    "application/json");
        check(ok && ok->status == 200, "往来单位未到上限时应能新建");
      }
      const auto now = count_of(partner_count);
      if (now < limit) {
        fill_quota_data(db, "WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n < " +
                    std::to_string(limit - now) + ") INSERT INTO customer (id, code, name,"
                    " created_at, updated_at) SELECT 812000000 + n, 'QCUS' || n, '额度客户' || n,"
                    " '2026-01-01 00:00:00', '2026-01-01 00:00:00' FROM seq;",
                "往来单位");
      }
      const auto rejected = client.Post("/api/suppliers",
                                        R"({"code":"QOVER-SUP","name":"超限供应商"})",
                                        "application/json");
      expect_quota_exceeded(rejected, "往来单位数");
    }
}

void quota_print_templates(ApiContext& api, const nlohmann::json& item_body) {
  auto& db=api.db; auto& client=*api.client;
  const bool community=api.community;
  if (!community) return;
    const auto health = client.Get("/api/health");
    const auto health_body = health ? nlohmann::json::parse(health->body)
                                    : nlohmann::json::object();
    const auto limit_of = [&](const char* key) {
      return health_body["capabilities"]["quotas"].value(key, std::int64_t{-1});
    };
    const auto count_of = [&](const std::string& sql) {
      std::int64_t value = 0;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn, sql);
        if (stmt.step()) value = stmt.i64(0);
      });
      return value;
    };
    // 打印模板
    {
      const auto limit = limit_of("max_print_templates");
      const auto current = count_of("SELECT COUNT(*) FROM print_template WHERE is_deleted = 0;");
      if (current < limit) {
        const auto ok = client.Post(
            "/api/print-templates",
            R"({"code":"QOK-TPL","name":"额度内模板","target_type":"DOC","target_key":"PUR_IN",)"
            R"("columns":[{"column_key":"line_no"}]})",
            "application/json");
        check(ok && ok->status == 200, "打印模板未到上限时应能新建");
      }
      const auto rejected = client.Post(
          "/api/print-templates",
          R"({"code":"QOVER-TPL","name":"超限模板","target_type":"DOC","target_key":"PUR_IN",)"
          R"("columns":[{"column_key":"line_no"}]})",
          "application/json");
      expect_quota_exceeded(rejected, "打印模板数");
    }
}

void quota_documents(ApiContext& api, const nlohmann::json& item_body) {
  auto& db=api.db; auto& client=*api.client;
  const bool community=api.community;
  if (!community) return;
    const auto health = client.Get("/api/health");
    const auto health_body = health ? nlohmann::json::parse(health->body)
                                    : nlohmann::json::object();
    const auto limit_of = [&](const char* key) {
      return health_body["capabilities"]["quotas"].value(key, std::int64_t{-1});
    };
    const auto count_of = [&](const std::string& sql) {
      std::int64_t value = 0;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn, sql);
        if (stmt.step()) value = stmt.i64(0);
      });
      return value;
    };
    // 单据
    {
      const auto limit = limit_of("max_documents");
      const auto current = count_of("SELECT COUNT(*) FROM doc_header;");
      if (current < limit) {
        fill_quota_data(db, "WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n < " +
                    std::to_string(limit - current) + ") INSERT INTO doc_header (id, doc_no,"
                    " doc_type, doc_date, warehouse_id, status, created_at) SELECT 813000000 + n,"
                    " 'QDOC' || n, 'OTH_IN', '2026-01-01', 1, 'DRAFT', '2026-01-01 00:00:00'"
                    " FROM seq;",
                "单据");
      }
      nlohmann::json over_doc{
          {"doc_type", "OTH_IN"},
          {"warehouse_id", 1},
          {"doc_date", xiaotu::today_text()},
          {"partner", "额度超限"},
          {"request_id", "quota-doc"},
          {"lines", nlohmann::json::array({{{"item_id", item_body.value("id", 0LL)},
                                            {"qty", 1},
                                            {"price_cents", 100}}})},
      };
      expect_quota_exceeded(client.Post("/api/documents", over_doc.dump(), "application/json"), "单据数");
      check(client.Get("/api/documents") && client.Get("/api/documents")->status == 200,
            "达到上限后单据列表仍应可读");
    }
}

void stage_edition_quota(ApiContext& api, ApiState& state) {
  if (!api.community) return;
  quota_items(api, state.item_body);
  quota_warehouses(api, state.item_body);
  quota_partners(api, state.item_body);
  quota_print_templates(api, state.item_body);
  quota_documents(api, state.item_body);
}

}  // namespace xiaotu::test_api
