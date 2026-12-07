# 解析打包实际会用的桌面壳，顺序与 packaging/win/xiaotu-inventory.iss 完全一致：
#   1. 显式 -ShellExe 优先（等价 iss 的 /DShellExe），给了就必须存在，不回退；
#   2. build\windows\shell\win\（顶层构建）→ ...\Release\ → 旧 shell\win\build\ → ...\Release\；
#   3. 都没有则报错。不能为了让某种布局通过而放宽：两种布局都必须解析到真实文件。
function Resolve-SourceShell {
    if ($ShellExe) {
        if (-not (Test-Path $ShellExe)) {
            throw "指定的 -ShellExe 不存在: $ShellExe（显式指定时不回退到其它路径）"
        }
        return (Resolve-Path $ShellExe).Path
    }
    $candidates = @(
        (Join-Path $Repo "build\windows\shell\win\xiaotu-shell.exe"),
        (Join-Path $Repo "build\windows\shell\win\Release\xiaotu-shell.exe"),
        (Join-Path $Repo "shell\win\build\xiaotu-shell.exe"),
        (Join-Path $Repo "shell\win\build\Release\xiaotu-shell.exe")
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) { return $c }
    }
    throw ("未找到桌面壳 xiaotu-shell.exe，已按 iss 的顺序查找：" + ($candidates -join "；") +
        "。构建：cmake --preset windows-release -DXIAOTU_BUILD_WIN_SHELL=ON; cmake --build --preset windows-release")
}

# 原生命令统一出口。git/cmake/ctest 会往 stderr 写正常提示（例如
# "Preparing worktree (detached HEAD ...)"），在 $ErrorActionPreference="Stop" 下
# PowerShell 5.1 会把这类 stderr 记录当成终止性错误。这里只以退出码判定成败，
# 输出原样落日志并回显，避免「正常提示」被误报成命令失败。
function Invoke-Native([string]$LogFile, [scriptblock]$Call) {
    $previous = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $output = & $Call 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previous
    }
    if ($output) { $output | ForEach-Object { Write-Host $_ } }
    if ($LogFile) { $output | Out-File -FilePath $LogFile -Encoding utf8 }
    return [pscustomobject]@{ ExitCode = $code; Output = ($output | Out-String) }
}

function Wait-Server([string]$OutFile, [string]$ErrFile, [int]$Seconds) {
    $deadline = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $deadline) {
        if (Test-Path $OutFile) {
            # 服务端输出是 UTF-8（无 BOM）。PowerShell 5.1 的 Get-Content 默认按 ANSI
            # 代码页（936）读，中文会变乱码，"服务地址:" 永远匹配不上，必须显式指定 UTF8。
            # 一次性 bootstrap token 故意只写 stderr（避免落进普通日志），必须一起读。
            $text = Get-Content -Raw $OutFile -Encoding UTF8 -ErrorAction SilentlyContinue
            if ($ErrFile -and (Test-Path $ErrFile)) {
                $text += "`n" + (Get-Content -Raw $ErrFile -Encoding UTF8 -ErrorAction SilentlyContinue)
            }
            if ($text -match "服务地址:\s*(http://127\.0\.0\.1:(\d+))") {
                $port = [int]$Matches[2]
                $token = ""
                if ($text -match "#t=([0-9a-fA-F]+)") { $token = $Matches[1] }
                return [pscustomobject]@{ Base = "http://127.0.0.1:$port"; Token = $token }
            }
        }
        Start-Sleep -Milliseconds 300
    }
    return $null
}

function Find-Installer([string]$Explicit) {
    if ($Explicit -and (Test-Path $Explicit)) { return (Resolve-Path $Explicit).Path }
    $candidates = @()
    $candidates += Get-ChildItem -Path (Join-Path $Repo "dist") -Filter "*setup*.exe" -ErrorAction SilentlyContinue
    $candidates += Get-ChildItem -Path (Join-Path $env:TEMP "xiaotu-win-installer") -Filter "*setup*.exe" -Recurse -ErrorAction SilentlyContinue
    if ($candidates.Count -eq 0) { return $null }
    return ($candidates | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
}

