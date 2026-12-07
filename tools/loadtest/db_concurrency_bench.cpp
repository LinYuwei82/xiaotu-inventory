// 数据库并发结构压测器（真实引擎版）。
//
// 直接链接仓库的 xiaotu_core，用真实 Db / DocumentEngine / StockService 跑：
//   - 写：DocumentEngine::save_and_approve("SAL_OUT")，即「保存并审核的销售出库单」，
//         走 Db::write_durable（BEGIN IMMEDIATE + synchronous=FULL 提交）；
//   - 读：StockService::balances / StockService::ledger / DocumentEngine::list_page，
//         走 Db::read（4 条只读连接池）。
// 不改连接结构、不改业务代码，只做参数化的并发与时长。
//
// 用法见 tools/loadtest/run_db_concurrency_bench.sh。单阶段输出人类可读表，
// 另输出一行 "RESULT {json}" 便于脚本汇总。

#include <exception>
#include <iostream>
#include <string>

#include "xiaotu/db.h"
#include "xiaotu/migrations.h"

#include "db_concurrency_bench/args.h"
#include "db_concurrency_bench/durability_probe.h"
#include "db_concurrency_bench/options.h"
#include "db_concurrency_bench/output.h"
#include "db_concurrency_bench/phase.h"
#include "db_concurrency_bench/seed.h"
#include "db_concurrency_bench/workspace.h"

int main(int argc, char** argv) {
  db_bench::Options options;
  try {
    if (!db_bench::parse_args(argc, argv, options)) return 0;
  } catch (const std::exception& error) {
    std::cerr << "参数错误: " << error.what() << "\n";
    return 2;
  }
  if (db_bench::invalid_options(options)) {
    std::cerr << "参数非法：duration>0、warmup>=0、lines>=1、items>=1\n";
    return 2;
  }

  const db_bench::fs::path work_dir = db_bench::make_work_dir(options);
  const db_bench::fs::path template_path = work_dir / "template.db";
  const db_bench::fs::path probe_path = work_dir / "durability-probe.db";
  db_bench::prepare_work_dir(work_dir, template_path, probe_path);

  std::cout << "schema=" << xiaotu::target_schema_version() << " items=" << options.items
            << " lines=" << options.lines << " seed_docs=" << options.seed_docs << "\n";
  db_bench::seed_template(template_path, options);
  db_bench::durability_probe(probe_path, std::cout);
  for (const auto& phase : options.phases) {
    const db_bench::PhaseResult result =
        db_bench::run_phase(options, phase.first, phase.second, template_path, work_dir);
    db_bench::print_phase(result, options.duration);
  }

  if (!options.keep_db) db_bench::cleanup_work_dir(work_dir, template_path, probe_path);
  return 0;
}
