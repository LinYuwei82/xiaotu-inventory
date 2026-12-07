#if !defined(_WIN32)
#include <cerrno>
#include <csignal>
#include <cstring>
#include <string>
#include <vector>

#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#include "process_capture_internal.h"

namespace xiaotu::process_detail {
namespace {

// poll 等待可读，避免阻塞 read 无法响应取消；100ms 与 Windows 轮询一致。
std::string read_fd(int fd, const std::atomic<bool>* cancel, bool& canceled) {
  std::string text;
  char buffer[4096];
  while (true) {
    struct pollfd entry {};
    entry.fd = fd;
    entry.events = POLLIN;
    const int ready = ::poll(&entry, 1, 100);
    if (ready < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (ready == 0) {
      if (cancel != nullptr && cancel->load()) {
        canceled = true;
        return text;
      }
      continue;
    }
    const ssize_t count = ::read(fd, buffer, sizeof(buffer));
    if (count < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (count == 0) break;
    text.append(buffer, static_cast<std::size_t>(count));
  }
  return text;
}

void execute_child(const std::string& program, const std::vector<std::string>& args,
                   int read_fd_handle, int write_fd) {
  ::close(read_fd_handle);
  ::dup2(write_fd, STDOUT_FILENO);
  ::dup2(write_fd, STDERR_FILENO);
  ::close(write_fd);
  std::vector<char*> argv;
  argv.reserve(args.size() + 2);
  argv.push_back(const_cast<char*>(program.c_str()));
  for (const std::string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
  argv.push_back(nullptr);
  ::execvp(program.c_str(), argv.data());
  _exit(127);
}

}  // namespace

ProcessResult run_platform_process(const std::string& program,
                                   const std::vector<std::string>& args,
                                   const std::atomic<bool>* cancel) {
  ProcessResult result;
  int pipe_fd[2] = {-1, -1};
  if (::pipe(pipe_fd) != 0) {
    const int saved_errno = errno;
    result.error = std::string("无法创建输出管道：") + std::strerror(saved_errno);
    return result;
  }

  const pid_t pid = ::fork();
  if (pid < 0) {
    const int saved_errno = errno;
    ::close(pipe_fd[0]);
    ::close(pipe_fd[1]);
    result.error = std::string("无法创建子进程：") + std::strerror(saved_errno);
    return result;
  }
  result.started = true;
  if (pid == 0) execute_child(program, args, pipe_fd[0], pipe_fd[1]);

  ::close(pipe_fd[1]);
  bool canceled = false;
  result.output = read_fd(pipe_fd[0], cancel, canceled);
  ::close(pipe_fd[0]);
  if (canceled) ::kill(pid, SIGTERM);

  int status = 0;
  pid_t waited = -1;
  do {
    waited = ::waitpid(pid, &status, 0);
  } while (waited < 0 && errno == EINTR);
  result.canceled = canceled;
  if (waited < 0) {
    const int saved_errno = errno;
    result.exit_code = -1;
    result.error = std::string("无法获取子进程退出状态：") + std::strerror(saved_errno);
    return result;
  }
  result.collected = true;
  if (WIFEXITED(status)) {
    result.exit_code = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    result.exit_code = 128 + WTERMSIG(status);
  }
  return result;
}

}  // namespace xiaotu::process_detail
#endif
