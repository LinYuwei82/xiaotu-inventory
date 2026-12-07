# ---------------- 检查 2：打印预览 ----------------

function Enter-PrintReport([string]$name, $ws, $ct) {
    $nav = EvalJs $ws $ct "(() => { const b = document.querySelector('button[data-key=""reports""]'); if (!b) return 'no-nav'; b.click(); return 'clicked'; })()"
    if ($nav -ne "clicked") { Add-Fail $name "找不到报表导航（$nav）"; return $false }

    $btn = ""
    $swBtn = [Diagnostics.Stopwatch]::StartNew()
    while ($swBtn.ElapsedMilliseconds -lt 15000) {
        Start-Sleep -Milliseconds 400
        $btn = EvalJs $ws $ct "document.querySelector('[data-role=""print-balance""]') ? 'present' : 'missing'"
        if ($btn -eq "present") { break }
    }
    if ($btn -ne "present") { Add-Fail $name "报表页未出现「打印」按钮"; return $false }
    Start-Sleep -Seconds 2

    $clicked = EvalJs $ws $ct "(() => { const b = document.querySelector('[data-role=""print-balance""]'); if (!b) return 'no'; b.click(); return 'clicked'; })()"
    if ($clicked -ne "clicked") { Add-Fail $name "点击打印失败（$clicked）"; return $false }

    # 纸张告警确认层（有则点「继续」）
    $modal = ""
    for ($i = 0; $i -lt 12; $i++) {
        Start-Sleep -Milliseconds 350
        $modal = EvalJs $ws $ct "(() => { const b = document.querySelector('.confirm-box'); return b ? b.innerText.replace(/\s+/g, ' ') : ''; })()"
        if ($modal) { break }
    }
    if ($modal) {
        $null = EvalJsSend $ws $ct "(() => { const b = document.querySelector('.confirm-actions .btn.primary'); if (b) b.click(); return 'ok'; })()"
    }
    return $true
}

function Wait-PrintTarget {
    $target = $null
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt ($CdpTimeoutSec * 1000 / 3)) {
        Start-Sleep -Milliseconds 500
        $target = (Get-Targets $CdpPort) | Where-Object { $_.url -like "edge://print*" } | Select-Object -First 1
        if ($target) { break }
    }
    return $target
}

function Assert-PrintDialog([string]$name, $pws, $ct) {
    $uiText = EvalJs $pws $ct @'
(() => {
  const parts = [];
  function walk(root, depth) {
    if (!root || depth > 12) return;
    for (const el of root.querySelectorAll("*")) {
      if (el.shadowRoot) walk(el.shadowRoot, depth + 1);
      if (el.children.length === 0) {
        const t = (el.innerText || "").trim();
        if (t) parts.push(t);
      }
    }
  }
  walk(document, 0);
  return parts.join(" | ");
})()
'@
    if ($uiText -notmatch "打印机") {
        Add-Fail $name ("打印界面缺少「打印机」（界面文本：" + $uiText.Substring(0, [Math]::Min(120, $uiText.Length)) + "…）")
        return $false
    }
    if ($uiText -notmatch "份数") { Add-Fail $name "打印界面缺少「份数」"; return $false }
    return $true
}

function Wait-PrintDialogClosed {
    $closed = $false
    for ($i = 0; $i -lt 20; $i++) {
        Start-Sleep -Milliseconds 500
        if (-not ((Get-Targets $CdpPort) | Where-Object { $_.url -like "edge://print*" })) {
            $closed = $true
            break
        }
    }
    return $closed
}

function Wait-MainWindowResponsive($ws, $ct) {
    for ($i = 0; $i -lt 20; $i++) {
        Start-Sleep -Milliseconds 500
        try {
            $v = EvalJs $ws $ct "1+1"
            if ($v -eq 2) { return $true }
        } catch { }
    }
    return $false
}

function Close-PrintAndAssertCleanup([string]$name, $ws, $pws, $ct) {
    $cancel = EvalJs $pws $ct @'
(() => {
  function find(root, depth) {
    if (!root || depth > 16) return null;
    for (const n of root.querySelectorAll("*")) {
      if (n.shadowRoot) { const r = find(n.shadowRoot, depth + 1); if (r) return r; }
      if ((n.innerText || "").trim() === "取消" && n.click) return n;
    }
    return null;
  }
  const b = find(document, 0);
  if (!b) return "not-found";
  b.click();
  return "clicked";
})()
'@
    if ($cancel -ne "clicked") { Add-Fail $name "打印界面里找不到「取消」按钮"; return $false }

    if (-not (Wait-PrintDialogClosed)) { Add-Fail $name "点取消后打印界面未关闭"; return $false }
    if (-not (Wait-MainWindowResponsive $ws $ct)) { Add-Fail $name "取消后主界面无响应"; return $false }

    $state = [string](EvalJs $ws $ct "(() => { return 'printView=' + !!document.querySelector('[data-print-view]') + ' printMode=' + document.body.classList.contains('print-mode'); })()")
    if ($state -ne "printView=false printMode=false") { Add-Fail $name ("取消后打印视图未清理（$state）"); return $false }
    return $true
}

function Test-PrintPreview {
    $name = "打印预览"
    if ($SkipPrint) { Add-Skip $name "按参数跳过"; return }
    $stage = $null; $p = $null; $ws = $null; $pws = $null
    try {
        $stage = New-Stage "print"
        $p = Start-Shell $stage @{
            LOCALAPPDATA = $stage.Local
            WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$CdpPort"
        }
        $hwnd = Wait-Window $p.Id ($StartupTimeoutSec * 1000)
        if ($hwnd -eq [IntPtr]::Zero) { Add-Fail $name "壳未出现主窗口"; return }

        $cdp = Connect-Cdp $CdpPort ($CdpTimeoutSec * 1000)
        if (-not $cdp) { Add-Skip $name "无法连接 WebView2 调试端口（可能未安装 WebView2 Runtime）"; return }
        $ws = $cdp.ws
        $ct = [Threading.CancellationToken]::None
        Start-Sleep -Seconds 2

        if (-not (Enter-PrintReport $name $ws $ct)) { return }
        $target = Wait-PrintTarget
        if (-not $target) { Add-Fail $name "点击打印后未出现 edge://print/ 目标"; return }

        $pws = Connect-Target $target.webSocketDebuggerUrl
        Start-Sleep -Milliseconds 800
        if (-not (Assert-PrintDialog $name $pws $ct)) { return }
        if (-not (Close-PrintAndAssertCleanup $name $ws $pws $ct)) { return }

        Add-Pass $name "出现 edge://print/（含打印机/份数），点取消后关闭，主界面可交互且打印视图已清理"
    } catch {
        Add-Fail $name ("异常：" + $_.Exception.Message)
    } finally {
        Complete-UiCheckCleanup -Stage $stage -Processes @($p) -WebSockets @($pws, $ws)
    }
}
