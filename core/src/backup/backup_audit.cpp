#include "backup_internal.h"

#include "xiaotu/audit.h"
#include "xiaotu/log.h"

namespace xiaotu::backup_detail {

void audit_backup(Db& db, bool success, std::string_view tag, std::string_view detail) {
  try {
    db.write([&](Conn& connection) {
      audit_write(connection, "backup", "database", 0, tag,
                  success ? detail : ("失败：" + std::string(detail)));
    });
  } catch (const std::exception& error) {
    log_warn(std::string("备份审计写入失败：") + error.what());
  }
}

} // namespace xiaotu::backup_detail
