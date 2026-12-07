# ---------------- 结果与汇总 ----------------

$script:Results = New-Object System.Collections.ArrayList
$script:HasFail = $false
$script:TempDirs = New-Object System.Collections.ArrayList

function Add-Result([string]$Name, [string]$Status, [string]$Detail) {
    [void]$script:Results.Add([pscustomobject]@{ Name = $Name; Status = $Status; Detail = $Detail })
    if ($Status -eq "FAIL") { $script:HasFail = $true }
    Write-Host ("[{0}] {1}：{2}" -f $Status, $Name, $Detail)
}
function Add-Pass([string]$n, [string]$d) { Add-Result $n "PASS" $d }
function Add-Fail([string]$n, [string]$d) { Add-Result $n "FAIL" $d }
function Add-Skip([string]$n, [string]$d) { Add-Result $n "SKIP" $d }

# ---------------- 路径、临时目录与进程 ----------------

if (-not $ShellPath) { $ShellPath = Join-Path $repoRoot "shell\win\build\xiaotu-shell.exe" }
if (-not $ServerPath) {
    $beside = Join-Path (Split-Path $ShellPath -Parent) "xiaotu-server.exe"
    if (Test-Path $beside) { $ServerPath = $beside }
    else { $ServerPath = Join-Path $repoRoot "build\windows\server\xiaotu-server.exe" }
}

function Assert-Prereq {
    if (-not (Test-Path $ShellPath)) { throw "找不到壳：$ShellPath（先按 README 构建 windows 壳）" }
    if (-not (Test-Path $ServerPath)) { throw "找不到服务端：$ServerPath（先构建 windows-release）" }
}

function New-Stage([string]$Tag) {
    Assert-Prereq
    $dir = Join-Path $env:TEMP ("ui-checks-" + $Tag + "-" + [guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Force $dir | Out-Null
    [void]$script:TempDirs.Add($dir)
    Copy-Item $ShellPath (Join-Path $dir "xiaotu-shell.exe") -Force
    Copy-Item $ServerPath (Join-Path $dir "xiaotu-server.exe") -Force
    $local = Join-Path $dir "localappdata"
    New-Item -ItemType Directory -Force $local | Out-Null
    return [pscustomobject]@{ Dir = $dir; Local = $local; DataDir = (Join-Path $local "com.simem.xiaotu") }
}

function Start-Shell($Stage, [hashtable]$ExtraEnv) {
    $saved = @{}
    foreach ($k in $ExtraEnv.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, "Process")
        [Environment]::SetEnvironmentVariable($k, $ExtraEnv[$k], "Process")
    }
    try {
        return Start-Process -FilePath (Join-Path $Stage.Dir "xiaotu-shell.exe") -WorkingDirectory $Stage.Dir -PassThru
    } finally {
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], "Process") }
    }
}

function Stop-AllShells {
    Get-Process xiaotu-shell, xiaotu-server -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 500
}

function Complete-UiCheckCleanup($stage, [object[]]$processes = @(), [object[]]$websockets = @()) {
    foreach ($ws in $websockets) {
        if ($ws) { try { $ws.Dispose() } catch { } }
    }
    foreach ($p in $processes) {
        if ($p -and -not $p.HasExited) { $p.WaitForExit(5000) | Out-Null }
    }
    Stop-AllShells
    if ($stage -and (Test-Path $stage.Dir)) {
        Remove-Item $stage.Dir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

function Wait-Window([int]$ProcId, [int]$TimeoutMs) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $h = [UiChecksWin]::MainOf($ProcId)
        if ($h -ne [IntPtr]::Zero) { return $h }
        Start-Sleep -Milliseconds 300
    }
    return [IntPtr]::Zero
}

function Wait-Dialog([int]$ProcId, [int]$TimeoutMs) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $h = [UiChecksWin]::DialogOf($ProcId)
        if ($h -ne [IntPtr]::Zero) { return $h }
        Start-Sleep -Milliseconds 300
    }
    return [IntPtr]::Zero
}

function Get-RectOf([IntPtr]$Hwnd) {
    $r = New-Object UiChecksWin+RECT
    if (-not [UiChecksWin]::GetWindowRect($Hwnd, [ref]$r)) { return $null }
    return $r
}

# ---------------- CDP ----------------

$script:cdpId = 0
function WsSend($ws, $ct, $text) {
    $bytes = [Text.Encoding]::UTF8.GetBytes($text)
    $seg = [System.ArraySegment[byte]]::new($bytes)
    $t = $ws.SendAsync($seg, [System.Net.WebSockets.WebSocketMessageType]::Text, $true, $ct)
    if (-not $t.Wait(15000)) { throw "CDP 发送超时" }
}
function WsRecv($ws, $ct) {
    $buf = New-Object byte[] 262144
    $sb = New-Object System.Text.StringBuilder
    do {
        $seg = [System.ArraySegment[byte]]::new($buf)
        $t = $ws.ReceiveAsync($seg, $ct)
        if (-not $t.Wait(30000)) { throw "CDP 接收超时" }
        $r = $t.Result
        [void]$sb.Append([Text.Encoding]::UTF8.GetString($buf, 0, $r.Count))
    } while (-not $r.EndOfMessage)
    return $sb.ToString()
}
function CdpCall($ws, $ct, $method, $params) {
    $script:cdpId++
    $id = $script:cdpId
    $msg = @{ id = $id; method = $method; params = $params } | ConvertTo-Json -Compress -Depth 12
    WsSend $ws $ct $msg
    while ($true) {
        $raw = WsRecv $ws $ct
        $obj = $raw | ConvertFrom-Json
        if ($obj.id -eq $id) { return $obj }
    }
}
function EvalJs($ws, $ct, $code) {
    $r = CdpCall $ws $ct "Runtime.evaluate" @{ expression = $code; returnByValue = $true; awaitPromise = $true }
    if ($r.result.exceptionDetails) { throw ("页内脚本异常：" + $r.result.exceptionDetails.text) }
    return $r.result.result.value
}
function EvalJsSend($ws, $ct, $code) {
    $script:cdpId++
    $id = $script:cdpId
    $msg = @{ id = $id; method = "Runtime.evaluate"; params = @{ expression = $code; returnByValue = $true; awaitPromise = $true } } | ConvertTo-Json -Compress -Depth 12
    WsSend $ws $ct $msg
    return $id
}
function Get-Targets([int]$Port) {
    try { return Invoke-RestMethod -Uri "http://127.0.0.1:$Port/json/list" -TimeoutSec 3 -UseBasicParsing } catch { return $null }
}
function Connect-Cdp([int]$Port, [int]$TimeoutMs) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $list = Get-Targets $Port
        if ($list) {
            $t = $list | Where-Object { $_.type -eq "page" -and $_.url -like "http://127.0.0.1*" } | Select-Object -First 1
            if ($t) {
                $ws = New-Object System.Net.WebSockets.ClientWebSocket
                $ws.ConnectAsync([Uri]$t.webSocketDebuggerUrl, [Threading.CancellationToken]::None).Wait(15000) | Out-Null
                return [pscustomobject]@{ ws = $ws; url = $t.url }
            }
        }
        Start-Sleep -Milliseconds 500
    }
    return $null
}
function Connect-Target([string]$WsUrl) {
    $ws = New-Object System.Net.WebSockets.ClientWebSocket
    $ws.ConnectAsync([Uri]$WsUrl, [Threading.CancellationToken]::None).Wait(15000) | Out-Null
    return $ws
}

