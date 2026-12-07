#requires -Version 5.1
<#
  Windows 壳的 UI 回归检查（替代 verify.ps1 里的三项 MANUAL）。

  - 窗口位置与大小记忆
  - 打印预览（WebView2 内置打印界面）
  - WebView2 缺失提示

  每次都复制一份壳与服务端到独立临时目录，并把 LOCALAPPDATA 指向该目录，
  不读写真实数据目录，也不写 dist。
#>
[CmdletBinding()]
param(
    # 壳路径；默认取仓库里 shell\win\build\xiaotu-shell.exe
    [string]$ShellPath = "",
    # 服务端路径；默认优先用壳同目录，其次 build\windows\server\xiaotu-server.exe
    [string]$ServerPath = "",
    # 等待窗口/服务端就绪的上限（秒）
    [int]$StartupTimeoutSec = 60,
    # 等待 CDP / 打印界面出现的上限（秒）
    [int]$CdpTimeoutSec = 90,
    # 窗口位置与大小的允许偏差（像素）
    [int]$WindowTolerancePx = 2,
    # WebView2 远程调试端口
    [int]$CdpPort = 9345,
    [switch]$SkipWindowState,
    [switch]$SkipPrint,
    [switch]$SkipWebView2Missing
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class UiChecksWin {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr p);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool repaint);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("shcore.dll")] public static extern int SetProcessDpiAwareness(int v);

  public static string Title(IntPtr h) { var sb = new StringBuilder(2048); GetWindowTextW(h, sb, 2048); return sb.ToString(); }
  public static string Class(IntPtr h) { var sb = new StringBuilder(256); GetClassNameW(h, sb, 256); return sb.ToString(); }
  public static uint PidOf(IntPtr h) { uint pid; GetWindowThreadProcessId(h, out pid); return pid; }

  public static List<IntPtr> AllTop() {
    var list = new List<IntPtr>();
    EnumWindows(delegate(IntPtr h, IntPtr p) { list.Add(h); return true; }, IntPtr.Zero);
    return list;
  }
  public static List<IntPtr> Deep() {
    var list = new List<IntPtr>();
    EnumWindows(delegate(IntPtr h, IntPtr p) {
      list.Add(h);
      EnumChildWindows(h, delegate(IntPtr c, IntPtr q) { list.Add(c); return true; }, IntPtr.Zero);
      return true;
    }, IntPtr.Zero);
    return list;
  }
  public static IntPtr MainOf(int pid) {
    IntPtr best = IntPtr.Zero; long area = 0;
    foreach (var h in AllTop()) {
      if ((int)PidOf(h) != pid) continue;
      if (Class(h) == "#32770") continue;
      if (!IsWindowVisible(h)) continue;
      RECT r; if (!GetWindowRect(h, out r)) continue;
      long a = (long)(r.Right - r.Left) * (r.Bottom - r.Top);
      if (a > area) { area = a; best = h; }
    }
    return best;
  }
  public static IntPtr DialogOf(int pid) {
    IntPtr best = IntPtr.Zero; long area = 0;
    foreach (var h in AllTop()) {
      if ((int)PidOf(h) != pid) continue;
      if (Class(h) != "#32770") continue;
      if (!IsWindowVisible(h)) continue;
      RECT r; if (!GetWindowRect(h, out r)) continue;
      long a = (long)(r.Right - r.Left) * (r.Bottom - r.Top);
      if (a > area) { area = a; best = h; }
    }
    return best;
  }
  public static List<string> Children(IntPtr parent) {
    var list = new List<string>();
    EnumChildWindows(parent, delegate(IntPtr h, IntPtr p) { list.Add(Class(h) + " | " + Title(h)); return true; }, IntPtr.Zero);
    return list;
  }
  public static void Close(IntPtr h) { PostMessageW(h, 0x0010, IntPtr.Zero, IntPtr.Zero); }
}
'@
try { $null = [UiChecksWin]::SetProcessDpiAwareness(2) } catch { }

$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. (Join-Path $PSScriptRoot "lib\ui_support.ps1")

. (Join-Path $PSScriptRoot "lib\ui_window_state.ps1")

. (Join-Path $PSScriptRoot "lib\ui_print.ps1")

. (Join-Path $PSScriptRoot "lib\ui_webview2.ps1")

# ---------------- 主流程 ----------------

Write-Host ("壳：    " + $ShellPath)
Write-Host ("服务端：" + $ServerPath)
Write-Host ""

Test-WindowState
Test-PrintPreview
Test-WebView2Missing

Write-Host ""
$pass = @($script:Results | Where-Object { $_.Status -eq "PASS" }).Count
$fail = @($script:Results | Where-Object { $_.Status -eq "FAIL" }).Count
$skip = @($script:Results | Where-Object { $_.Status -eq "SKIP" }).Count
Write-Host ("汇总: PASS={0} FAIL={1} SKIP={2}" -f $pass, $fail, $skip)

# 残留清理（正常情况下各检查已各自清理，这里兜底）
Stop-AllShells
foreach ($d in $script:TempDirs) {
    if (Test-Path $d) { Remove-Item $d -Recurse -Force -ErrorAction SilentlyContinue }
}
$left = @($script:TempDirs | Where-Object { Test-Path $_ }).Count
Write-Host ("临时目录残留: " + $left)

if ($script:HasFail) { exit 1 } else { exit 0 }
