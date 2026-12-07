/* app/report.js：经营报表页入口，负责页面骨架、上下文与加载编排。 */
import { editionAllows } from "./core_state.js";
import { reportPageHtml } from "./report_tables.js";
import { createReportContext } from "./report_context.js";
import { reloadReport } from "./report_data.js";
import { bindReportEvents } from "./report_events.js";

export async function reportPage(mount) {
  const today = new Date().toISOString().slice(0, 10);
  const profitAllowed = editionAllows("report.profit");
  mount.innerHTML = reportPageHtml(today, profitAllowed);
  const ctx = createReportContext(mount, profitAllowed);
  ctx.reload = () => reloadReport(ctx);
  bindReportEvents(ctx);
  await ctx.reload();
}
