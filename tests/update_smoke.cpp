#include <iostream>

#include "update_test_support.h"

int main() {
  using namespace xiaotu::test_update;
  stage_version();
  stage_manifest();
  stage_evaluate();
  stage_mandatory();
  stage_rollout();
  stage_retry_version();
  stage_intermediate();
  V2Context v2;
  stage_v2_parse(v2);
  stage_v2_artifacts(v2);
  stage_v2_evaluate(v2);
  stage_v2_zero(v2);
  stage_v2_whitelist(v2);
  stage_v2_rollout_modes(v2);
  stage_state_machine();

  if (failures() == 0) {
    std::cout << "update_smoke 全部通过" << std::endl;
  }
  return failures() == 0 ? 0 : 1;
}
