#include "core_stage.h"

namespace xiaotu::test_core {

struct PrintTemplateContext {
  xiaotu::PrintTemplateService service;
  const xiaotu::PrintTargetDef* ledger_target;
  xiaotu::PrintTemplate builtin;
  xiaotu::PrintTemplate base;
  explicit PrintTemplateContext(MainFixture& f)
      : service(f.db),
        ledger_target(xiaotu::find_print_target("REPORT", "stock-ledger")),
        builtin(service.resolve("REPORT", "stock-ledger")) {
    base.code = "PT-LEDGER";
    base.name = "流水打印";
    base.target_type = "REPORT";
    base.target_key = "stock-ledger";
    base.is_default = true;
    base.header_text = "测试单位";
    base.columns = {
        {.column_key = "biz_time", .position = 1, .visible = true},
        {.column_key = "item_name", .position = 2, .visible = true},
    };
  }
};

static void check_default_and_versioning(PrintTemplateContext& c) {
  auto& service = c.service;
  const auto created = service.create(c.base);
  check(created.id > 0 && created.version == 1 && created.is_default, "应能创建默认模板");
  check(service.resolve("REPORT", "stock-ledger").id == created.id,
        "目标默认模板应优先于内置默认");
  auto second = c.base;
  second.code = "PT-LEDGER-2";
  second.name = "流水打印二";
  const auto created2 = service.create(second);
  check(!service.get(created.id).is_default && service.get(created2.id).is_default,
        "同一目标只应保留一个默认模板");
  const auto switched = service.set_default(created.id);
  check(switched.is_default && !service.get(created2.id).is_default, "切换默认应取消旧默认");
  auto stale = switched;
  stale.version = 0;
  bool conflict = false;
  try {
    service.update(created.id, stale);
  } catch (const xiaotu::AppError& error) {
    conflict = error.code() == "VERSION_CONFLICT";
  }
  check(conflict, "版本不一致应拒绝更新");
  auto edited = service.get(created.id);
  edited.name = "流水打印（改）";
  edited.columns.at(1).visible = false;
  const auto saved = service.update(created.id, edited);
  check(saved.version == edited.version + 1 && saved.name == "流水打印（改）",
        "版本一致时应更新并递增版本");
  const auto rendered = xiaotu::resolved_print_columns(saved);
  check(rendered.size() == 1 && rendered.front().def.key == "biz_time",
        "隐藏列不应进入渲染列");
  service.remove(created.id);
  service.remove(created2.id);
}

static void check_invalid_columns_and_targets(PrintTemplateContext& c) {
  auto hand_made = c.builtin;
  hand_made.columns.push_back({.column_key = "removed-column", .position = 99, .visible = true});
  check(xiaotu::resolved_print_columns(hand_made).size() == c.ledger_target->columns.size(),
        "渲染时应跳过目标中已不存在的列");
  auto unknown = c.base;
  unknown.code = "PT-BAD-COLUMN";
  unknown.columns = {{.column_key = "hack", .position = 1, .visible = true}};
  bool bad_column = false;
  try {
    c.service.create(unknown);
  } catch (const xiaotu::AppError& error) {
    bad_column = error.code() == "INVALID_INPUT";
  }
  check(bad_column, "未知列应在保存时拒绝");
  unknown = c.base;
  unknown.code = "PT-BAD-TARGET";
  unknown.target_key = "not-exist";
  bool bad_target = false;
  try {
    c.service.create(unknown);
  } catch (const xiaotu::AppError& error) {
    bad_target = error.code() == "INVALID_INPUT";
  }
  check(bad_target, "未知目标应在保存时拒绝");
}

static void check_fallback_and_cross_target(PrintTemplateContext& c) {
  check(c.service.resolve("REPORT", "stock-ledger").id == 0,
        "删除默认模板后应回退到内置默认");
  check(c.service.list("REPORT", "stock-ledger").empty(), "软删除后列表应为空");
  check(c.service.resolve("REPORT", "stock-ledger", 99999999).id == 0,
        "显式模板不存在时应回退内置默认");
  auto cross = c.base;
  cross.code = "PT-CROSS";
  cross.name = "跨目标模板";
  cross.is_default = false;
  const auto created = c.service.create(cross);
  const auto mismatched = c.service.resolve("REPORT", "stock-balance", created.id);
  check(mismatched.id == 0 && mismatched.target_key == "stock-balance",
        "显式模板与目标不匹配时应回退该目标的内置默认");
  c.service.remove(created.id);
}

static void check_field_ranges(PrintTemplateContext& c) {
  const auto rejects = [&](const xiaotu::PrintTemplate& candidate) {
    try {
      c.service.create(candidate);
    } catch (const xiaotu::AppError& error) {
      return error.code() == "INVALID_INPUT";
    }
    return false;
  };
  auto candidate = c.base;
  candidate.code = "PT-RANGE-MARGIN";
  candidate.margin_mm = 51;
  check(rejects(candidate), "页边距超过 50mm 应拒绝");
  candidate = c.base;
  candidate.code = "PT-RANGE-FONT";
  candidate.font_size_pt = 5;
  check(rejects(candidate), "字号小于 6pt 应拒绝");
  candidate = c.base;
  candidate.code = "PT-RANGE-PAPER";
  candidate.page_size = "CUSTOM";
  check(rejects(candidate), "自定义纸张未填宽高应拒绝");
  candidate = c.base;
  candidate.code = "PT-RANGE-HEADER";
  candidate.header_text = std::string(501, 'x');
  check(rejects(candidate), "页眉超过 500 字符应拒绝");
  candidate = c.base;
  candidate.code = "PT-RANGE-WIDTH";
  candidate.columns.at(0).width_mm = 501;
  check(rejects(candidate), "列宽超过 500mm 应拒绝");
  candidate = c.base;
  candidate.code = "PT-RANGE-DUP";
  candidate.columns.push_back({.column_key = "biz_time", .position = 3, .visible = true});
  check(rejects(candidate), "同一模板重复列应拒绝");
}

void stage_print_templates(MainFixture& f, SharedState&) {
  PrintTemplateContext c(f);
  // 社区版打印模板上限为 1，多模板行为只在额度足够的版本里验证。
  if (xiaotu::EditionPolicy::instance().limit("max_print_templates") <= 2) return;
  check_default_and_versioning(c);
  check_invalid_columns_and_targets(c);
  check_fallback_and_cross_target(c);
  check_field_ranges(c);
}

}  // namespace xiaotu::test_core
