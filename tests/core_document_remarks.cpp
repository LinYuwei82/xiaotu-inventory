#include "core_stage.h"

namespace xiaotu::test_core {

void stage_document_remarks(MainFixture& f, SharedState& state) {
      auto& items = f.items;
      auto& documents = f.documents;
      auto& warehouse_list = f.warehouse_list;
      // 表头备注：往返、审核后保留、超长拒绝（按 UTF-8 码点而不是字节）、空值可选。
      {
        auto remark_item =
            items.create(xiaotu::gen::ItemRow{.code = "RMK1", .name = "备注商品"});
        xiaotu::DocInput remark_input;
        remark_input.doc_type = "PUR_IN";
        remark_input.warehouse_id = warehouse_list.at(0).id;
        remark_input.doc_date = kToday;
        remark_input.partner = "备注供应商";
        remark_input.lines.push_back(
            xiaotu::DocLineInput{.item_id = remark_item.id, .qty = q(1), .price_cents = 100});
        remark_input.remark = "首次备注";
        const auto remark_draft = documents.save_draft(remark_input);
        check(documents.detail(remark_draft.id).remark == "首次备注", "草稿应保存表头备注");
        remark_input.remark = "改后备注";
        documents.update_draft(remark_draft.id, remark_input);
        check(documents.detail(remark_draft.id).remark == "改后备注", "草稿应可修改表头备注");
        documents.approve(remark_draft.id);
        check(documents.detail(remark_draft.id).remark == "改后备注", "审核不应丢失表头备注");

        // 200 个汉字（UTF-8 下 600 字节）应通过：上限按码点计，不按字节计。
        std::string max_remark;
        for (int i = 0; i < 200; ++i) max_remark += "备";
        remark_input.remark = max_remark;
        const auto max_draft = documents.save_draft(remark_input);
        check(documents.detail(max_draft.id).remark == max_remark &&
                  documents.detail(max_draft.id).remark.size() == 600,
              "200 个汉字备注应完整保存");

        remark_input.remark = max_remark + "备";
        bool remark_rejected = false;
        try {
          documents.save_draft(remark_input);
        } catch (const xiaotu::AppError& error) {
          remark_rejected = error.code() == "INVALID_INPUT" &&
                            std::string(error.what()).find("200") != std::string::npos;
        }
        check(remark_rejected, "超过 200 个字符的备注应明确拒绝");

        remark_input.remark = "";
        const auto empty_draft = documents.save_draft(remark_input);
        check(documents.detail(empty_draft.id).remark.empty(), "备注为空应可正常保存");
        items.remove(remark_item.id);
      }
}

}  // namespace xiaotu::test_core
