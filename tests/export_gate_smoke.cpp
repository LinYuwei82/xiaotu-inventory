// 导出并发闸门单测：计数限流、租约归还与非法上限兜底。

#include <iostream>
#include <utility>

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

  if (failures == 0) {
    std::cout << "export_gate_smoke 全部通过" << std::endl;
  }
  return failures == 0 ? 0 : 1;
}
