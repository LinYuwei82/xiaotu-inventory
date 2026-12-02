// native_io 异步 IPC 共享层单测：线程池固定大小、同 key 串行、取消/完成竞态、
// 以及 24MB 级任务执行期间调用线程仍能持续调度（消息泵保持响应的最小证据）。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "native_io_ipc.h"

namespace {

int g_failures = 0;

void expect(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++g_failures;
}

bool wait_until(const std::function<bool()>& predicate, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    if (predicate()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return predicate();
}

void test_parallel_distinct_keys() {
  xiaotu::host::SerialTaskRunner runner(4);
  std::atomic<int> running{0};
  std::atomic<int> peak{0};
  std::atomic<int> finished{0};
  constexpr int kTasks = 4;

  for (int i = 0; i < kTasks; ++i) {
    runner.post("key-" + std::to_string(i), [&running, &peak, &finished] {
      const int now = ++running;
      int observed = peak.load();
      while (now > observed && !peak.compare_exchange_weak(observed, now)) {
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(120));
      --running;
      ++finished;
    });
  }

  expect(wait_until([&finished] { return finished.load() == kTasks; },
                    std::chrono::milliseconds(3000)),
         "不同 key 的任务应在 3 秒内完成");
  expect(peak.load() >= 2, "不同 key 的任务应能并行执行（峰值并发 >= 2）");
}

void test_same_key_serial() {
  xiaotu::host::SerialTaskRunner runner(4);
  std::atomic<int> running{0};
  std::atomic<int> peak{0};
  std::atomic<int> finished{0};
  std::mutex order_mutex;
  std::vector<int> order;

  for (int i = 0; i < 5; ++i) {
    runner.post("same-file", [&, i] {
      const int now = ++running;
      int observed = peak.load();
      while (now > observed && !peak.compare_exchange_weak(observed, now)) {
      }
      {
        std::lock_guard<std::mutex> lock(order_mutex);
        order.push_back(i);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
      --running;
      ++finished;
    });
  }

  expect(wait_until([&finished] { return finished.load() == 5; },
                    std::chrono::milliseconds(3000)),
         "同 key 的 5 个任务应在 3 秒内完成");
  expect(peak.load() == 1, "同一文件路径的命令必须串行，峰值并发应为 1");
  std::lock_guard<std::mutex> lock(order_mutex);
  expect(order.size() == 5, "同 key 的任务不应丢失");
  for (size_t i = 0; i < order.size(); ++i) {
    expect(order[i] == static_cast<int>(i), "同 key 的任务应按提交顺序执行");
  }
}

void test_registry_cancel_and_finish() {
  xiaotu::host::NativeIoRequestRegistry registry;
  auto request = registry.begin("req-1", "openFile");
  expect(request != nullptr, "合法 request_id 应登记成功");
  expect(registry.begin("req-1", "openFile") == nullptr, "重复 request_id 必须拒绝");
  expect(registry.is_live("req-1"), "未取消的请求应处于存活状态");
  expect(registry.cancel("req-1"), "取消在途请求应成功");
  expect(!registry.is_live("req-1"), "取消后请求不再存活");
  expect(registry.finish("req-1") == nullptr, "取消后的完成结果必须丢弃");

  auto live = registry.begin("req-2", "saveFile");
  expect(live != nullptr, "第二个 request_id 应登记成功");
  auto finished = registry.finish("req-2");
  expect(finished != nullptr && finished->id == "req-2", "正常完成应返回请求状态");
  expect(registry.finish("req-2") == nullptr, "重复完成必须返回空");
  expect(registry.size() == 0, "完成/取消后注册表应清空");
}

void test_large_task_keeps_caller_responsive() {
#ifdef _WIN32
  // Windows 默认计时器精度约 15.6ms，5ms sleep 实际会变成约 15ms，
  // 导致同样 150ms 内的心跳次数远低于 15。测试临时提升到 1ms，
  // 让它验证的是“调用线程仍在被调度”，而不是 Windows 的计时器粒度。
  timeBeginPeriod(1);
#endif
  xiaotu::host::SerialTaskRunner runner(2);
  std::atomic<bool> started{false};
  std::atomic<bool> finished{false};

  runner.post("large-file", [&started, &finished] {
    started.store(true);
    // 24MB 级工作：分配 + 逐块处理，模拟整文件读取后的 base64 前处理。
    std::vector<unsigned char> data(24u * 1024u * 1024u, 0xA5);
    unsigned long long checksum = 0;
    for (size_t i = 0; i < data.size(); i += 4096) checksum += data[i];
    std::string encoded;
    encoded.reserve(data.size() * 4 / 3 + 4);
    static const char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i + 2 < data.size(); i += 3) {
      const unsigned int chunk = (static_cast<unsigned int>(data[i]) << 16) |
                                 (static_cast<unsigned int>(data[i + 1]) << 8) |
                                 static_cast<unsigned int>(data[i + 2]);
      encoded.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
      encoded.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
      encoded.push_back(kAlphabet[(chunk >> 6) & 0x3F]);
      encoded.push_back(kAlphabet[chunk & 0x3F]);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    expect(checksum != 0, "24MB 任务应实际处理数据");
    expect(!encoded.empty(), "24MB 任务应产出编码数据");
    finished.store(true);
  });

  expect(wait_until([&started] { return started.load(); }, std::chrono::milliseconds(1000)),
         "大任务应在线程池中启动");
  const auto begin = std::chrono::steady_clock::now();
  int ticks = 0;
  while (!finished.load() &&
         std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(3000)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    ++ticks;
  }
  const double elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
  std::printf("large-task: caller ticks=%d elapsed=%.1fms\n", ticks, elapsed);
  expect(finished.load(), "大任务应在 3 秒内完成");
  // GitHub 托管 macOS runner 是 VM，sleep_for(5ms) 实测过冲约 8 倍（367ms 仅 9 次
  // 心跳），心跳绝对次数随环境骤降——与上面 Windows 计时器粒度是同一类问题。
  // 判定改为自适应阈值：调用线程只要获得多次调度即认为未被大任务独占；
  // 被完全阻塞的调用线程只会得到 1 次（首次 sleep 直到任务结束才返回）。
  // (std::max) 加括号：windows.h 未定义 NOMINMAX 时 max 是宏，直接调用会展开成语法错误
  const int min_ticks = (std::max)(3, static_cast<int>(elapsed / 100.0));
  expect(ticks >= min_ticks, "大任务执行期间调用线程应持续获得调度");
  expect(elapsed >= 100.0, "大任务应占用可观测的非零时间");
#ifdef _WIN32
  timeEndPeriod(1);
#endif
}

}  // namespace

int main() {
  test_parallel_distinct_keys();
  test_same_key_serial();
  test_registry_cancel_and_finish();
  test_large_task_keeps_caller_responsive();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d native_io IPC test(s) failed\n", g_failures);
    return 1;
  }
  std::printf("native_io IPC tests passed\n");
  return 0;
}
