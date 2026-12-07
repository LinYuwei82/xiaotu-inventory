#include "xiaotu/user_service.h"

#include "xiaotu/db.h"

#include <optional>
#include <string>
#include <utility>

#include "user_internal.h"
#include "xiaotu/audit.h"
#include "xiaotu/crud.h"
#include "xiaotu/error.h"
#include "xiaotu/password.h"
#include "xiaotu/permissions.h"

namespace xiaotu {
namespace {

// 内置管理员由迁移写入，是单机版唯一的兜底入口，不允许删除、停用或改角色。
constexpr std::int64_t kBuiltinAdminId = 1;

// 连续失败达到阈值即锁定；锁定期内不再校验口令。
constexpr std::int64_t kMaxFailures = 5;
constexpr int kLockMinutes = 15;

void validate(const UserInput& input) {
  if (input.username.empty()) {
    throw AppError("INVALID_INPUT", "用户名不能为空");
  }
  if (!role_exists(input.role)) {
    throw AppError("INVALID_ROLE", "角色不存在: " + input.role);
  }
}

void validate_password(std::string_view password) {
  if (!password_acceptable(password)) {
    throw AppError("INVALID_PASSWORD", "口令长度应为 8–128 个字符");
  }
}

void ensure_username_free(Conn& conn, std::string_view username, std::int64_t exclude_id) {
  if (UserAccountRepository::username_taken(conn, username, exclude_id)) {
    throw AppError("DUPLICATE_CODE", "用户名已存在: " + std::string(username));
  }
}

void ensure_user_exists(Conn& conn, std::int64_t id) {
  if (!UserAccountRepository::exists(conn, id)) {
    throw AppError("NOT_FOUND", "用户不存在或已删除");
  }
}

std::int64_t role_id_of(Conn& conn, std::string_view role) {
  const std::int64_t id = UserAccountRepository::role_id(conn, role);
  if (id == 0) {
    throw AppError("INVALID_ROLE", "角色不存在: " + std::string(role));
  }
  return id;
}

}  // namespace

std::vector<UserRow> UserService::list() const {
  std::vector<UserRow> rows;
  db_.read([&](Conn& conn) { rows = UserAccountRepository::list(conn); });
  return rows;
}

UserRow UserService::get(std::int64_t id) const {
  std::optional<UserRow> row;
  db_.read([&](Conn& conn) { row = UserAccountRepository::get(conn, id); });
  if (!row.has_value()) {
    throw AppError("NOT_FOUND", "用户不存在或已删除");
  }
  return *row;
}

UserRow UserService::find_by_username(std::string_view username) const {
  std::optional<UserRow> row;
  db_.read([&](Conn& conn) { row = UserAccountRepository::find_by_username(conn, username); });
  if (!row.has_value()) {
    throw AppError("NOT_FOUND", "用户不存在: " + std::string(username));
  }
  return *row;
}

UserRow UserService::create(const UserInput& input) {
  validate(input);
  validate_password(input.password);
  const std::string hash = hash_password(input.password);
  std::int64_t id = 0;
  db_.write([&](Conn& conn) {
    ensure_username_free(conn, input.username, 0);
    const std::int64_t role_id = role_id_of(conn, input.role);
    const AuditStamp stamp = audit_stamp();
    id = UserAccountRepository::insert(conn, input, role_id, hash, stamp.at, stamp.by);
    audit_write(conn, "create", "user", id, input.username,
                "{\"role\":\"" + input.role + "\"}");
  });
  return get(id);
}

UserRow UserService::update(std::int64_t id, const UserInput& input) {
  validate(input);
  if (!input.password.empty()) {
    validate_password(input.password);
  }
  const std::string new_hash =
      input.password.empty() ? std::string{} : hash_password(input.password);
  db_.write([&](Conn& conn) {
    ensure_user_exists(conn, id);
    if (id == kBuiltinAdminId) {
      if (input.role != "admin") {
        throw AppError("USER_PROTECTED", "内置管理员不能改角色");
      }
      if (!input.active) {
        throw AppError("USER_PROTECTED", "内置管理员不能停用");
      }
    }
    ensure_username_free(conn, input.username, id);
    const std::int64_t role_id = role_id_of(conn, input.role);
    const std::string previous_role = UserAccountRepository::role_code(conn, id);
    const AuditStamp stamp = audit_stamp();
    UserAccountRepository::update(conn, id, input, role_id, new_hash, stamp.at, stamp.by);
    // 口令变更或停用后，旧会话不能再继续使用。
    if (!new_hash.empty() || !input.active) {
      UserAccountRepository::revoke_sessions(conn, id);
    }
    audit_write(conn, "update", "user", id, input.username,
                "{\"role\":\"" + input.role + "\",\"active\":" +
                    std::string(input.active ? "true" : "false") + "}");
    if (!previous_role.empty() && previous_role != input.role) {
      audit_write(conn, "role_change", "user", id, input.username,
                  "{\"from\":\"" + previous_role + "\",\"to\":\"" + input.role + "\"}");
    }
  });
  return get(id);
}

UserRow UserService::authenticate(std::string_view username, std::string_view password,
                                  std::string_view source) {
  const std::string actor =
      username.empty() ? std::string("（空用户名）") : std::string(username.substr(0, 64));
  const std::string source_note =
      source.empty() ? std::string{} : "（来源 " + std::string(source) + "）";
  UserRow row;
  // 事务内不能靠抛异常中断：失败计数与审计必须在返回错误前提交，否则回滚会抹掉留痕。
  enum class Outcome { ok, invalid, locked };
  Outcome outcome = Outcome::ok;
  std::int64_t locked_minutes = 0;

  db_.write([&](Conn& conn) {
    const std::optional<UserAuthRecord> record = UserLoginRepository::auth_record(conn, username);
    if (!record.has_value() || !record->row.active) {
      audit_write_as(conn, actor, "login_failed", "auth", 0, actor, "口令错误" + source_note);
      outcome = Outcome::invalid;
      return;
    }
    const UserRow& found = record->row;
    row = found;
    // 锁定优先于口令校验：锁定期内即使口令正确也不放行。
    locked_minutes = UserLoginRepository::lock_remaining_minutes(conn, found.id);
    if (locked_minutes > 0) {
      audit_write_as(conn, actor, "login_failed", "auth", found.id, found.username,
                     "账号锁定，剩余 " + std::to_string(locked_minutes) + " 分钟");
      outcome = Outcome::locked;
      return;
    }
    if (verify_password(record->password_hash, password)) {
      UserLoginRepository::reset_failures(conn, found.id);
      audit_write_as(conn, found.username, "login", "auth", found.id, found.username, source);
      outcome = Outcome::ok;
      return;
    }
    const std::int64_t next = record->failed_count + 1;
    audit_write_as(conn, actor, "login_failed", "auth", found.id, found.username,
                   "口令错误" + source_note);
    if (next >= kMaxFailures) {
      UserLoginRepository::lock_account(conn, found.id, next, kLockMinutes);
      audit_write_as(conn, actor, "account_locked", "auth", found.id, found.username,
                     "口令错误连续 " + std::to_string(kMaxFailures) + " 次，锁定 " +
                         std::to_string(kLockMinutes) + " 分钟");
      locked_minutes = kLockMinutes;
      outcome = Outcome::locked;
      return;
    }
    UserLoginRepository::set_failed_count(conn, found.id, next);
    outcome = Outcome::invalid;
  });

  if (outcome == Outcome::locked) {
    throw AppError("ACCOUNT_LOCKED",
                   "账号已锁定，请 " + std::to_string(locked_minutes) + " 分钟后再试");
  }
  if (outcome == Outcome::invalid) {
    throw AppError("INVALID_CREDENTIALS", "用户名或口令错误");
  }
  return row;
}

bool UserService::has_password(std::int64_t id) const {
  bool found = false;
  db_.read([&](Conn& conn) {
    const std::optional<std::string> hash = UserCredentialRepository::password_hash(conn, id);
    found = hash.has_value() && !hash->empty();
  });
  return found;
}

void UserService::set_password(std::int64_t id, std::string_view password,
                               bool force_change_on_first_set) {
  validate_password(password);
  const std::string hash = hash_password(password);
  db_.write([&](Conn& conn) {
    ensure_user_exists(conn, id);
    const AuditStamp stamp = audit_stamp();
    UserCredentialRepository::set_password(conn, id, hash, force_change_on_first_set, stamp.at,
                                           stamp.by);
    UserAccountRepository::revoke_sessions(conn, id);
    audit_write(conn, "set_password", "user", id, std::to_string(id), "管理员重置口令");
  });
}

void UserService::change_password(std::int64_t id, std::string_view old_password,
                                  std::string_view new_password) {
  validate_password(new_password);
  const std::string hash = hash_password(new_password);
  db_.write([&](Conn& conn) {
    ensure_user_exists(conn, id);
    const std::optional<std::pair<std::string, std::string>> credentials =
        UserCredentialRepository::credentials(conn, id);
    const std::string username = credentials.has_value() ? credentials->first : "";
    const std::string stored = credentials.has_value() ? credentials->second : "";
    if (!verify_password(stored, old_password)) {
      throw AppError("INVALID_CREDENTIALS", "原口令不正确");
    }
    const AuditStamp stamp = audit_stamp();
    UserCredentialRepository::change_password(conn, id, hash, stamp.at, stamp.by);
    UserAccountRepository::revoke_sessions(conn, id);
    audit_write(conn, "change_password", "user", id, username, "口令已修改");
  });
}

void UserService::remove(std::int64_t id) {
  if (id == kBuiltinAdminId) {
    throw AppError("USER_PROTECTED", "内置管理员不能删除");
  }
  db_.write([&](Conn& conn) {
    const std::optional<std::string> username = UserAccountRepository::username(conn, id);
    soft_delete(conn, "app_user", id);
    UserAccountRepository::revoke_sessions(conn, id);
    audit_write(conn, "delete", "user", id, username.value_or(""));
  });
}

std::int64_t UserService::count_active() const {
  std::int64_t count = 0;
  db_.read([&](Conn& conn) { count = UserAccountRepository::count_active(conn); });
  return count;
}

}  // namespace xiaotu
