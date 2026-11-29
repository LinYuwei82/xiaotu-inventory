#pragma once

// 主窗口位置与大小的记忆：落盘到应用数据目录下的 shell-window.txt。
// 换显示器 / 分辨率变小后自动回退默认值，不把窗口开到屏幕外。

#include <windows.h>

namespace xiaotu::shell {

struct WindowState {
  RECT rc{};
  bool maximized = false;
  bool valid = false;
};

// 只接受“至少 200×100 落在某个显示器工作区内”的矩形。
bool visible_on_monitor(const RECT& rc);

WindowState load_window_state();
void save_window_state(HWND hwnd);

}  // namespace xiaotu::shell
