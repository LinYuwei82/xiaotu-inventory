#pragma once

#include "xiaotu/report_service.h"

namespace xiaotu::test_support {

// 测试装配根：只持有各报表服务，不转发查询方法。
struct ReportBundle {
  explicit ReportBundle(Db& db)
      : stock(db), sales(db), purchase(db), finance(db), dashboard(db) {}

  StockReportService stock;
  SalesReportService sales;
  PurchaseReportService purchase;
  FinanceReportService finance;
  DashboardService dashboard;
};

}  // namespace xiaotu::test_support
