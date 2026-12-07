#include "core_stage.h"

namespace xiaotu::test_core {

void stage_cost_recalc(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& ordered = state.ordered;
      // 成本重算只读核对：健康数据应无差异，篡改账面金额后应报出差异。
      xiaotu::CostRecalcService cost_recalc(db);
      const auto healthy = cost_recalc.recalculate();
      check(healthy.ledger_rows > 0, "重算应读取到库存流水");
      check(healthy.qty_difference_count == 0, "健康数据重算数量应一致");
      check(healthy.difference_count == 0, "健康数据重算金额应无差异");

      db.write([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn,
                  "UPDATE stock_balance SET amount_cents = amount_cents + 12345"
                  " WHERE item_id = ?;");
        stmt.bind(1, ordered.id).run();
      });
      const auto tampered = cost_recalc.recalculate(ordered.id);
      check(tampered.difference_count >= 1, "篡改账面金额后应报出差异");
      check(tampered.differences.at(0).amount_diff_cents == -12345,
            "差异应为重算金额减账面金额");

      // 运行日志：级别过滤、落盘与按大小滚动。
      const auto log_dir = std::filesystem::temp_directory_path() / "xiaotu-log-smoke";
      std::filesystem::remove_all(log_dir);
      xiaotu::init_logging(xiaotu::LogOptions{.directory = log_dir,
                                              .level = xiaotu::LogLevel::Info,
                                              .max_bytes = 2048,
                                              .keep_files = 2});
      xiaotu::log_debug("debug-should-be-filtered");
      xiaotu::log_info("info-visible");
      xiaotu::log_warn("warn-visible");
      xiaotu::shutdown_logging();
      {
        std::ifstream in(log_dir / "app.log", std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in),
                               std::istreambuf_iterator<char>()};
        check(text.find("[INFO]") != std::string::npos &&
                  text.find("info-visible") != std::string::npos,
              "INFO 日志应落盘");
        check(text.find("warn-visible") != std::string::npos, "WARN 日志应落盘");
        check(text.find("debug-should-be-filtered") == std::string::npos,
              "默认级别应过滤 DEBUG");
      }
      xiaotu::init_logging(xiaotu::LogOptions{.directory = log_dir,
                                              .level = xiaotu::LogLevel::Debug,
                                              .max_bytes = 1024,
                                              .keep_files = 2});
      for (int index = 0; index < 200; ++index) {
        xiaotu::log_info("rolling-line-" + std::to_string(index) +
                         " ................................................");
      }
      xiaotu::shutdown_logging();
      check(std::filesystem::exists(log_dir / "app.log.1"), "日志超限应滚动出 app.log.1");
      std::filesystem::remove_all(log_dir);
}

}  // namespace xiaotu::test_core
