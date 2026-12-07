// 顺序编排入口：共享主库阶段通过 MainFixture/SharedState 显式传递状态。
#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include <iostream>

#include "core_stage.h"

namespace xiaotu::test_core {
void run_all_core_stages(MainFixture& fixture, SharedState& shared, const fs::path& dir);
}

using namespace xiaotu::test_core;

int main() {
#if defined(_WIN32)
  const long process_id = _getpid();
#else
  const long process_id = ::getpid();
#endif
  const fs::path dir = fs::temp_directory_path() / ("xiaotu-smoke-" + std::to_string(process_id));
  try {
    fs::remove_all(dir);
    xiaotu::Db db(dir / "app.db", 2);
    xiaotu::migrate(db);
    check(db.schema_version() == 40, "迁移后 schema 版本应为 40");
    stage_random_tokens();
    stage_db_pool_timeouts(dir);
    stage_durable_transactions(dir);
    stage_empty_partner_migration(db);
    stage_migration_chain(dir);
    MainFixture fixture(db);
    SharedState shared;
    check(fixture.warehouse_list.size() == 1, "应内置一个默认仓库");
    check(fixture.warehouse_list.at(0).code == "MAIN", "默认仓库编码应为 MAIN");
    run_all_core_stages(fixture, shared, dir);
  } catch (const std::exception& error) {
    std::cerr << "异常: " << error.what() << std::endl;
    ++xiaotu::test_support::failure_count();
  }
  fs::remove_all(dir);
  if (xiaotu::test_support::failure_count() == 0) std::cout << "core_smoke: OK" << std::endl;
  return xiaotu::test_support::failure_count() == 0 ? 0 : 1;
}
