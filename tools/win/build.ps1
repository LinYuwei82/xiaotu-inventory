#Requires -Version 5.1
<#
.SYNOPSIS
  小兔进销存 Windows 构建入口：加载 MSVC 环境后按预设配置/构建，可选跑 ctest。

.DESCRIPTION
  把「服务端」与「桌面壳」统一为一次 configure：
    - windows-app     服务端 + WebView2 桌面壳（默认，产物在 build\windows）
    - windows-release 仅服务端（无壳，浏览器访问）
  不在 Developer PowerShell 时自动从 vswhere 加载 vcvars64，SSH / CI 也能直接用。

.EXAMPLE
  .\tools\win\build.ps1

.EXAMPLE
  .\tools\win\build.ps1 -Preset windows-release -Test

.EXAMPLE
  .\tools\win\build.ps1 -ConfigureArgs '-DXIAOTU_BUILD=123'
#>
[CmdletBinding()]
param(
  [ValidateSet('windows-app', 'windows-release')]
  [string]$Preset = 'windows-app',
  [switch]$Test,
  [switch]$SkipWebTests,
  [string[]]$ConfigureArgs = @(),
  [int]$Parallel = 10
)

$ErrorActionPreference = 'Stop'

function Fail([string]$Message) {
  Write-Host ""
  Write-Host "[失败] $Message" -ForegroundColor Red
  exit 1
}

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root

# 加载 MSVC：cl.exe 不在 PATH（SSH 的 services 会话、普通 PowerShell）时，
# 用 vswhere 定位 VS 并导入 vcvars64 设置的环境变量；Ninja 依赖 INCLUDE 找标准库。
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
  if (-not (Test-Path -LiteralPath $vswhere)) {
    Fail '未找到 vswhere.exe。请安装 VS2022 生成工具，或从 Developer PowerShell 运行。'
  }
  $vsPath = & $vswhere -latest -products * `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
  if (-not $vsPath) { Fail 'vswhere 未找到带 C++ 工具集的 VS 安装' }
  $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
  if (-not (Test-Path -LiteralPath $vcvars)) { Fail "未找到 vcvars64.bat：$vcvars" }
  Write-Host "加载 MSVC 环境：$vcvars"
  cmd /c "call `"$vcvars`" >nul 2>&1 && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "Env:$($Matches[1])" -Value $Matches[2] }
  }
}
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  Fail '加载 MSVC 环境后仍找不到 cl.exe'
}

# 前端纯逻辑测试也要 node：缺少时默认直接失败，避免「以为测了实际被跳过」。
# 只做编译验证、且机器确实没有 node 时，显式加 -SkipWebTests。
if ($SkipWebTests) {
  Write-Host "[警告] 已显式跳过前端纯逻辑测试（-SkipWebTests）" -ForegroundColor Yellow
  $ConfigureArgs += '-DXIAOTU_SKIP_WEB_TESTS=ON'
} elseif (-not (Get-Command node -ErrorAction SilentlyContinue)) {
  Fail '未找到 node，前端纯逻辑测试无法运行。请安装 Node.js，或显式加 -SkipWebTests 跳过。'
} else {
  Write-Host "node: $(& node --version)" -ForegroundColor Cyan
}

$configureArgs = @('--preset', $Preset) + $ConfigureArgs
Write-Host ""
Write-Host "== configure: cmake $($configureArgs -join ' ')" -ForegroundColor Cyan
& cmake @configureArgs
if ($LASTEXITCODE -ne 0) { Fail "configure 失败（退出码 $LASTEXITCODE）" }

Write-Host ""
Write-Host "== build: cmake --build --preset $Preset" -ForegroundColor Cyan
& cmake --build --preset $Preset --parallel $Parallel
if ($LASTEXITCODE -ne 0) { Fail "构建失败（退出码 $LASTEXITCODE）" }

# 两个预设共用 build\windows，产物路径与打包脚本保持一致。
$buildDir = 'build/windows'
if ($Test) {
  Write-Host ""
  Write-Host "== test: ctest --test-dir $buildDir" -ForegroundColor Cyan
  & ctest --test-dir $buildDir --output-on-failure
  if ($LASTEXITCODE -ne 0) { Fail "测试失败（退出码 $LASTEXITCODE）" }
}

Write-Host ""
Write-Host "构建完成：$buildDir" -ForegroundColor Green
Write-Host "  服务端：$root\build\windows\server\xiaotu-server.exe"
if ($Preset -eq 'windows-app') {
  Write-Host "  桌面壳：$root\build\windows\shell\win\xiaotu-shell.exe"
}
