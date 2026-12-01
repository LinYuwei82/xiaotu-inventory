#Requires -Version 5.1
<#
.SYNOPSIS
  小兔进销存 Windows 一键出包：编译服务端与壳 → 绿色包 → 安装包 → 自检。

.DESCRIPTION
  只在本机产出文件，不签名、不上传。完成后打印 Mac 上要执行的发布命令。
  Ed25519 私钥与 OSS 凭据保持在 Mac，不进入 Windows。

  前置：
    - VS2022 + CMake + Ninja（未在 Developer 环境时会自动加载 vcvars64）
    - Inno Setup 6（ISCC.exe）
    - WebView2 SDK 由 shell\win\fetch-webview2.ps1 自动获取

.PARAMETER Build
  构建号（纯数字），发布时传 tag 序号（build = seq）。缺省由 tools/release/gen_build.py
  生成内测构建号（自动校验严格大于线上 build），仅用于本地验证。
  会同时写入服务端与壳。

.EXAMPLE
  .\tools\package\package_windows.ps1

.EXAMPLE
  .\tools\package\package_windows.ps1 -Build <tag 序号>
#>
[CmdletBinding()]
param(
  [string]$Build = "",
  # relayup 源码目录；默认取 XIAOTU_RELAYUP_DIR，再退回 D:\projects\relayup。
  [string]$RelayupDir = ""
)

$ErrorActionPreference = 'Stop'

# 与另两仓一致只保留一个入口脚本：不在 Developer 环境时自动加载 MSVC。
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
  if (Test-Path -LiteralPath $vswhere) {
    $vsPath = & $vswhere -latest -products * `
      -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsPath) {
      $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
      if (Test-Path -LiteralPath $vcvars) {
        Write-Host "加载 MSVC 环境：$vcvars"
        cmd /c "call `"$vcvars`" >nul 2>&1 && set" | ForEach-Object {
          if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "Env:$($Matches[1])" -Value $Matches[2] }
        }
      }
    }
  }
}

function Step([string]$Message) {
  Write-Host ""
  Write-Host "===== $Message" -ForegroundColor Cyan
}

function Fail([string]$Message) {
  Write-Host ""
  Write-Host "[失败] $Message" -ForegroundColor Red
  exit 1
}

function Invoke-Native([string]$Exe, [string[]]$Arguments) {
  & $Exe @Arguments
  if ($null -ne $LASTEXITCODE -and $LASTEXITCODE -ne 0) {
    Fail "$Exe 退出码 $LASTEXITCODE"
  }
}

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  Fail "当前不是 Developer PowerShell（找不到 cl.exe）。请从「Developer PowerShell for VS 2022」启动后再运行。"
}

$version = (Get-Content (Join-Path $root 'VERSION.txt') -Raw).Trim()
if (-not $version) { Fail "无法读取 VERSION.txt" }

# 构建号：正式发布传 tag 序号（-Build，build = seq）；缺省回退 gen_build.py 的内测构建号，
# 三仓库统一口径，不再用 UTC 时间戳，避免与 macOS 各自生成导致撞号。
if (-not $Build) {
  $genBuild = Join-Path $root 'tools\release\gen_build.py'
  if (-not (Test-Path $genBuild)) { Fail "找不到 gen_build.py：$genBuild" }
  # Windows 上 python3 常是 Microsoft Store 的占位程序（退出码 9009），优先用 python
  $py = Get-Command python -ErrorAction SilentlyContinue
  if (-not $py) { $py = Get-Command python3 -ErrorAction SilentlyContinue }
  if (-not $py) { Fail "找不到 python，无法运行 gen_build.py" }
  $Build = (& $py.Source $genBuild --product xiaotu --repo-root $root 2>$null | Select-Object -Last 1)
  if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($Build)) {
    Fail "gen_build.py 失败，无法生成构建号（可用 -Build 显式指定）"
  }
  $Build = $Build.Trim()
  Write-Host "构建号来源：gen_build.py"
}
if ($Build -notmatch '^\d+$') { Fail "构建号必须是纯数字：$Build" }

Write-Host "版本：$version   构建号：$Build"
Write-Host "提示：构建号必须大于线上 manifest.json 里 platforms.windows 的 build，否则 guard 会拒绝发布。"

$env:XIAOTU_BUILD = $Build

# relayup 源码目录：Windows 包需要同时编进服务端并打包更新器/helper。
if (-not $RelayupDir) { $RelayupDir = $env:XIAOTU_RELAYUP_DIR }
if (-not $RelayupDir) { $RelayupDir = 'D:\projects\relayup' }
if (-not (Test-Path -LiteralPath (Join-Path $RelayupDir 'CMakeLists.txt'))) {
  Fail "找不到 relayup 源码：$RelayupDir（用 -RelayupDir 指定）"
}

Step "1/5 取 WebView2 SDK"
& (Join-Path $root 'shell\win\fetch-webview2.ps1')

Step "2/5 构建服务端与桌面壳（单次 configure）"
# 单一入口：windows-app 预设同时产出 xiaotu-server.exe 与 xiaotu-shell.exe，
# 两者共用同一次 configure 的构建号与编译选项，避免分别配置导致壳/服务端版本错位。
# Windows 构建默认开启 relayup；这里只传源码目录，不再要求显式 XIAOTU_WITH_RELAYUP=ON。
Invoke-Native 'cmake' @('--preset', 'windows-app', '-DXIAOTU_RELEASE_BUILD=ON',
  "-DXIAOTU_BUILD=$Build", "-DXIAOTU_RELAYUP_DIR=$RelayupDir")
Invoke-Native 'cmake' @('--build', '--preset', 'windows-app')

$serverExe = Join-Path $root 'build\windows\server\xiaotu-server.exe'
if (-not (Test-Path -LiteralPath $serverExe)) { Fail "未找到服务端产物：$serverExe" }

$shellExe = Join-Path $root 'build\windows\shell\win\xiaotu-shell.exe'
if (-not (Test-Path -LiteralPath $shellExe)) { Fail "未找到壳产物：$shellExe" }

Step "2b/5 构建 relayup 更新器与 helper（随包分发，1.0.34 起默认启用）"
if (-not $RelayupDir) { $RelayupDir = $env:XIAOTU_RELAYUP_DIR }
if (-not $RelayupDir) { $RelayupDir = 'D:\projects\relayup' }
if (-not (Test-Path -LiteralPath (Join-Path $RelayupDir 'CMakeLists.txt'))) {
  Fail "找不到 relayup 源码：$RelayupDir（用 -RelayupDir 指定）"
}
$relayupBuild = Join-Path $RelayupDir 'build-xiaotu'
Invoke-Native 'cmake' @('-S', $RelayupDir, '-B', $relayupBuild, '-G', 'Ninja',
  '-DCMAKE_BUILD_TYPE=Release')
Invoke-Native 'cmake' @('--build', $relayupBuild, '--target', 'relayup_app', 'relayup_helper',
  '-j', '8')
$relayupStage = Join-Path $root 'build\windows\relayup'
New-Item -ItemType Directory -Force -Path $relayupStage | Out-Null
foreach ($name in @('relayup_app.exe', 'relayup_helper.exe')) {
  $found = Get-ChildItem -LiteralPath $relayupBuild -Recurse -Filter $name -File |
    Select-Object -First 1
  if (-not $found) { Fail "relayup 构建产物缺失：$name" }
  Copy-Item -LiteralPath $found.FullName -Destination (Join-Path $relayupStage $name) -Force
  Write-Host ("  ✓ {0} ({1:N0} 字节)" -f $name, $found.Length)
}

Step "3/5 产物自检"
# 壳动态链接 OpenSSL 3，运行时必须在 exe 同目录找到 libcrypto-3-x64.dll 等；
# 这些 DLL 由 shell/win 的 CMake POST_BUILD 从 OpenSSL 的 bin 拷过来。构建后
# 立刻确认，免得打完整包才发现目标机双击报「找不到 libcrypto-3-x64.dll」。
$shellDir = Split-Path -Parent $shellExe
$requiredDlls = @('libcrypto-3-x64.dll', 'libssl-3-x64.dll')
$missingDlls = @($requiredDlls | Where-Object {
    -not (Test-Path -LiteralPath (Join-Path $shellDir $_))
  })
if ($missingDlls) {
  Fail ("壳缺少 OpenSSL 运行时 DLL：{0}`n目录：{1}`n请重新构建壳，确认 CMake POST_BUILD 把 DLL 拷到了 exe 旁边。" -f
    ($missingDlls -join ', '), $shellDir)
}
Write-Host "  ✓ 壳运行时 DLL 齐全（$($requiredDlls -join ', ')）"

# 1.0.0 的包就是这里漏了：壳内清单地址必须与本次发布一致
$text = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($shellExe))
if ($text -notlike '*xiaotu/updates/stable/shell/manifest.json*') {
  Fail "壳内未包含 xiaotu/updates/stable/shell/manifest.json，发布后会永远检查不到壳更新。请检查 shell/win 源码后重试。"
}
Write-Host "  ✓ 壳内清单地址正确"

Step "4/5 打绿色包"
# 显式指定构建目录与刚构建的壳，避免 make-zip 回退到旧独立构建目录里的壳。
& (Join-Path $root 'packaging\win\make-zip.ps1') `
  -BuildDir (Join-Path $root 'build\windows') -ShellExe $shellExe `
  -RelayupDir $relayupStage

$zip = Join-Path $root "dist\xiaotu-inventory-$version-win64.zip"
if (-not (Test-Path -LiteralPath $zip)) { Fail "未找到绿色包：$zip" }

# 绿色包端到端断言：解压即用的整树更新依赖包内 relayup 组件，缺了只会在用户
# 点「安装更新」时才报 RELAYUP_UNAVAILABLE。make-zip 已校验源目录，这里再验证
# 最终 zip，防止打包环节漏拷。
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($zip)
try {
  $entries = @($archive.Entries | ForEach-Object { $_.FullName -replace '\\', '/' })
  foreach ($need in @('relayup/relayup_app.exe', 'relayup/relayup_helper.exe')) {
    $want = "xiaotu-inventory-$version-win64/$need"
    if ($entries -notcontains $want) {
      Fail "绿色包缺少 relayup 组件：$want（拒绝产出无法自动更新的包）"
    }
  }
  Write-Host "  ✓ 绿色包内含 relayup 更新器与 helper"
} finally {
  $archive.Dispose()
}

Step "5/5 打安装包"
$iscc = $null
foreach ($candidate in @(
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe")) {
  if (Test-Path -LiteralPath $candidate) { $iscc = $candidate; break }
}
if (-not $iscc) { Fail "未找到 ISCC.exe（Inno Setup 6），请先安装" }

New-Item -ItemType Directory -Force (Join-Path $root 'dist') | Out-Null
Invoke-Native $iscc @("/DAppVersion=$version", "/DRelayupDir=$relayupStage",
  (Join-Path $root 'packaging\win\xiaotu-inventory.iss'))

$setup = Join-Path $root "dist\xiaotu-inventory-$version-win64-setup.exe"
if (-not (Test-Path -LiteralPath $setup)) { Fail "未找到安装包：$setup" }

Step "产物"
foreach ($file in @($setup, $zip)) {
  $item = Get-Item -LiteralPath $file
  $sha = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLower()
  Write-Host ("  {0}" -f $item.FullName)
  Write-Host ("    {0:N0} 字节  sha256={1}" -f $item.Length, $sha)
}

Write-Host ""
Write-Host "下一步：" -ForegroundColor Green
Write-Host "  选项 A · 直接在本 Windows 机器上发布清单（需要签名私钥 PEM 或 CI 环境变量 XIAOTU_UPDATE_SIGNING_KEY）："
Write-Host "    powershell -ExecutionPolicy Bypass -File tools\release\publish_windows.ps1 -Build $Build -SkipUpload   # 先空跑"
Write-Host "    powershell -ExecutionPolicy Bypass -File tools\release\publish_windows.ps1 -Build $Build                 # 正式上传"
Write-Host ""
Write-Host "  选项 B · 拷回 Mac 执行 .sh（与之前相同）："
Write-Host "    cd <xiaotu-inventory 仓库>"
Write-Host "    OSS_SKIP=true BUILD=$Build tools/release/publish_windows.sh   # 先空跑验签"
Write-Host "    BUILD=$Build tools/release/publish_windows.sh                # 正式上传"
Write-Host ""
Write-Host "  验收 · 无 WebView2 的干净 Win10 快照里测首次安装耗时（含自动安装）："
Write-Host "    powershell -ExecutionPolicy Bypass -File packaging\win\test_first_install.ps1"
