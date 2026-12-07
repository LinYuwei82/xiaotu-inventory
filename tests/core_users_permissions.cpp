#include "core_stage.h"

namespace xiaotu::test_core {

void stage_users_permissions_part_1(MainFixture& f, SharedState& state);
void stage_users_permissions_part_5(MainFixture& f, SharedState& state, auto& expected_edition);

void stage_users_permissions_part_1(MainFixture& f, SharedState& state) {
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
      const auto& edition = xiaotu::EditionPolicy::instance();
      auto& item = state.item;
      // 用户与角色：权限从表载入，内置 admin 不允许被删改到不可用。
      xiaotu::load_role_permissions(db);
      check(xiaotu::role_has_permission("admin", "user.write"), "管理员应拥有通配权限");
      check(xiaotu::role_has_permission("operator", "item.write"), "操作员应能维护商品");
      check(!xiaotu::role_has_permission("operator", "user.write"), "操作员不应能管理用户");
      check(xiaotu::role_has_permission("viewer", "item.read"), "只读角色应能查询商品");
      check(!xiaotu::role_has_permission("viewer", "item.write"), "只读角色不应能修改商品");
      check(!xiaotu::role_has_permission("ghost", "item.read"), "未登记角色应一律拒绝");
      check(!xiaotu::role_has_permission("", "item.read"), "空角色应一律拒绝");
      check(!xiaotu::role_has_permission("admin", ""), "空权限码应一律拒绝");
      // 默认上下文不得自带任何角色；后台任务显式声明 system 身份且不获得权限。
      check(xiaotu::RequestContext{}.role.empty(), "请求上下文默认角色应为空");
      xiaotu::set_system_context();
      check(xiaotu::current_context().user == "system", "系统上下文用户应为 system");
      check(xiaotu::current_context().role.empty(), "系统上下文不应带角色");
      check(!xiaotu::role_has_permission(xiaotu::current_context().role, "item.read"),
            "系统上下文不应获得业务权限");
      check(xiaotu::role_has_permission("operator", "print.template.write"),
            "操作员应能维护打印模板");
      check(xiaotu::role_has_permission("viewer", "print.template.read"),
            "只读角色应能查看打印模板");
      check(!xiaotu::role_has_permission("viewer", "print.template.write"),
            "只读角色不应能修改打印模板");
      check(xiaotu::role_has_permission("admin", "cost.adjust"),
            "成本调整审核应只由管理员通配覆盖");
      check(!xiaotu::role_has_permission("operator", "cost.adjust"),
            "操作员不应能审核成本调整单");
      check(!xiaotu::role_has_permission("viewer", "cost.adjust"),
            "只读角色不应能审核成本调整单");
      check(xiaotu::role_has_permission("operator", "setting.write"),
            "操作员应能维护系统参数");
      check(xiaotu::role_has_permission("viewer", "setting.read"),
            "只读角色应能查看系统参数");
}

auto stage_users_permissions_part_2(MainFixture& f, SharedState& state) {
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
      const auto& edition = xiaotu::EditionPolicy::instance();
      auto& item = state.item;
      check(!xiaotu::role_has_permission("viewer", "setting.write"),
            "只读角色不应能修改系统参数");

      xiaotu::UserService users(db);
      const auto seeded_users = users.list();
      check(seeded_users.size() == 1 && seeded_users.at(0).username == "admin",
            "迁移应内置 admin 用户");
      check(seeded_users.at(0).role == "admin", "内置用户角色应为 admin");
      check(users.count_active() == 1, "内置用户应计入活跃用户");

      const auto operator_user = users.create(
          xiaotu::UserInput{.username = "op1",
                            .display_name = "操作员一",
                            .role = "operator",
                            .password = "Passw0rd!"});
      check(operator_user.id > 0 && operator_user.role == "operator", "应能创建操作员");

      bool duplicate_user_rejected = false;
      try {
        users.create(xiaotu::UserInput{.username = "op1",
                                       .display_name = "重复",
                                       .role = "viewer",
                                       .password = "Passw0rd!"});
      } catch (const xiaotu::AppError& error) {
        duplicate_user_rejected = error.code() == "DUPLICATE_CODE";
      }
      check(duplicate_user_rejected, "重复用户名应被拒绝");

      bool bad_role_rejected = false;
      try {
        users.create(xiaotu::UserInput{.username = "ghost1", .role = "ghost",
                                       .password = "Passw0rd!"});
      } catch (const xiaotu::AppError& error) {
        bad_role_rejected = error.code() == "INVALID_ROLE";
      }
      check(bad_role_rejected, "未登记角色应被拒绝");

      users.update(operator_user.id, xiaotu::UserInput{.username = "op1",
                                                      .display_name = "只读一",
                                                      .role = "viewer",
                                                      .active = true});
  return std::tuple{users, operator_user};
}

auto stage_users_permissions_part_3(MainFixture& f, SharedState& state, auto& users, auto& operator_user) {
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
      const auto& edition = xiaotu::EditionPolicy::instance();
      auto& item = state.item;
      check(users.get(operator_user.id).role == "viewer", "用户角色应可调整");

      users.update(operator_user.id, xiaotu::UserInput{.username = "op1",
                                                      .display_name = "只读一",
                                                      .role = "viewer",
                                                      .active = false});
      check(users.count_active() == 1, "停用用户后活跃数应回到 1");

      users.remove(operator_user.id);
      check(users.list().size() == 1, "删除用户后列表只剩内置 admin");

      bool admin_delete_rejected = false;
      try {
        users.remove(1);
      } catch (const xiaotu::AppError& error) {
        admin_delete_rejected = error.code() == "USER_PROTECTED";
      }
      check(admin_delete_rejected, "内置管理员不应被删除");

      bool admin_demote_rejected = false;
      try {
        users.update(1, xiaotu::UserInput{.username = "admin", .display_name = "管理员",
                                          .role = "viewer"});
      } catch (const xiaotu::AppError& error) {
        admin_demote_rejected = error.code() == "USER_PROTECTED";
      }
      check(admin_demote_rejected, "内置管理员不应被降级");

      // 口令：Argon2id 散列、校验与登录失败统一错误。
      const std::string hashed = xiaotu::hash_password("s3cret-pass");
      check(hashed.rfind("$argon2id$", 0) == 0, "口令应使用 Argon2id 散列");
      check(xiaotu::verify_password(hashed, "s3cret-pass"), "正确口令应校验通过");
      check(!xiaotu::verify_password(hashed, "wrong-pass"), "错误口令应校验失败");
      check(!xiaotu::verify_password("", "s3cret-pass"), "空散列不应校验通过");
      check(!xiaotu::password_acceptable("short"), "少于 8 位的口令应被拒绝");

      const auto auth_user = users.create(xiaotu::UserInput{.username = "auth1",
                                                           .display_name = "登录测试",
                                                           .role = "operator",
                                                           .password = "Passw0rd!"});
  return auth_user;
}

auto stage_users_permissions_part_4(MainFixture& f, SharedState& state, auto& users, auto& auth_user) {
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
      const auto& edition = xiaotu::EditionPolicy::instance();
      auto& item = state.item;
      check(users.has_password(auth_user.id), "新建用户应存有口令散列");
      const auto logged_in = users.authenticate("auth1", "Passw0rd!");
      check(logged_in.id == auth_user.id, "口令登录应返回对应用户");
      bool wrong_login_rejected = false;
      try {
        users.authenticate("auth1", "bad-password");
      } catch (const xiaotu::AppError& error) {
        wrong_login_rejected = error.code() == "INVALID_CREDENTIALS";
      }
      check(wrong_login_rejected, "错误口令应统一返回 INVALID_CREDENTIALS");

      users.set_password(auth_user.id, "NewPassw0rd!");
      check(users.authenticate("auth1", "NewPassw0rd!").id == auth_user.id,
            "改口令后新口令应可登录");
      bool old_password_rejected = false;
      try {
        users.authenticate("auth1", "Passw0rd!");
      } catch (const xiaotu::AppError&) {
        old_password_rejected = true;
      }
      check(old_password_rejected, "旧口令在改密后应失效");

      // 版本能力：代码与构建参数一致，未登记能力默认不开放。
#ifdef XIAOTU_EDITION_CODE
      const std::string expected_edition = XIAOTU_EDITION_CODE;
#else
      const std::string expected_edition = "full";
#endif
      check(std::string(edition.code()) == expected_edition, "版本代码应与构建参数一致");
      check(edition.state("system.user") != "hidden", "两个版本都应开放用户管理");
      check(!edition.available("edition.not-exist"), "未登记能力应按不开放处理");
  return expected_edition;
}

void stage_users_permissions_part_5(MainFixture& f, SharedState& state, auto& expected_edition) {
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
      const auto& edition = xiaotu::EditionPolicy::instance();
      auto& item = state.item;
      if (expected_edition == "community") {
        check(edition.limit("max_users") == 1, "社区版用户额度应为 1");
        check(!edition.available("deployment.network"), "社区版不开放网络部署");
        bool community_quota_full = false;
        try {
          edition.check_quota("max_users", 1, 1);
        } catch (const xiaotu::AppError& error) {
          community_quota_full = error.code() == "QUOTA_EXCEEDED";
        }
        check(community_quota_full, "社区版超出 1 个用户应被拒绝");
      } else {
        check(edition.limit("max_users") == 30, "全功能版用户额度应为 30");
        edition.check_quota("max_users", 29, 1);
        bool full_quota_full = false;
        try {
          edition.check_quota("max_users", 30, 1);
        } catch (const xiaotu::AppError& error) {
          full_quota_full = error.code() == "QUOTA_EXCEEDED";
        }
        check(full_quota_full, "全功能版超出 30 个用户应被拒绝");
      }
}

void stage_users_permissions(MainFixture& f, SharedState& state) {
  stage_users_permissions_part_1(f, state);
  auto [users, operator_user] = stage_users_permissions_part_2(f, state);
  auto auth_user = stage_users_permissions_part_3(f, state, users, operator_user);
  auto expected_edition = stage_users_permissions_part_4(f, state, users, auth_user);
  stage_users_permissions_part_5(f, state, expected_edition);
}

}  // namespace xiaotu::test_core
