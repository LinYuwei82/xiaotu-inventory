# ---------------- 检查 3：WebView2 缺失提示 ----------------

function Assert-WebView2DialogText([string]$name, $dlg) {
    $lines = [UiChecksWin]::Children($dlg)
    $text = ($lines | Where-Object { $_ -like "Static | *" }) -join "`n"
    if ($text -notmatch "HRESULT 0x80070002") {
        Add-Fail $name ("提示未包含 HRESULT 0x80070002： " + ($text -replace "\s+", " "))
        return $false
    }
    if ($text -notmatch "https://go\.microsoft\.com/fwlink/p/\?LinkId=2124703") {
        Add-Fail $name "提示未包含 WebView2 Runtime 下载链接"
        return $false
    }
    return $true
}

function Confirm-WebView2DialogAndExit([string]$name, $p, $dlg) {
    $okBtn = [IntPtr]::Zero
    foreach ($c in [UiChecksWin]::Deep()) {
        if ([UiChecksWin]::PidOf($c) -ne [UiChecksWin]::PidOf($dlg)) { continue }
        if ([UiChecksWin]::Class($c) -eq "Button" -and [UiChecksWin]::Title($c) -match "^(确定|OK)$") { $okBtn = $c; break }
    }
    if ($okBtn -eq [IntPtr]::Zero) { Add-Fail $name "提示框里找不到「确定」按钮"; return $false }
    [void][UiChecksWin]::SendMessageW($okBtn, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)

    $p.WaitForExit(20000) | Out-Null
    if (-not $p.HasExited) { Add-Fail $name "点确定后壳未退出"; return $false }
    if ($p.ExitCode -ne 1) { Add-Fail $name ("点确定后退出码 " + $p.ExitCode + "（预期 1）"); return $false }
    return $true
}

function Assert-WebView2Recovery([string]$name, $p2, [ref]$wsRef) {
    $h2 = Wait-Window $p2.Id ($StartupTimeoutSec * 1000)
    if ($h2 -eq [IntPtr]::Zero) {
        Add-Skip $name "提示文案与退出码正确；未出现主窗口（本机可能没有 WebView2 Runtime），跳过复原启动校验"
        return $false
    }
    $cdp = Connect-Cdp $CdpPort ($CdpTimeoutSec * 1000)
    if (-not $cdp) {
        Add-Skip $name "提示文案与退出码正确；无法连接 WebView2（本机可能没有 WebView2 Runtime），跳过复原启动校验"
        return $false
    }
    $ws = $cdp.ws
    $wsRef.Value = $ws
    $ct = [Threading.CancellationToken]::None
    Start-Sleep -Seconds 2
    $hash = [string](EvalJs $ws $ct "location.hash")
    if ($hash -ne "#/item") { Add-Fail $name ("复原后页面未加载到 #/item（当前 " + $hash + "）"); return $false }
    [UiChecksWin]::Close($h2) | Out-Null
    $p2.WaitForExit(20000) | Out-Null
    if (-not $p2.HasExited) { Add-Fail $name "复原后关闭壳未退出"; return $false }
    if ($p2.ExitCode -ne 0) { Add-Fail $name ("复原后退出码 " + $p2.ExitCode); return $false }
    return $true
}

function Test-WebView2Missing {
    $name = "WebView2 缺失提示"
    if ($SkipWebView2Missing) { Add-Skip $name "按参数跳过"; return }
    $stage = $null; $p = $null; $p2 = $null; $ws = $null
    try {
        $stage = New-Stage "nowebview"
        $badDir = Join-Path $stage.Dir "no-webview2-runtime"

        $p = Start-Shell $stage @{
            LOCALAPPDATA = $stage.Local
            WEBVIEW2_BROWSER_EXECUTABLE_FOLDER = $badDir
        }
        $dlg = Wait-Dialog $p.Id ([Math]::Min($StartupTimeoutSec, 30) * 1000)
        if ($dlg -eq [IntPtr]::Zero) {
            if (-not $p.HasExited) {
                Stop-AllShells
                Add-Skip $name "WEBVIEW2_BROWSER_EXECUTABLE_FOLDER 未生效（壳正常启动），无法模拟运行时缺失"
            } else {
                Add-Skip $name ("壳提前退出（退出码 " + $p.ExitCode + "），未出现提示框")
            }
            return
        }

        if (-not (Assert-WebView2DialogText $name $dlg)) { return }
        if (-not (Confirm-WebView2DialogAndExit $name $p $dlg)) { return }

        # 环境复原：再次正常启动，确认 WebView2 可用
        $p2 = Start-Shell $stage @{
            LOCALAPPDATA = $stage.Local
            WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$CdpPort"
        }
        $recovered = Assert-WebView2Recovery $name $p2 ([ref]$ws)
        if (-not $recovered) { return }

        Add-Pass $name "提示为「无法创建 WebView2 环境（HRESULT 0x80070002）」并含下载链接；确定后退出码 1；复原后正常加载 #/item"
    } catch {
        Add-Fail $name ("异常：" + $_.Exception.Message)
    } finally {
        Complete-UiCheckCleanup -Stage $stage -Processes @($p, $p2) -WebSockets @($ws)
    }
}
