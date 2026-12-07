#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_print_company(ApiContext& api, ApiState& state) {
  auto& client = *api.client;
  const bool community = api.community;
  // 模板抬头为空时，打印用公司名称兜底。
  const auto printed = client.Get("/api/print/render?target_type=REPORT&target_key=sales-profit");
  if (community) {
    check(printed && printed->status == 403 &&
              printed->body.find("FEATURE_UNAVAILABLE") != std::string::npos,
          "社区版销售毛利打印应明确拒绝");
  } else {
    check(printed && printed->status == 200, "打印渲染应返回 200");
  }
  if (!community && printed) {
    const auto render = nlohmann::json::parse(printed->body);
    check(render.value("header_text", "") == "冒烟公司",
          "模板抬头为空时应默认打印公司名称");
    // 版式布局由服务端一次算清，页面 / 打印 / PDF 共用同一份数字。
    check(render.contains("layout"), "打印渲染应返回共享的版式布局");
    if (render.contains("layout")) {
      const auto& layout = render["layout"];
      check(layout.value("width_mm", 0) == 210 && layout.value("height_mm", 0) == 297 &&
                layout.value("page_size", "") == "A4",
            "内置模板的布局应为 A4 210×297mm");
      check(layout.value("table_width_mm", 0) == 150 &&
                layout.value("printable_width_mm", 0) == 186 &&
                layout.value("scale_percent", 0) == 100,
            "销售毛利 150mm 在 A4 上应 100% 输出");
      check(layout.value("warn", "") == "none", "宽度足够时不应告警");
    }
  }

}

}  // namespace xiaotu::test_api
