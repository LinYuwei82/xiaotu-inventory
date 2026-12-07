/* app/report_print_routes.js：各报表打印 / PDF 的目标 key 与查询串。 */
import { withQuery } from "./core_api.js";

function periodPrintRoute(q, targetKey) {
  return () =>
    withQuery("/api/print/render?target_type=REPORT&target_key=" + targetKey, q.period());
}

export function reportPrintRoutes(q) {
  return [
    [
      "print-balance",
      () =>
        withQuery(
          "/api/print/render?target_type=REPORT&target_key=stock-balance",
          q.balance()
        ),
    ],
    [
      "print-ledger",
      () =>
        withQuery(
          "/api/print/render?target_type=REPORT&target_key=stock-ledger",
          q.ledger() + "&limit=100000"
        ),
    ],
    ["print-flows", periodPrintRoute(q, "goods-flow")],
    ["print-summary", periodPrintRoute(q, "inventory-summary")],
    ["print-profit", periodPrintRoute(q, "sales-profit")],
    [
      "print-purchase-detail",
      () =>
        withQuery(
          "/api/print/render?target_type=REPORT&target_key=purchase-detail",
          q.purchase() + "&limit=100000"
        ),
    ],
    [
      "print-purchase-summary",
      () =>
        withQuery(
          "/api/print/render?target_type=REPORT&target_key=purchase-summary-" + q.purchaseBy(),
          q.purchase()
        ),
    ],
    [
      "print-other-flow",
      () =>
        withQuery(
          "/api/print/render?target_type=REPORT&target_key=other-flow-summary",
          q.otherFlow()
        ),
    ],
    [
      "print-aging",
      () =>
        "/api/print/render?target_type=REPORT&target_key=ar-ap-aging&direction=" + q.direction(),
    ],
    [
      "print-fund",
      () =>
        withQuery(
          "/api/print/render?target_type=REPORT&target_key=fund-ledger",
          q.period() + "&account_id=" + encodeURIComponent(q.fundAccount() || "0")
        ),
    ],
  ];
}
