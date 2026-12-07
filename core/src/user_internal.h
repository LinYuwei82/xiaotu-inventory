#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/user_service.h"

namespace xiaotu {

// 登录校验需要的最小用户记录（含散列与失败计数）。
struct UserAuthRecord {
  UserRow row;
  std::string password_hash;
  std::int64_t failed_count = 0;
};

// 用户档案与会话失效：调用方必须传入当前事务的 Conn。
struct UserAccountRepository {
  static std::vector<UserRow> list(Conn& conn);
  static std::optional<UserRow> get(Conn& conn, std::int64_t id);
  static std::optional<UserRow> find_by_username(Conn& conn, std::string_view username);
  static std::int64_t role_id(Conn& conn, std::string_view role);
  static std::string role_code(Conn& conn, std::int64_t id);

  static bool username_taken(Conn& conn, std::string_view username,
                             std::int64_t exclude_id);
  static bool exists(Conn& conn, std::int64_t id);
  static void revoke_sessions(Conn& conn, std::int64_t user_id);

  static std::int64_t insert(Conn& conn, const UserInput& input, std::int64_t role_id,
                             std::string_view hash, std::string_view at,
                             std::string_view by);
  static void update(Conn& conn, std::int64_t id, const UserInput& input,
                     std::int64_t role_id, std::string_view new_hash,
                     std::string_view at, std::string_view by);

  static std::optional<std::string> username(Conn& conn, std::int64_t id);
  static std::int64_t count_active(Conn& conn);
};

// 登录认证快照、失败计数与账号锁定。
struct UserLoginRepository {
  static std::optional<UserAuthRecord> auth_record(Conn& conn, std::string_view username);
  static std::int64_t lock_remaining_minutes(Conn& conn, std::int64_t id);
  static void reset_failures(Conn& conn, std::int64_t id);
  static void set_failed_count(Conn& conn, std::int64_t id, std::int64_t failed);
  static void lock_account(Conn& conn, std::int64_t id, std::int64_t failed,
                           int minutes);
};

// 口令散列读取、管理员重置与本人修改。
struct UserCredentialRepository {
  static std::optional<std::string> password_hash(Conn& conn, std::int64_t id);
  static void set_password(Conn& conn, std::int64_t id, std::string_view hash,
                           bool force_change_on_first_set, std::string_view at,
                           std::string_view by);
  static std::optional<std::pair<std::string, std::string>> credentials(
      Conn& conn, std::int64_t id);
  static void change_password(Conn& conn, std::int64_t id, std::string_view hash,
                              std::string_view at, std::string_view by);
};

}  // namespace xiaotu
