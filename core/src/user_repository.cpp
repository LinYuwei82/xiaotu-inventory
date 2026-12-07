#include "user_internal.h"

#include <string>
#include <utility>
#include <vector>

#include "xiaotu/db.h"

namespace xiaotu {
namespace {

constexpr const char* kSelect =
    "SELECT u.id, u.username, u.display_name, r.code, u.status, u.must_change_password,"
    " u.created_at, u.updated_at"
    " FROM app_user u JOIN app_role r ON r.id = u.role_id";

UserRow read_row(const Stmt& stmt) {
  return UserRow{.id = stmt.i64(0),
                 .username = stmt.text(1),
                 .display_name = stmt.text(2),
                 .role = stmt.text(3),
                 .active = stmt.i64(4) != 0,
                 .must_change_password = stmt.i64(5) != 0,
                 .created_at = stmt.text(6),
                 .updated_at = stmt.text(7)};
}

}  // namespace

std::vector<UserRow> UserAccountRepository::list(Conn& conn) {
  std::vector<UserRow> rows;
  Stmt stmt(conn, std::string(kSelect) + " WHERE u.is_deleted = 0 ORDER BY u.id;");
  while (stmt.step()) rows.push_back(read_row(stmt));
  return rows;
}

std::optional<UserRow> UserAccountRepository::get(Conn& conn, std::int64_t id) {
  Stmt stmt(conn, std::string(kSelect) + " WHERE u.id = ? AND u.is_deleted = 0 LIMIT 1;");
  stmt.bind(1, id);
  if (!stmt.step()) return std::nullopt;
  return read_row(stmt);
}

std::optional<UserRow> UserAccountRepository::find_by_username(Conn& conn,
                                                               std::string_view username) {
  Stmt stmt(conn,
            std::string(kSelect) + " WHERE u.username = ? AND u.is_deleted = 0 LIMIT 1;");
  stmt.bind(1, username);
  if (!stmt.step()) return std::nullopt;
  return read_row(stmt);
}

std::int64_t UserAccountRepository::role_id(Conn& conn, std::string_view role) {
  Stmt stmt(conn, "SELECT id FROM app_role WHERE code = ?;");
  stmt.bind(1, role);
  return stmt.step() ? stmt.i64(0) : 0;
}

bool UserAccountRepository::username_taken(Conn& conn, std::string_view username,
                                           std::int64_t exclude_id) {
  // 唯一的索引不区分 is_deleted，软删除行也占用用户名。
  Stmt stmt(conn, "SELECT 1 FROM app_user WHERE username = ? AND id <> ? LIMIT 1;");
  stmt.bind(1, username).bind(2, exclude_id);
  return stmt.step();
}

bool UserAccountRepository::exists(Conn& conn, std::int64_t id) {
  Stmt stmt(conn, "SELECT 1 FROM app_user WHERE id = ? AND is_deleted = 0 LIMIT 1;");
  stmt.bind(1, id);
  return stmt.step();
}

void UserAccountRepository::revoke_sessions(Conn& conn, std::int64_t user_id) {
  Stmt stmt(conn, "DELETE FROM app_session WHERE user_id = ?;");
  stmt.bind(1, user_id).run();
}

std::int64_t UserAccountRepository::insert(Conn& conn, const UserInput& input, std::int64_t role_id,
                                           std::string_view hash, std::string_view at,
                                           std::string_view by) {
  Stmt stmt(conn,
            "INSERT INTO app_user (username, display_name, role_id, password_hash, status,"
            " is_deleted, created_at, created_by, updated_at, updated_by)"
            " VALUES (?, ?, ?, ?, ?, 0, ?, ?, ?, ?);");
  stmt.bind(1, input.username)
      .bind(2, input.display_name)
      .bind(3, role_id)
      .bind(4, std::string(hash))
      .bind(5, static_cast<std::int64_t>(input.active ? 1 : 0))
      .bind(6, std::string(at))
      .bind(7, std::string(by))
      .bind(8, std::string(at))
      .bind(9, std::string(by))
      .run();
  return conn.last_insert_id();
}

std::string UserAccountRepository::role_code(Conn& conn, std::int64_t id) {
  Stmt stmt(conn,
            "SELECT r.code FROM app_user u JOIN app_role r ON r.id = u.role_id"
            " WHERE u.id = ? AND u.is_deleted = 0 LIMIT 1;");
  stmt.bind(1, id);
  return stmt.step() ? stmt.text(0) : std::string{};
}

void UserAccountRepository::update(Conn& conn, std::int64_t id, const UserInput& input,
                                   std::int64_t role_id, std::string_view new_hash,
                                   std::string_view at, std::string_view by) {
  if (new_hash.empty()) {
    Stmt stmt(conn,
              "UPDATE app_user SET username = ?, display_name = ?, role_id = ?, status = ?,"
              " updated_at = ?, updated_by = ? WHERE id = ? AND is_deleted = 0;");
    stmt.bind(1, input.username)
        .bind(2, input.display_name)
        .bind(3, role_id)
        .bind(4, static_cast<std::int64_t>(input.active ? 1 : 0))
        .bind(5, std::string(at))
        .bind(6, std::string(by))
        .bind(7, id)
        .run();
    return;
  }
  Stmt stmt(conn,
            "UPDATE app_user SET username = ?, display_name = ?, role_id = ?, status = ?,"
            " password_hash = ?, must_change_password = 1, failed_count = 0, locked_until = '',"
            " updated_at = ?, updated_by = ?"
            " WHERE id = ? AND is_deleted = 0;");
  stmt.bind(1, input.username)
      .bind(2, input.display_name)
      .bind(3, role_id)
      .bind(4, static_cast<std::int64_t>(input.active ? 1 : 0))
      .bind(5, std::string(new_hash))
      .bind(6, std::string(at))
      .bind(7, std::string(by))
      .bind(8, id)
      .run();
}

std::optional<UserAuthRecord> UserLoginRepository::auth_record(Conn& conn,
                                                               std::string_view username) {
  Stmt stmt(conn,
            "SELECT u.id, u.username, u.display_name, r.code, u.status, u.must_change_password,"
            " u.created_at, u.updated_at, u.password_hash, u.failed_count"
            " FROM app_user u JOIN app_role r ON r.id = u.role_id"
            " WHERE u.username = ? AND u.is_deleted = 0 LIMIT 1;");
  stmt.bind(1, username);
  if (!stmt.step()) return std::nullopt;
  UserAuthRecord record;
  record.row = read_row(stmt);
  record.password_hash = stmt.text(8);
  record.failed_count = stmt.i64(9);
  return record;
}

std::int64_t UserLoginRepository::lock_remaining_minutes(Conn& conn, std::int64_t id) {
  Stmt lock(conn,
            "SELECT CAST((julianday(locked_until) - julianday('now', 'localtime')) * 1440 + 0.999"
            " AS INTEGER) FROM app_user WHERE id = ?;");
  lock.bind(1, id);
  return lock.step() ? lock.i64(0) : 0;
}

void UserLoginRepository::reset_failures(Conn& conn, std::int64_t id) {
  Stmt reset(conn, "UPDATE app_user SET failed_count = 0, locked_until = '' WHERE id = ?;");
  reset.bind(1, id).run();
}

void UserLoginRepository::set_failed_count(Conn& conn, std::int64_t id, std::int64_t failed) {
  Stmt bump(conn, "UPDATE app_user SET failed_count = ? WHERE id = ?;");
  bump.bind(1, failed).bind(2, id).run();
}

void UserLoginRepository::lock_account(Conn& conn, std::int64_t id, std::int64_t failed,
                                       int minutes) {
  Stmt bump(conn,
            "UPDATE app_user SET failed_count = ?, locked_until ="
            " datetime('now', 'localtime', '+" +
                std::to_string(minutes) + " minutes') WHERE id = ?;");
  bump.bind(1, failed).bind(2, id).run();
}

std::optional<std::string> UserCredentialRepository::password_hash(Conn& conn, std::int64_t id) {
  Stmt stmt(conn,
            "SELECT password_hash FROM app_user WHERE id = ? AND is_deleted = 0 LIMIT 1;");
  stmt.bind(1, id);
  if (!stmt.step()) return std::nullopt;
  return stmt.text(0);
}

void UserCredentialRepository::set_password(Conn& conn, std::int64_t id, std::string_view hash,
                                            bool force_change_on_first_set, std::string_view at,
                                            std::string_view by) {
  // 只有首次设置（原散列为空）才要求下次登录强制改密；管理员重设已有口令
  // 不再触发改密页，避免每次跑 --set-password 后登录都弹一次。
  const std::string must_change =
      force_change_on_first_set ? "CASE WHEN password_hash = '' THEN 1 ELSE 0 END" : "0";
  Stmt stmt(conn,
            "UPDATE app_user SET password_hash = ?,"
            " must_change_password = " + must_change + ","
            " failed_count = 0, locked_until = '', updated_at = ?, updated_by = ?"
            " WHERE id = ? AND is_deleted = 0;");
  stmt.bind(1, std::string(hash))
      .bind(2, std::string(at))
      .bind(3, std::string(by))
      .bind(4, id)
      .run();
}

std::optional<std::pair<std::string, std::string>>
UserCredentialRepository::credentials(Conn& conn, std::int64_t id) {
  Stmt stmt(conn,
            "SELECT username, password_hash FROM app_user WHERE id = ? AND is_deleted = 0"
            " LIMIT 1;");
  stmt.bind(1, id);
  if (!stmt.step()) return std::nullopt;
  return std::make_pair(stmt.text(0), stmt.text(1));
}

void UserCredentialRepository::change_password(Conn& conn, std::int64_t id, std::string_view hash,
                                               std::string_view at, std::string_view by) {
  Stmt stmt(conn,
            "UPDATE app_user SET password_hash = ?, must_change_password = 0, failed_count = 0,"
            " locked_until = '', updated_at = ?, updated_by = ?"
            " WHERE id = ? AND is_deleted = 0;");
  stmt.bind(1, std::string(hash))
      .bind(2, std::string(at))
      .bind(3, std::string(by))
      .bind(4, id)
      .run();
}

std::optional<std::string> UserAccountRepository::username(Conn& conn, std::int64_t id) {
  Stmt stmt(conn, "SELECT username FROM app_user WHERE id = ?;");
  stmt.bind(1, id);
  if (!stmt.step()) return std::nullopt;
  return stmt.text(0);
}

std::int64_t UserAccountRepository::count_active(Conn& conn) {
  Stmt stmt(conn, "SELECT COUNT(*) FROM app_user WHERE is_deleted = 0 AND status = 1;");
  return stmt.step() ? stmt.i64(0) : 0;
}

}  // namespace xiaotu
