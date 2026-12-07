#include <string>

#include "local_auth_common.h"
#include "xiaotu/error.h"
#include "xiaotu/http_server.h"
#include "xiaotu/services.h"
#include "xiaotu/setting_service.h"

namespace xiaotu {
namespace {

// 单机版本机口令开关：键不存在=从未询问，'1'=已启用门禁，'0'=已选择跳过。
constexpr const char* kLocalPasswordSettingKey = "local_password_enabled";

}  // namespace

bool HttpServer::local_password_required() const {
  if (info_.mode != "local") {
    return false;
  }
  try {
    const UserRow admin = services_.users.find_by_username("admin");
    if (!admin.active || !services_.users.has_password(admin.id)) {
      return false;
    }
    bool enabled = false;
    services_.db.read([&](Conn& conn) {
      enabled = read_setting_value(conn, kLocalPasswordSettingKey) == "1";
    });
    return enabled;
  } catch (const AppError&) {
    // 内置管理员缺失时按未启用处理，由 /api/session 的原有错误路径兜底。
    return false;
  }
}

bool HttpServer::local_password_prompt_pending() const {
  if (info_.mode != "local") {
    return false;
  }
  std::string choice;
  bool has_data = false;
  services_.db.read([&](Conn& conn) {
    choice = read_setting_value(conn, kLocalPasswordSettingKey);
    // 只用业务数据判断「老库」：新装会预置仓库、单位等基础种子，不能当作用户数据。
    Stmt stmt(conn,
              "SELECT EXISTS(SELECT 1 FROM item WHERE is_deleted = 0)"
              " OR EXISTS(SELECT 1 FROM partner WHERE is_deleted = 0)"
              " OR EXISTS(SELECT 1 FROM doc_header);");
    has_data = stmt.step() && stmt.i64(0) != 0;
  });
  if (choice == "0") {
    return false;
  }
  try {
    const UserRow admin = services_.users.find_by_username("admin");
    return has_data && admin.active && !services_.users.has_password(admin.id);
  } catch (const AppError&) {
    return false;
  }
}

void HttpServer::save_local_password_choice(bool enabled) {
  services_.db.write([&](Conn& conn) {
    write_setting_value(conn, kLocalPasswordSettingKey,
                        enabled ? std::string("1") : std::string("0"));
  });
}

}  // namespace xiaotu
