#include "window_state.h"

#include <cstdio>
#include <string>

#include "shell_paths.h"

namespace xiaotu::shell {
namespace {

constexpr wchar_t kWindowStateFileName[] = L"shell-window.txt";

}  // namespace

bool visible_on_monitor(const RECT& rc) {
  if (rc.right - rc.left < 400 || rc.bottom - rc.top < 300) return false;
  HMONITOR monitor = MonitorFromRect(&rc, MONITOR_DEFAULTTONULL);
  if (!monitor) return false;
  MONITORINFO info{};
  info.cbSize = sizeof(info);
  if (!GetMonitorInfoW(monitor, &info)) return false;
  RECT inter{};
  if (!IntersectRect(&inter, &rc, &info.rcWork)) return false;
  return (inter.right - inter.left) >= 200 && (inter.bottom - inter.top) >= 100;
}

WindowState load_window_state() {
  WindowState state;
  const std::wstring path = app_data_dir() + L"\\" + kWindowStateFileName;
  FILE* file = nullptr;
  if (_wfopen_s(&file, path.c_str(), L"r, ccs=UTF-8") != 0 || file == nullptr) return state;
  wchar_t line[128] = {};
  if (fgetws(line, 128, file)) {
    long x = 0, y = 0, w = 0, h = 0;
    int maximized = 0;
    if (swscanf_s(line, L"%ld %ld %ld %ld %d", &x, &y, &w, &h, &maximized) == 5) {
      RECT rc{x, y, x + w, y + h};
      if (visible_on_monitor(rc)) {
        state.rc = rc;
        state.maximized = maximized != 0;
        state.valid = true;
      }
    }
  }
  fclose(file);
  return state;
}

void save_window_state(HWND hwnd) {
  if (!hwnd) return;
  WINDOWPLACEMENT placement{};
  placement.length = sizeof(placement);
  if (!GetWindowPlacement(hwnd, &placement)) return;
  // 最大化时用 rcNormalPosition，恢复后仍回到原来的大小与位置。
  const RECT rc = placement.rcNormalPosition;
  const int maximized = (placement.showCmd == SW_SHOWMAXIMIZED) ? 1 : 0;

  const std::wstring dir = app_data_dir();
  ensure_directory(dir);
  const std::wstring path = dir + L"\\" + kWindowStateFileName;
  FILE* file = nullptr;
  if (_wfopen_s(&file, path.c_str(), L"w, ccs=UTF-8") != 0 || file == nullptr) return;
  fwprintf(file, L"%ld %ld %ld %ld %d\n", rc.left, rc.top, rc.right - rc.left,
           rc.bottom - rc.top, maximized);
  fclose(file);
}

}  // namespace xiaotu::shell
