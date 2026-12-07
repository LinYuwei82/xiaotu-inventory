#include "core_stage.h"

namespace xiaotu::test_core {

void stage_measurement_units(MainFixture& f, SharedState& state) {
      auto& items = f.items;
      auto& units = f.units;
      auto& bottled = state.bottled;
      // 计量单位档案：商品引用档案时回填名称快照，老数据 unit_id=0 继续按文本读取。
      check(units.list().size() == 7, "迁移应内置 7 个计量单位");
      bottled =
          items.create(xiaotu::gen::ItemRow{.code = "U001", .name = "瓶装商品", .unit_id = 2});
      check(bottled.unit == "瓶", "商品应引用单位档案并回填单位名称");
      bool bad_unit_rejected = false;
      try {
        items.create(xiaotu::gen::ItemRow{.code = "U002", .name = "错误单位商品", .unit_id = 999999});
      } catch (const xiaotu::AppError& error) {
        bad_unit_rejected = error.code() == "NOT_FOUND";
      }
      check(bad_unit_rejected, "引用不存在的计量单位应被拒绝");
      const auto bottled_updated =
          items.update(bottled.id, xiaotu::gen::ItemRow{.code = "U001",
                                                       .name = "瓶装商品（改名）",
                                                       .unit_id = 2});
      check(bottled_updated.name == "瓶装商品（改名）" && bottled_updated.unit == "瓶",
            "商品更新应保留单位引用");
}

}  // namespace xiaotu::test_core
