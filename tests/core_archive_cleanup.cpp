#include "core_stage.h"

namespace xiaotu::test_core {

void stage_archive_cleanup(MainFixture& f, SharedState& state) {
      auto& items = f.items;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& item = state.item;
      auto& categorized = state.categorized;
      auto& purchased = state.purchased;
      auto& supplier = state.supplier;
      auto& supplier_item = state.supplier_item;
      auto& bottled = state.bottled;
      auto& customer = state.customer;
      auto& sales_item = state.sales_item;
      auto& report_item = state.report_item;
      auto& edge_supplier = state.edge_supplier;
      auto& edge_stock_supplier = state.edge_stock_supplier;
      auto& only_return = state.only_return;
      auto& higher_return = state.higher_return;
      auto& equal_qty = state.equal_qty;
      auto& returned = state.returned;
      auto& sales_returned = state.sales_returned;
      auto& draft_item = state.draft_item;
      auto& decimal_item = state.decimal_item;
      items.remove(draft_item.id);
      items.remove(sales_returned.id);
      items.remove(returned.id);
      items.remove(purchased.id);
      items.remove(item.id);
      items.remove(supplier_item.id);
      items.remove(bottled.id);
      items.remove(sales_item.id);
      items.remove(report_item.id);
      items.remove(only_return.id);
      items.remove(higher_return.id);
      items.remove(equal_qty.id);
      items.remove(decimal_item.id);
      suppliers.remove(supplier.id);
      suppliers.remove(edge_supplier.id);
      suppliers.remove(edge_stock_supplier.id);
      customers.remove(customer.id);
      items.remove(categorized.id);
      check(items.list().empty(), "软删除后列表中不应再出现该商品");
}

}  // namespace xiaotu::test_core
