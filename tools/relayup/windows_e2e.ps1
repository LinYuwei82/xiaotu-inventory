<#
.SYNOPSIS
  xiaotu + relayup v2 Windows 实跑剧本（成功链路 / 探针失败回滚链路）。

.DESCRIPTION
  在构建机上编译 old/new 两份真实 xiaotu 服务（链接 relayup 源码），生成 relayup
  清单与签名，启动 old，由 e2e_driver.py 造业务数据并触发 /api/update/install。
  成功模式等待新 build；失败模式通过 XIAOTU_RELAYUP_PROBE_FAIL=1 强制探针失败，
  验证 relayup 回滚与旧版本数据库恢复。

  默认不安装任何东西、不需要管理员会话：安装根在 D:\xiaotu-relayup\app。

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\relayup\windows_e2e.ps1 -Mode success
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\relayup\windows_e2e.ps1 -Mode failure
#>
param(
  [ValidateSet('success', 'failure', 'legacy')][string]$Mode = 'success',
  [ValidateSet('legacy', 'relayup')][string]$Engine = 'relayup',
  [string]$Repo = 'D:\projects\xiaotu-inventory',
  [string]$RelayupDir = 'D:\projects\relayup',
  [string]$Root = 'D:\xiaotu-relayup',
  [int]$Port = 18080,
  [int]$BuildOld = 30,
  [int]$BuildNew = 31,
  # legacy 模式：生产密钥签好的 v2 清单与公钥，由调用方提前放到本机。
  [string]$LegacyManifest = '',
  [string]$LegacyPub = '',
  [string]$VerifierScript = 'D:\projects\xiaotu-inventory\tools\release\manifest_v2.py',
  [string]$VerifierPython = 'C:\Users\Lin\AppData\Local\Programs\Python\Python311\python.exe',
  [switch]$SkipBuild,
  [switch]$KeepRunning
)

$ErrorActionPreference = 'Stop'
$VsDev = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\Launch-VsDevShell.ps1'
$Python = 'C:\Users\Lin\AppData\Local\Programs\Python\Python311\python.exe'

function Assert-Ok([string]$What) {
  if ($LASTEXITCODE -ne 0) { throw "$What 失败，退出码 $LASTEXITCODE" }
}

function Stop-TestServers {
  Get-CimInstance Win32_Process -Filter "Name='xiaotu-server.exe'" |
    Where-Object { $_.ExecutablePath -like "$Root\*" } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
  Start-Sleep -Seconds 1
}

function Wait-Health([int]$WantBuild, [int]$Seconds = 30) {
  $deadline = (Get-Date).AddSeconds($Seconds)
  while ((Get-Date) -lt $deadline) {
    try {
      $health = Invoke-RestMethod -Uri "http://127.0.0.1:$Port/api/health" -TimeoutSec 2
      if ($health.build -eq $WantBuild) { return $health }
    } catch {}
    Start-Sleep -Milliseconds 250
  }
  return $null
}

if (-not (Test-Path $VsDev)) { throw "找不到 VS Dev Shell：$VsDev" }
if (-not (Test-Path $Python)) { throw "找不到 Python：$Python" }
if (-not (Test-Path "$RelayupDir\CMakeLists.txt")) { throw "找不到 relayup 源码：$RelayupDir" }

foreach ($dir in @("$Root\app", "$Root\tools", "$Root\feed", "$Root\keys", "$Root\data",
                   "$Root\logs", "$Root\work", "$Root\builds\old-$BuildOld",
                   "$Root\builds\new-$BuildNew")) {
  New-Item -ItemType Directory -Force -Path $dir | Out-Null
}
Copy-Item -Force "$PSScriptRoot\e2e_driver.py" "$Root\e2e_driver.py"

# 先停掉上一次留下的测试服务，否则 app\xiaotu-server.exe 被占用，Copy-Item 会失败。
Stop-TestServers
# relayup 的事务目录在 install_root 旁边；上次失败/提交的 old/new 不能带进本次演练。
Get-ChildItem $Root -Directory -Filter '.relayup-xiaotu-inventory-*' -ErrorAction SilentlyContinue |
  Remove-Item -Recurse -Force -ErrorAction SilentlyContinue

if (-not $SkipBuild) {
  & $VsDev -Arch amd64 -HostArch amd64
  foreach ($build in @($BuildNew, $BuildOld)) {
    cmake -S $Repo -B "$Repo\build\relayup-e2e" -G Ninja -DCMAKE_BUILD_TYPE=Release `
      "-DXIAOTU_BUILD=$build" -DXIAOTU_SKIP_WEB_TESTS=ON -DXIAOTU_BUILD_SHELL=OFF `
      -DXIAOTU_BUILD_WIN_SHELL=OFF "-DXIAOTU_RELAYUP_DIR=$RelayupDir"
    Assert-Ok "configure build $build"
    cmake --build "$Repo\build\relayup-e2e" --target xiaotu-server -j 8
    Assert-Ok "build xiaotu-server $build"
    if ($build -eq $BuildNew) { $target = "$Root\builds\new-$BuildNew" } else { $target = "$Root\builds\old-$BuildOld" }
    Copy-Item -Force "$Repo\build\relayup-e2e\server\xiaotu-server.exe" `
      "$target\xiaotu-server.exe"
  }
  # v2 更新器必须从当前 relayup 源码重编，不能复用旧 build 目录里的 v1 产物。
  cmake --build "$Repo\build\relayup-e2e" --target relayup_app -j 8
  Assert-Ok 'build relayup_app'
  $updater = Get-ChildItem "$Repo\build\relayup-e2e" -Recurse -Filter relayup_app.exe |
    Select-Object -First 1
  Copy-Item -Force $updater.FullName "$Root\tools\relayup_app.exe"
}

$newExe = "$Root\builds\new-$BuildNew\xiaotu-server.exe"
$oldExe = "$Root\builds\old-$BuildOld\xiaotu-server.exe"
if (-not (Test-Path $newExe) -or -not (Test-Path $oldExe)) {
  throw '缺少 old/new 构建产物；去掉 -SkipBuild 或先完成构建'
}
Copy-Item -Force $oldExe "$Root\app\xiaotu-server.exe"

# legacy 模式必须同时把引擎切到 legacy；success/failure 走 1.0.34 默认值，
# 不写 engine、也不设 XIAOTU_UPDATE_ENGINE，验证“默认就是 relayup”。
if ($Mode -eq 'legacy') { $Engine = 'legacy' }
# 两条路径都通过代码默认值 / config.toml 生效，不被上一次会话的环境变量污染。
Remove-Item Env:XIAOTU_UPDATE_ENGINE -ErrorAction SilentlyContinue

if ($Engine -eq 'relayup') {
  # 默认引擎只从代码默认值生效，不能被上一次 legacy 留下的 config.toml 干扰。
  Remove-Item -Force "$Root\data\config.toml" -ErrorAction SilentlyContinue
  # relayup 清单密钥与签名产物。
  $sign = Join-Path $RelayupDir 'build\Release\relayup_sign.exe'
  if (-not (Test-Path $sign)) { throw "找不到 relayup_sign.exe：$sign" }
  if (-not (Test-Path "$Root\keys\e2e.secret")) {
    & $sign keygen --out "$Root\keys\e2e" | Out-Null
    Assert-Ok 'relayup_sign keygen'
  }
  Copy-Item -Force $newExe "$Root\feed\xiaotu-server.exe"
  $hash = (Get-FileHash -Algorithm SHA256 $newExe).Hash.ToLower()
  $size = (Get-Item $newExe).Length
  $manifest = [ordered]@{
    version = '1.0.34'; build = $BuildNew; channel = 'stable'
    signature_url = 'manifest.json.sig'
    artifact = [ordered]@{ url = 'xiaotu-server.exe'; sha256 = $hash; size = $size; archive = $false }
  }
  [IO.File]::WriteAllText("$Root\feed\manifest.json", ($manifest | ConvertTo-Json -Depth 6),
                          (New-Object System.Text.UTF8Encoding($false)))
  & $sign sign --key "$Root\keys\e2e.secret" --input "$Root\feed\manifest.json" `
    --output "$Root\feed\manifest.json.sig" | Out-Null
  Assert-Ok 'relayup_sign sign'
} else {
  # legacy：使用生产密钥签好的 v2 清单；包由服务端从清单 URL 下载。
  if (-not $LegacyManifest -or -not (Test-Path $LegacyManifest)) {
    throw "legacy 模式需要 -LegacyManifest 指向已签名的 v2 清单"
  }
  if (-not $LegacyPub -or -not (Test-Path $LegacyPub)) {
    throw "legacy 模式需要 -LegacyPub 指向验签公钥"
  }
  Copy-Item -Force $LegacyManifest "$Root\feed\legacy-manifest.json"
  Copy-Item -Force $LegacyPub "$Root\feed\pub.pem"
  # TOML 字符串里反斜杠是转义符，路径统一换成 /。
  $feedPath = "$Root\feed" -replace '\\', '/'
  $verifierScriptToml = $VerifierScript -replace '\\', '/'
  $verifierPythonToml = $VerifierPython -replace '\\', '/'
  $config = @"
[update]
engine = "legacy"
manifest_file = "$feedPath/legacy-manifest.json"
public_key_file = "$feedPath/pub.pem"
verifier_python = "$verifierPythonToml"
verifier_script = "$verifierScriptToml"
"@
  [IO.File]::WriteAllText("$Root\data\config.toml", $config,
                          (New-Object System.Text.UTF8Encoding($false)))
}

# admin 首次设置会置 must_change_password；第二次设置才会清掉。
$env:XIAOTU_PASSWORD = 'testpass'
& "$Root\app\xiaotu-server.exe" --data "$Root\data" --set-password admin | Out-Null
Assert-Ok 'set-password admin (1/2)'
& "$Root\app\xiaotu-server.exe" --data "$Root\data" --set-password admin | Out-Null
Assert-Ok 'set-password admin (2/2)'

Stop-TestServers
Remove-Item -Force "$Root\logs\old-stdout.log", "$Root\logs\old-stderr.log",
  "$Root\logs\driver-$Mode.json" -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force "$Root\work" -ErrorAction SilentlyContinue
Remove-Item -Force "$Root\data\update-timeline.jsonl", "$Root\data\update-intent.json" `
  -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force "$Root\data\backups" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path "$Root\work" | Out-Null

# 优先用安装包内随包分发的更新器，验证默认布局；没有时才退回 tools。
if ($Engine -eq 'relayup') {
  $updaterPath = "$Root\tools\relayup_app.exe"
  if (-not (Test-Path $updaterPath) -and (Test-Path "$Root\app\relayup\relayup_app.exe")) {
    $updaterPath = "$Root\app\relayup\relayup_app.exe"
  }
  $env:XIAOTU_RELAYUP_FEED = "$Root\feed"
  $env:XIAOTU_RELAYUP_PUBLIC_KEY = [IO.File]::ReadAllText("$Root\keys\e2e.public").Trim()
  $env:XIAOTU_RELAYUP_UPDATER = $updaterPath
  $env:XIAOTU_RELAYUP_INSTALL_ROOT = "$Root\app"
  $env:XIAOTU_RELAYUP_RELAUNCH_EXE = 'xiaotu-server.exe'
  $env:XIAOTU_RELAYUP_WORK = "$Root\work"
  $env:XIAOTU_RELAYUP_KEEP_BACKUPS = '3'
  $env:XIAOTU_RELAYUP_HEALTH_TIMEOUT_MS = '60000'
  if ($Mode -eq 'failure') {
    $env:XIAOTU_RELAYUP_PROBE_FAIL = '1'
  } else {
    Remove-Item Env:XIAOTU_RELAYUP_PROBE_FAIL -ErrorAction SilentlyContinue
  }
}
$env:XIAOTU_E2E_ROOT = $Root
$env:XIAOTU_E2E_OLD_BUILD = "$BuildOld"
$env:XIAOTU_E2E_NEW_BUILD = "$BuildNew"
$env:PYTHONIOENCODING = 'utf-8'

Write-Output ("START_AT=" + (Get-Date -Format o))
$server = Start-Process -FilePath "$Root\app\xiaotu-server.exe" `
  -ArgumentList @('--server', '--listen', '127.0.0.1', '--port', "$Port", '--data', "$Root\data") `
  -RedirectStandardOutput "$Root\logs\old-stdout.log" `
  -RedirectStandardError "$Root\logs\old-stderr.log" -PassThru -WindowStyle Hidden
$oldHealth = Wait-Health $BuildOld 60
if ($null -eq $oldHealth) {
  Get-Content "$Root\logs\old-stdout.log" -ErrorAction SilentlyContinue | Select-Object -Last 30
  Get-Content "$Root\logs\old-stderr.log" -ErrorAction SilentlyContinue | Select-Object -Last 30
  throw 'old 服务未在 60 秒内就绪'
}
Write-Output ("OLD_PID=" + $server.Id + " OLD_BUILD=" + $oldHealth.build)

$code = "E2E-$($Mode.ToUpper())-" + [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
& $Python "$Root\e2e_driver.py" $Mode $code
$driverExit = $LASTEXITCODE

$resultPath = "$Root\logs\driver-$Mode.json"
if (Test-Path $resultPath) {
  $result = Get-Content $resultPath -Raw -Encoding UTF8 | ConvertFrom-Json
  Write-Output "RESULT=$resultPath"
  Write-Output ("INSTALL_STATUS=" + $result.install_status)
  Write-Output ("ENGINE=" + $result.engine)
  Write-Output ("AFTER_BUILD=" + $result.after.build)
  Write-Output ("INTENT_EXISTS=" + $result.intent_exists)
  Write-Output ("APP_HASH_MATCHES=" + $result.app_hash_matches_expected)
  Write-Output ("BACKUPS=" + (($result.backups | ForEach-Object { $_.name }) -join ','))
  if ($result.fatal) { throw "驱动失败：$($result.fatal)" }
  $expectedEngine = if ($Mode -eq 'legacy') { 'legacy' } else { 'relayup' }
  if ($result.engine -ne $expectedEngine) {
    throw "实际更新引擎=$($result.engine)，预期 $expectedEngine"
  }
  if ($result.app_hash_matches_expected -ne $true) {
    throw 'app\xiaotu-server.exe 的 SHA256 与预期 old/new 不一致'
  }
  $expectedBuild = $BuildNew
  if ($Mode -eq 'failure') { $expectedBuild = $BuildOld }
  if ($null -eq $result.after) { throw '未能通过 /api/health 确认重启后的 build' }
  if ([int]$result.after.build -ne $expectedBuild) {
    throw "重启后 build=$($result.after.build)，预期 $expectedBuild"
  }
  if ($result.intent_exists -ne $false) { throw '更新意图标记未清理' }
}

if (-not $KeepRunning) { Stop-TestServers }
if ($driverExit -ne 0) { throw "e2e_driver.py 退出码 $driverExit" }
