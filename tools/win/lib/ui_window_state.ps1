# ---------------- 检查 1：窗口位置与大小记忆 ----------------

function Close-FirstWindowAndReadState([string]$name, $p1, [IntPtr]$h1, [string]$stateFile, $before) {
    [UiChecksWin]::Close($h1) | Out-Null
    $p1.WaitForExit(25000) | Out-Null
    if (-not $p1.HasExited) { Add-Fail $name "关闭窗口后壳未退出"; return $null }
    if ($p1.ExitCode -ne 0) { Add-Fail $name ("关闭后退出码 " + $p1.ExitCode); return $null }

    if (-not (Test-Path $stateFile)) { Add-Fail $name "未生成记忆文件：$stateFile"; return $null }
    $stateText = Get-Content $stateFile -Raw
    $parts = ((Get-Content $stateFile -Raw) -split "\s+") | Where-Object { $_ -ne "" }
    if ($parts.Count -lt 4) { Add-Fail $name ("记忆文件内容不完整：" + $stateText); return $null }
    $fx = [int]$parts[0]; $fy = [int]$parts[1]; $fw = [int]$parts[2]; $fh = [int]$parts[3]
    if ($fx -ne $before.Left -or $fy -ne $before.Top -or $fw -ne ($before.Right - $before.Left) -or
        $fh -ne ($before.Bottom - $before.Top)) {
        $beforeW = $before.Right - $before.Left
        $beforeH = $before.Bottom - $before.Top
        Add-Fail $name ("记忆文件与关闭前不一致：文件 $fx,$fy,${fw}x${fh} / 关闭前 $($before.Left),$($before.Top),${beforeW}x${beforeH}")
        return $null
    }
    return [pscustomobject]@{ Fx = $fx; Fy = $fy; Fw = $fw; Fh = $fh }
}

function Assert-RestoredWindow([string]$name, $p2, $before, $memory) {
    $h2 = Wait-Window $p2.Id ($StartupTimeoutSec * 1000)
    if ($h2 -eq [IntPtr]::Zero) { Add-Fail $name "第二次启动未出现主窗口"; return $false }
    Start-Sleep -Seconds 2
    $after = Get-RectOf $h2
    if (-not $after) { Add-Fail $name "重启后取不到窗口矩形"; return $false }
    $afterW = $after.Right - $after.Left
    $afterH = $after.Bottom - $after.Top
    $beforeW = $before.Right - $before.Left
    $beforeH = $before.Bottom - $before.Top
    $tol = $WindowTolerancePx
    $diff = @(
        [Math]::Abs($after.Left - $before.Left),
        [Math]::Abs($after.Top - $before.Top),
        [Math]::Abs($afterW - $beforeW),
        [Math]::Abs($afterH - $beforeH)
    )
    if (($diff | Measure-Object -Maximum).Maximum -gt $tol) {
        Add-Fail $name ("重启后位置/大小超出容差 ${tol}px：关闭前 $($before.Left),$($before.Top),${beforeW}x${beforeH} / 重启后 $($after.Left),$($after.Top),${afterW}x${afterH}")
        return $false
    }
    Add-Pass $name ("记忆文件 $($memory.Fx) $($memory.Fy) $($memory.Fw) $($memory.Fh)；重启后 $($after.Left),$($after.Top),${afterW}x${afterH}（偏差 ≤ ${tol}px）")
    return $true
}

function Test-WindowState {
    $name = "窗口位置与大小记忆"
    if ($SkipWindowState) { Add-Skip $name "按参数跳过"; return }
    $stage = $null; $p1 = $null; $p2 = $null
    try {
        $stage = New-Stage "window"
        $x = 120; $y = 140; $w = 1100; $h = 760
        $stateFile = Join-Path $stage.DataDir "shell-window.txt"

        $p1 = Start-Shell $stage @{ LOCALAPPDATA = $stage.Local }
        $h1 = Wait-Window $p1.Id ($StartupTimeoutSec * 1000)
        if ($h1 -eq [IntPtr]::Zero) { Add-Fail $name "第一次启动未出现主窗口"; return }
        if ([UiChecksWin]::DialogOf($p1.Id) -ne [IntPtr]::Zero) { Add-Skip $name "启动即出现提示框（可能缺少 WebView2 Runtime），无法验证窗口记忆"; return }
        Start-Sleep -Seconds 2
        if ([UiChecksWin]::IsZoomed($h1)) { $null = [UiChecksWin]::ShowWindow($h1, 9); Start-Sleep -Milliseconds 400 }
        $null = [UiChecksWin]::MoveWindow($h1, $x, $y, $w, $h, $true)
        Start-Sleep -Milliseconds 800
        $before = Get-RectOf $h1
        if (-not $before) { Add-Fail $name "取不到窗口矩形"; return }

        $memory = Close-FirstWindowAndReadState $name $p1 $h1 $stateFile $before
        if (-not $memory) { return }

        $p2 = Start-Shell $stage @{ LOCALAPPDATA = $stage.Local }
        [void](Assert-RestoredWindow $name $p2 $before $memory)
    } catch {
        Add-Fail $name ("异常：" + $_.Exception.Message)
    } finally {
        Complete-UiCheckCleanup -Stage $stage -Processes @($p1, $p2) -WebSockets @()
    }
}
