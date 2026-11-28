// 导出并发闸门单测：计数限流、租约归还与非法上限兜底。

#include <iostream>
#include <memory>
#include <utility>
#include <vector>

#include "xiaotu/export_gate.h"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++failures;
  }
}

}  // namespace

int main() {
  xiaotu::ExportLimiter limiter(2);
  check(limiter.limit() == 2, "上限应为 2");
  check(limiter.in_use() == 0, "初始占用应为 0");

  xiaotu::ExportLease first(limiter);
  xiaotu::ExportLease second(limiter);
  check(first.held() && second.held(), "前两个租约应获取成功");
  check(limiter.in_use() == 2, "占用应达到上限");

  xiaotu::ExportLease third(limiter);
  check(!third.held(), "超限的租约不应获取成功");
  check(limiter.rejected() == 1, "拒绝次数应累计");
  check(limiter.in_use() == 2, "拒绝不应改变占用");

  first.release();
  check(limiter.in_use() == 1, "提前释放应归还槽位");
  xiaotu::ExportLease fourth(limiter);
  check(fourth.held(), "释放后应能重新获取");

  // 移动后原对象不再持有，析构不会重复归还。
  xiaotu::ExportLease moved(std::move(fourth));
  check(moved.held() && !fourth.held(), "移动后所有权应转移");
  moved.release();
  check(limiter.in_use() == 1, "移动对象释放后占用应回到 1");

  {
    xiaotu::ExportLease scoped(limiter);
    check(scoped.held(), "析构前应持有槽位");
  }
  check(limiter.in_use() == 1, "作用域结束应自动归还");

  second.release();
  check(limiter.in_use() == 0, "全部释放后占用应为 0");

  // 非法上限按 1 处理，避免配置错误把导出全部堵死。
  xiaotu::ExportLimiter bounded(0);
  check(bounded.limit() == 1, "limit<=0 应按 1 处理");
  xiaotu::ExportLease only(bounded);
  check(only.held(), "上限 1 时首个租约应成功");
  xiaotu::ExportLease extra(bounded);
  check(!extra.held(), "上限 1 时第二个租约应被拒绝");

  // 请求入口预占：占满闸门后入口拒绝；腾出槽位后成功，导出出口直接复用该租约。
  // 这保证缓冲型导出的重查询发生在拿到槽位之后，而不是先查完再发现没位置。
  {
    xiaotu::ExportLimiter& gate = xiaotu::report_export_limiter();
    std::vector<std::shared_ptr<xiaotu::ExportLease>> hogs;
    while (true) {
      auto lease = std::make_shared<xiaotu::ExportLease>(gate);
      if (!lease->held()) break;
      hogs.push_back(std::move(lease));
    }
    const int used = gate.in_use();
    check(used > 0, "应至少能占到一个导出槽位");
    check(!xiaotu::begin_request_export(), "闸门占满时请求入口应拒绝导出");

    hogs.pop_back();  // 腾出一个槽位
    check(xiaotu::begin_request_export(), "腾出槽位后请求入口应占槽成功");
    check(gate.in_use() == used, "入口占槽应只占一个");

    auto request_lease = xiaotu::ensure_report_export_lease();
    check(request_lease && request_lease->held(), "导出出口应复用请求入口的租约");
    check(gate.in_use() == used, "复用入口租约不应额外占槽");

    request_lease.reset();
    xiaotu::end_request_export();
    check(gate.in_use() == used - 1, "结束请求应归还入口槽位");
  }

  if (failures == 0) {
    std::cout << "export_gate_smoke 全部通过" << std::endl;
  }
  return failures == 0 ? 0 : 1;
}
