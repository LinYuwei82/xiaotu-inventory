/* app/report_tables.js：报表页骨架（筛选区、各报表卡片与导出 / 打印按钮）。 */
import {
  agingReportCardHtml,
  fundReportCardsHtml,
  goodsFlowReportCardHtml,
  inventorySummaryReportCardHtml,
  otherFlowReportCardHtml,
  profitReportCardHtml,
  purchaseReportCardHtml,
  reportPageHeadHtml,
  stockBalanceReportCardHtml,
  stockLedgerReportCardHtml,
} from "./report_page_cards.js";

export function reportPageHtml(today, profitAllowed) {
  return [
    reportPageHeadHtml(today),
    fundReportCardsHtml(),
    stockBalanceReportCardHtml(),
    stockLedgerReportCardHtml(),
    goodsFlowReportCardHtml(),
    inventorySummaryReportCardHtml(),
    profitAllowed ? profitReportCardHtml() : "",
    purchaseReportCardHtml(),
    otherFlowReportCardHtml(),
    agingReportCardHtml(),
  ].join("");
}
