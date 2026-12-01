#pragma once

// 壳与前端之间 native_io 异步 IPC 的共享基础设施。
//
// 两个壳（Windows WebView2 / macOS WKWebView）共用同一套请求注册表与任务队列：
//   - 前端每次调用生成 request_id，原生侧登记后才能在结果帧里带回同一个 ID；
//   - 耗时工作（整文件读写、base64 编解码）进固定大小线程池，不占 UI 线程；
//   - 同一资源（文件路径）的命令按提交顺序串行，不同资源可以并行；
//   - 取消只标记作废，不强行中断阻塞中的系统调用；结果完成时若已取消则丢弃。
//
// 约束：纯 C++ 头文件，不引入平台头或第三方依赖，便于在 mac 上直接跑单测。

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace xiaotu::host {

// ---- 结果帧契约（前端 web/app/native_io.js 按这些字符串分支）----
// 帧形如：
//   {"event":"nativeIoResult","request_id":"...","op":"openFile",
//    "status":"ok|error|canceled","code":"ok|read_failed|...",
//    "message":"...", "payload":{...}, "timing":{"queue_ms":1.2,"io_ms":35.0}}
inline constexpr const char* kNativeIoEvent = "nativeIoResult";
inline constexpr const char* kNativeIoStatusOk = "ok";
inline constexpr const char* kNativeIoStatusError = "error";
inline constexpr const char* kNativeIoStatusCanceled = "canceled";

// 错误码是跨平台稳定契约，不允许只在某一侧新增分支。
inline constexpr const char* kNativeIoCodeOk = "ok";
inline constexpr const char* kNativeIoCodeUserCancel = "user_cancel";
inline constexpr const char* kNativeIoCodeCanceled = "canceled";
inline constexpr const char* kNativeIoCodeInvalidRequest = "invalid_request";
inline constexpr const char* kNativeIoCodeUnknownOp = "unknown_op";
inline constexpr const char* kNativeIoCodeReadFailed = "read_failed";
inline constexpr const char* kNativeIoCodeWriteFailed = "write_failed";
inline constexpr const char* kNativeIoCodeDecodeFailed = "decode_failed";
inline constexpr const char* kNativeIoCodeEncodeFailed = "encode_failed";
inline constexpr const char* kNativeIoCodeFileTooLarge = "file_too_large";
inline constexpr const char* kNativeIoCodeOpenUrlFailed = "open_url_failed";
inline constexpr const char* kNativeIoCodeInternal = "internal_error";

// 一次 native_io 请求在原生侧的生命周期状态。
// shared_ptr 同时被注册表和任务队列持有：取消只把 canceled 置位，
// 任务完成后由 finish() 做最后一次原子判定并移除。
struct NativeIoRequest {
  std::string id;
  std::string op;
  std::atomic<bool> canceled{false};

  NativeIoRequest(std::string request_id, std::string operation)
      : id(std::move(request_id)), op(std::move(operation)) {}
};

// request_id → 请求状态。所有方法线程安全；UI 线程提交/取消，工作线程完成。
class NativeIoRequestRegistry {
 public:
  NativeIoRequestRegistry() = default;
  NativeIoRequestRegistry(const NativeIoRequestRegistry&) = delete;
  NativeIoRequestRegistry& operator=(const NativeIoRequestRegistry&) = delete;

  // 登记新请求。空 ID 或重复 ID 返回 nullptr（不能悄悄覆盖在途请求）。
  std::shared_ptr<NativeIoRequest> begin(const std::string& id, const std::string& op) {
    if (id.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mutex_);
    if (requests_.find(id) != requests_.end()) return nullptr;
    auto request = std::make_shared<NativeIoRequest>(id, op);
    requests_.emplace(id, request);
    return request;
  }

  // 任务开始前判断是否还值得跑；取消后工作线程可以尽早返回。
  bool is_live(const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = requests_.find(id);
    return it != requests_.end() && !it->second->canceled.load();
  }

  // 标记取消。请求已结束或不存在时返回 false。
  bool cancel(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = requests_.find(id);
    if (it == requests_.end()) return false;
    it->second->canceled.store(true);
    return true;
  }

  // 完成并移除。若已被取消则返回 nullptr，调用方必须丢弃结果、不回推。
  // 取消与完成在同一把锁下判定，避免「取消后仍把结果推给前端」的竞态。
  std::shared_ptr<NativeIoRequest> finish(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = requests_.find(id);
    if (it == requests_.end()) return nullptr;
    auto request = it->second;
    requests_.erase(it);
    if (request->canceled.load()) return nullptr;
    return request;
  }

  // 壳退出时丢弃全部在途请求。
  void clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& entry : requests_) entry.second->canceled.store(true);
    requests_.clear();
  }

  std::size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return requests_.size();
  }

 private:
  mutable std::mutex mutex_;
  std::unordered_map<std::string, std::shared_ptr<NativeIoRequest>> requests_;
};

// 固定大小线程池 + 按 key 串行队列。
//
// 不是「每个命令起一个 std::thread」：线程数在构造时固定，任务进 ready 队列；
// 同一个 key（文件路径）同一时刻只允许一个任务执行，后续任务排在该 key 的
// waiting 队列里，前一个完成后按 FIFO 接力。不同 key 由不同工作线程并行。
class SerialTaskRunner {
 public:
  explicit SerialTaskRunner(std::size_t workers) {
    if (workers == 0) workers = 1;
    workers_.reserve(workers);
    for (std::size_t i = 0; i < workers; ++i) {
      workers_.emplace_back([this] { worker_loop(); });
    }
  }

  ~SerialTaskRunner() { stop(); }

  SerialTaskRunner(const SerialTaskRunner&) = delete;
  SerialTaskRunner& operator=(const SerialTaskRunner&) = delete;

  // 提交任务。空任务会被忽略；stop 之后提交一律丢弃。
  void post(std::string key, std::function<void()> task) {
    if (!task) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    if (key.empty()) key = "__unkeyed__";

    auto& state = keys_[key];
    if (!state) state = std::make_shared<KeyState>();
    QueuedTask queued{std::move(key), std::move(task)};
    if (!state->active) {
      state->active = true;
      ready_.push_back(std::move(queued));
      cv_.notify_one();
    } else {
      state->waiting.push_back(std::move(queued));
    }
  }

  void stop() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (stopping_) return;
      stopping_ = true;
      ready_.clear();
      keys_.clear();
    }
    cv_.notify_all();
    for (auto& worker : workers_) {
      if (worker.joinable()) worker.join();
    }
  }

  std::size_t worker_count() const { return workers_.size(); }

 private:
  struct QueuedTask {
    std::string key;
    std::function<void()> task;
  };

  struct KeyState {
    bool active = false;
    std::deque<QueuedTask> waiting;
  };

  void worker_loop() {
    for (;;) {
      QueuedTask task;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return stopping_ || !ready_.empty(); });
        if (stopping_ && ready_.empty()) return;
        task = std::move(ready_.front());
        ready_.pop_front();
      }

      if (task.task) task.task();

      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) continue;
        auto it = keys_.find(task.key);
        if (it == keys_.end()) continue;
        if (!it->second->waiting.empty()) {
          ready_.push_back(std::move(it->second->waiting.front()));
          it->second->waiting.pop_front();
          cv_.notify_one();
        } else {
          keys_.erase(it);
        }
      }
    }
  }

  mutable std::mutex mutex_;
  std::condition_variable cv_;
  bool stopping_ = false;
  std::deque<QueuedTask> ready_;
  std::unordered_map<std::string, std::shared_ptr<KeyState>> keys_;
  std::vector<std::thread> workers_;
};

}  // namespace xiaotu::host
