#include "core_stage.h"

namespace xiaotu::test_core {

void stage_credit_limits_part_2(MainFixture& f, SharedState& state, auto& credit_customers, auto& credit_customer, auto& credit_sale);
void stage_credit_limits_part_4(MainFixture& f, SharedState& state, auto& credit_customers, auto& credit_customer, auto& repaired);

auto stage_credit_limits_part_1(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& customer = state.customer;
      // 信用额度：卡在销售出库审核，默认提示不拦、确认后放行并写审计；reject 模式硬拦。
      xiaotu::CustomerService credit_customers(db);
      const auto credit_customer =
          credit_customers.create(xiaotu::gen::CustomerRow{.code = "C-CREDIT",
                                                           .name = "额度客户",
                                                           .credit_limit_cents = 100000});
      check(credit_customers.credit_limit_cents(credit_customer.id) == 100000,
            "客户建档后额度应从 partner 读回");
      auto credit_item = items.create(xiaotu::gen::ItemRow{.code = "CR001", .name = "额度商品"});
      {
        xiaotu::DocInput stock_in;
        stock_in.doc_type = "OTH_IN";
        stock_in.warehouse_id = warehouse_list.at(0).id;
        stock_in.doc_date = kToday;
        stock_in.partner = "期初";
        stock_in.lines.push_back(
            xiaotu::DocLineInput{.item_id = credit_item.id, .qty = q(100), .price_cents = 10000});
        documents.save_and_approve(stock_in);
      }
      const auto credit_sale = [&documents,
                                warehouse_id = warehouse_list.at(0).id,
                                credit_customer = credit_customer,
                                credit_item = credit_item](std::int64_t qty) {
        xiaotu::DocInput sale;
        sale.doc_type = "SAL_OUT";
        sale.warehouse_id = warehouse_id;
        sale.doc_date = kToday;
        sale.partner_id = credit_customer.id;
        sale.partner = credit_customer.name;
        sale.lines.push_back(
            xiaotu::DocLineInput{.item_id = credit_item.id, .qty = qty, .price_cents = 10000});
        return sale;
      };
      documents.save_and_approve(credit_sale(q(8)));
      bool credit_warning = false;
      try {
        documents.save_and_approve(credit_sale(q(3)));
      } catch (const xiaotu::AppError& error) {
        credit_warning = error.code() == "CREDIT_LIMIT_WARNING";
        check(std::string(error.what()).find("超出 100.00") != std::string::npos,
              "超额提示应带出超出金额");
      }
      check(credit_warning, "超过信用额度时应返回可确认的提示");
  return std::tuple{credit_customers, credit_customer, credit_sale};
}

void stage_credit_limits_part_2(MainFixture& f, SharedState& state, auto& credit_customers, auto& credit_customer, auto& credit_sale) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& customer = state.customer;
      const auto confirmed = documents.save_and_approve(credit_sale(q(3)), true);
      check(confirmed.id > 0, "二次确认后应允许继续出库");
      {
        std::int64_t audited = 0;
        db.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn,
                            "SELECT COUNT(*) FROM audit_log"
                            " WHERE action = 'credit_over_limit' AND entity_id = ?;");
          stmt.bind(1, confirmed.id);
          if (stmt.step()) audited = stmt.i64(0);
        });
        check(audited == 1, "超额度放行应写审计日志");
      }
      documents.set_credit_limit_mode("reject");
      bool credit_rejected = false;
      try {
        documents.save_and_approve(credit_sale(q(1)));
      } catch (const xiaotu::AppError& error) {
        credit_rejected = error.code() == "CREDIT_LIMIT_EXCEEDED";
      }
      check(credit_rejected, "reject 模式下超额应直接拒绝");
      documents.set_credit_limit_mode("warn");

      // 额度单一来源：页面改额度后 partner 与 customer 镜像一致。
      const auto credit_edit = credit_customers.update(
          credit_customer.id,
          xiaotu::gen::CustomerRow{.code = "C-CREDIT", .name = "额度客户",
                                   .credit_limit_cents = 123400});
      check(credit_edit.credit_limit_cents == 123400, "客户页改额度应返回新值");
      {
        std::int64_t partner_limit = 0;
        std::int64_t mirror_limit = 0;
        db.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt partner(conn, "SELECT credit_limit_cents FROM partner WHERE id = ?;");
          partner.bind(1, credit_customer.id);
          if (partner.step()) partner_limit = partner.i64(0);
          xiaotu::Stmt mirror(conn, "SELECT credit_limit_cents FROM customer WHERE id = ?;");
          mirror.bind(1, credit_customer.id);
          if (mirror.step()) mirror_limit = mirror.i64(0);
        });
        check(partner_limit == 123400 && mirror_limit == 123400,
              "客户页改额度后 partner 与 customer 两处应一致");
      }
      // 超额判断读 partner：把两边人为改成不同值，partner 更小就必须提示。
}

auto stage_credit_limits_part_3(MainFixture& f, SharedState& state, auto& credit_customers, auto& credit_customer, auto& credit_sale) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& customer = state.customer;
      credit_customers.update(credit_customer.id,
                              xiaotu::gen::CustomerRow{.code = "C-CREDIT",
                                                       .name = "额度客户",
                                                       .credit_limit_cents = 100000});
      db.write([&](xiaotu::Conn& conn) {
        xiaotu::Stmt partner(conn, "UPDATE partner SET credit_limit_cents = 10000 WHERE id = ?;");
        partner.bind(1, credit_customer.id).run();
        xiaotu::Stmt mirror(conn,
                            "UPDATE customer SET credit_limit_cents = 1000000 WHERE id = ?;");
        mirror.bind(1, credit_customer.id).run();
      });
      check(credit_customers.credit_limit_cents(credit_customer.id) == 10000,
            "读取额度应取 partner，而不是更大的 customer 镜像");
      {
        bool listed_from_partner = false;
        for (const auto& row : credit_customers.list()) {
          if (row.id == credit_customer.id) listed_from_partner = row.credit_limit_cents == 10000;
        }
        check(listed_from_partner, "客户列表展示的额度应来自 partner");
      }
      {
        bool partner_based_warning = false;
        try {
          documents.save_and_approve(credit_sale(q(2)));
        } catch (const xiaotu::AppError& error) {
          partner_based_warning = error.code() == "CREDIT_LIMIT_WARNING" &&
                                  std::string(error.what()).find("额度 100.00") !=
                                      std::string::npos;
        }
        check(partner_based_warning, "超额判断应以 partner 额度为准（镜像更大也不放行）");
      }

      // 历史分裂修补：partner 为 0、镜像非 0 时并回 partner，且可重复执行。
      db.write([&](xiaotu::Conn& conn) {
        xiaotu::Stmt partner(conn, "UPDATE partner SET credit_limit_cents = 0 WHERE id = ?;");
        partner.bind(1, credit_customer.id).run();
        xiaotu::Stmt mirror(conn,
                            "UPDATE customer SET credit_limit_cents = 666600 WHERE id = ?;");
        mirror.bind(1, credit_customer.id).run();
      });
      std::size_t repaired = 0;
      db.write([&](xiaotu::Conn& conn) {
        repaired = xiaotu::repair_customer_credit_mirror(conn);
      });
      check(repaired == 1, "partner 额度为 0 而镜像非 0 时应并回 partner");
  return repaired;
}

void stage_credit_limits_part_4(MainFixture& f, SharedState& state, auto& credit_customers, auto& credit_customer, auto& repaired) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& customer = state.customer;
      {
        std::int64_t partner_limit = 0;
        db.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn, "SELECT credit_limit_cents FROM partner WHERE id = ?;");
          stmt.bind(1, credit_customer.id);
          if (stmt.step()) partner_limit = stmt.i64(0);
        });
        check(partner_limit == 666600, "修补后 partner 应等于镜像值");
      }
      repaired = 0;
      db.write([&](xiaotu::Conn& conn) {
        repaired = xiaotu::repair_customer_credit_mirror(conn);
      });
      check(repaired == 0, "重复修补应幂等");
      credit_customers.update(credit_customer.id,
                              xiaotu::gen::CustomerRow{.code = "C-CREDIT",
                                                       .name = "额度客户",
                                                       .credit_limit_cents = 100000});
}

void stage_credit_limits(MainFixture& f, SharedState& state) {
  auto [credit_customers, credit_customer, credit_sale] = stage_credit_limits_part_1(f, state);
  stage_credit_limits_part_2(f, state, credit_customers, credit_customer, credit_sale);
  auto repaired = stage_credit_limits_part_3(f, state, credit_customers, credit_customer, credit_sale);
  stage_credit_limits_part_4(f, state, credit_customers, credit_customer, repaired);
}

}  // namespace xiaotu::test_core
