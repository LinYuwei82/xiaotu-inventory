#include "core_stage.h"

namespace xiaotu::test_core {

void stage_audit_log(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      // 审计日志：关键写操作都留痕，且能回答谁/何时/对象/动作。
      const auto audit_rows = xiaotu::audit_recent(db, 500);
      const auto has_audit = [&audit_rows](const std::string& action, const std::string& entity) {
        for (const auto& row : audit_rows) {
          if (row.action == action && row.entity == entity && !row.actor.empty() &&
              !row.at.empty()) {
            return true;
          }
        }
        return false;
      };
      check(has_audit("create", "item"), "主数据新增应写审计日志");
      check(has_audit("update", "item"), "主数据修改应写审计日志");
      check(has_audit("delete", "item"), "主数据删除应写审计日志");
      check(has_audit("create", "supplier"), "供应商新增应写审计日志");
      check(has_audit("create", "user"), "用户变更应写审计日志");
      check(has_audit("approve", "document"), "单据审核应写审计日志");
      check(has_audit("save_draft", "document"), "单据存草稿应写审计日志");
      check(has_audit("update_draft", "document"), "草稿编辑应写审计日志");
      check(has_audit("delete_draft", "document"), "草稿删除应写审计日志");
      check(has_audit("reverse", "document"), "反审核应写审计日志");

      // 打印模板：列白名单、默认唯一、软删除回退与乐观锁。
      xiaotu::PrintTemplateService templates(db);
      check(xiaotu::print_targets().size() == 25, "打印目标应包含 11 种单据与 14 张报表");
}

}  // namespace xiaotu::test_core
