#include "api_test_support.h"

int main() {
  using namespace xiaotu::test_api;
  const fs::path root = fs::temp_directory_path() / "xiaotu-api-smoke";
  try {
    fs::remove_all(root);
    {
      ApiContext api(root / "server", "", true);
      ApiState state;
  stage_health(api, state);
  stage_backup_health(api, state);
  stage_login_backup(api, state);
  stage_lockout_password(api, state);
  stage_items_barcodes(api, state);
  stage_invalid_export(api, state);
  stage_export_stream(api, state);
  stage_export_columns(api, state);
  stage_document_list(api, state);
  stage_quantity_validation(api, state);
  stage_document_remarks(api, state);
  stage_request_audit(api, state);
  stage_edition_quota(api, state);
  stage_settings(api, state);
  stage_cost_basis(api, state);
  stage_purchase_report(api, state);
  stage_print_company(api, state);
  stage_diagnostics(api, state);
  stage_proxy_origin(api, state);
      api.http->stop();
    }
    run_local_mode(root / "local");
    fs::remove_all(root);
  } catch (const std::exception& error) {
    std::cerr << "异常: " << error.what() << std::endl;
    ++xiaotu::test_support::failure_count();
  }
  if (xiaotu::test_support::failure_count() != 0) {
    std::cerr << xiaotu::test_support::failure_count() << " 项失败" << std::endl;
    return 1;
  }
  std::cout << "api_smoke 通过" << std::endl;
  return 0;
}
