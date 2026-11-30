#requires -Version 5.1
<#
.SYNOPSIS
  从 windows-release 构建产物生成可分发的 Windows zip（可选包含桌面壳）。

.DESCRIPTION
  读取 build\windows\server\xiaotu-server.exe，并解析桌面壳 xiaotu-shell.exe：
  优先使用 -ShellExe 显式指定的路径；未指定时依次查找顶层构建产物
  build\<preset>\shell\win\xiaotu-shell.exe 与旧的 shell\win\build\xiaotu-shell.exe。
  找不到壳时报错退出，不会静默产出没有桌面窗口的安装包；确实要出无壳包请显式加 -NoShell。
  壳按同目录找服务端，因此两个 exe 必须同级。再配合 deploy\config.toml.example
  与面向终端用户的 package-readme.md 组装后压缩。
  不修改仓库里任何受版本控制的文件，也不打包 WebView2 SDK 缓存。

.EXAMPLE
  .\packaging\win\make-zip.ps1            # 自动查找壳；找不到则报错

.EXAMPLE
  .\packaging\win\make-zip.ps1 -ShellExe D:\build\xiaotu-shell.exe

.EXAMPLE
  .\packaging\win\make-zip.ps1 -NoShell   # 显式只打服务端

.EXAMPLE
  .\packaging\win\make-zip.ps1 -NoArchive # 只生成解压后的目录
#>
[CmdletBinding()]
param(
  [string]$BuildDir = "",
  [string]$OutDir = "",
  [string]$Name = "",
  [string]$ShellExe = "",
  [string]$RelayupDir = "",
  [switch]$NoShell,
  [switch]$NoArchive
)

$ErrorActionPreference = 'Stop'

# packaging\win\make-zip.ps1 -> 仓库根
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $BuildDir) { $BuildDir = Join-Path $root 'build\windows' }
if (-not $OutDir) { $OutDir = Join-Path $root 'dist' }

$serverExe = Join-Path $BuildDir 'server\xiaotu-server.exe'
if (-not (Test-Path -LiteralPath $serverExe)) {
  throw "未找到 $serverExe。请先执行：cmake --preset windows-release; cmake --build --preset windows-release"
}

# 壳路径解析规则（与 xiaotu-inventory.iss 保持一致）：
#   1. 显式指定优先，指定了就必须存在，不回退；
#   2. 否则依次查找顶层构建产物、旧的独立工程产物；
#   3. 都找不到就报错，不能静默出无壳包；如确实需要，显式加 -NoShell。
$shellCandidates = @(
  (Join-Path $BuildDir 'shell\win\xiaotu-shell.exe'),
  (Join-Path $BuildDir 'shell\win\Release\xiaotu-shell.exe'),
  (Join-Path $root 'shell\win\build\xiaotu-shell.exe'),
  (Join-Path $root 'shell\win\build\Release\xiaotu-shell.exe')
)

$includeShell = $false
if ($NoShell -and $ShellExe) {
  throw '不能同时指定 -NoShell 与 -ShellExe：前者要求无壳包，后者要求指定壳。'
}
if ($NoShell) {
  Write-Host '按 -NoShell 指定的模式打包：仅服务端（浏览器访问）'
} elseif ($ShellExe) {
  if (-not (Test-Path -LiteralPath $ShellExe -PathType Leaf)) {
    throw "指定的 -ShellExe 不存在：$ShellExe（显式指定时不会回退到其他路径）"
  }
  $includeShell = $true
} else {
  $found = $shellCandidates |
    Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
    Select-Object -First 1
  if ($found) {
    $ShellExe = $found
    $includeShell = $true
  } else {
    $searched = ($shellCandidates | ForEach-Object { "  $_" }) -join [Environment]::NewLine
    throw ("未找到 Windows 桌面壳 xiaotu-shell.exe，已查找：`n$searched`n" +
      '构建壳：cmake --preset windows-release -DXIAOTU_BUILD_WIN_SHELL=ON; ' +
      "cmake --build --preset windows-release`n" +
      '如确实要只打服务端包，请显式加 -NoShell。')
  }
}

# 版本号取自仓库根的 VERSION.txt：与 CMakeLists.txt 的 file(READ .../VERSION.txt) 同源，
# 不能从 project() 里抓字面值——那里写的是 ${XIAOTU_VERSION_STRING}。
$versionFile = Join-Path $root 'VERSION.txt'
if (-not (Test-Path -LiteralPath $versionFile -PathType Leaf)) {
  throw "未找到版本文件：$versionFile"
}
$version = (Get-Content -LiteralPath $versionFile -Raw).Trim()
if ($version -notmatch '^[0-9]+(\.[0-9]+)+$') {
  throw "VERSION 内容不是 x.y(.z) 形式：$version"
}

if (-not $Name) { $Name = "xiaotu-inventory-$version-win64" }
# 解压目录只是中间产物，放系统临时目录；dist 只留最终 zip（-NoArchive 时保留该目录便于试跑）
# 临时父目录 + 固定子目录名，保证 zip 内仍是单层 xiaotu-inventory-<版本>-win64\
$stageRoot = Join-Path ([IO.Path]::GetTempPath()) ("xiaotu-zip-" + [guid]::NewGuid().ToString("N"))
$stage = Join-Path $stageRoot $Name
$zipPath = Join-Path $OutDir ($Name + '.zip')
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $stage 'logs') | Out-Null

Copy-Item -LiteralPath $serverExe -Destination $stage
if ($includeShell) {
  # 与 xiaotu-server.exe 同级，壳才能按同目录找到服务端。
  Copy-Item -LiteralPath $ShellExe -Destination $stage

  # 壳动态依赖 OpenSSL 运行时 DLL（如 libcrypto-3-x64.dll）。构建时由
  # shell/win 的 CMake POST_BUILD 拷到壳旁边，这里随壳一起进包；漏带的话
  # 目标机器没装 OpenSSL 时双击壳会直接报「找不到 libcrypto-3-x64.dll」。
  $shellDir = Split-Path -Parent $ShellExe
  $runtimeDlls = @(Get-ChildItem -LiteralPath $shellDir -File -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^(libcrypto|libssl)-.*\.dll$' })
  if (-not $runtimeDlls) {
    throw ("壳目录未找到 OpenSSL 运行时 DLL（libcrypto-*.dll / libssl-*.dll）：$shellDir`n" +
      '请先重新构建壳（cmake --build shell\win\build），让 POST_BUILD 把 DLL 拷到 exe 旁边。')
  }
  foreach ($dll in $runtimeDlls) {
    Copy-Item -LiteralPath $dll.FullName -Destination $stage
  }
}

# relayup 更新器与 helper：放在包的 relayup\ 子目录，1.0.35 起服务端更新固定使用它。
# 不放进安装根之外，是为了让绿色包解压即用；relayup 清单的产物只替换主程序文件。
if (-not $RelayupDir) { $RelayupDir = Join-Path $BuildDir 'relayup' }
foreach ($name in @('relayup_app.exe', 'relayup_helper.exe')) {
  $source = Join-Path $RelayupDir $name
  if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
    throw "缺少 relayup 组件：$source（先由 package_windows.ps1 构建 relayup_app / relayup_helper）"
  }
  $targetDir = Join-Path $stage 'relayup'
  New-Item -ItemType Directory -Force -Path $targetDir | Out-Null
  Copy-Item -LiteralPath $source -Destination $targetDir
}

$configExample = Join-Path $root 'deploy\config.toml.example'
if (Test-Path -LiteralPath $configExample) {
  Copy-Item -LiteralPath $configExample -Destination $stage
} else {
  Write-Warning "未找到 $configExample，分发包将不含配置样例"
}

# 包内 README 面向终端用户：双击用法、WebView2 依赖与安装地址、浏览器访问方式。
$packageReadme = Join-Path $PSScriptRoot 'package-readme.md'
if (Test-Path -LiteralPath $packageReadme) {
  $readmeText = Get-Content -LiteralPath $packageReadme -Raw -Encoding UTF8
  if (-not $includeShell) {
    $readmeText = $readmeText -replace '(?m)^(# 小兔进销存（Windows）)',
      "`$1`r`n`r`n> 注意：本包不含桌面窗口 xiaotu-shell.exe，请直接用「方式二：用浏览器访问」。`r`n"
  }
  Set-Content -LiteralPath (Join-Path $stage 'README.md') -Value $readmeText -Encoding UTF8
} else {
  Write-Warning "未找到 $packageReadme，分发包将不含说明文件"
}

# logs 目录放一个占位文件，解压后不会被当成空目录忽略。
Set-Content -LiteralPath (Join-Path $stage 'logs\.keep') -Value '运行日志写入此目录（app.log）' -Encoding UTF8

# 只报告打包机上的 WebView2 状态，供出包前确认；真正的要求写在包内 README。
$wv2Keys = @(
  'HKLM:\SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}',
  'HKLM:\SOFTWARE\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}',
  'HKCU:\SOFTWARE\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
)
$wv2Version = $null
foreach ($key in $wv2Keys) {
  if (Test-Path -LiteralPath $key) {
    $pv = (Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue).pv
    if ($pv) { $wv2Version = $pv; break }
  }
}

if ($NoArchive) {
  Write-Host "已生成目录：$stage"
} else {
  if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
  # 压缩目录本身（不加 \*），解压后得到单层 xiaotu-inventory-<版本>-win64\ 目录。
  Compress-Archive -Path $stage -DestinationPath $zipPath -CompressionLevel Optimal
}

Write-Host ''
Write-Host ("模式：{0}" -f $(if ($includeShell) { '桌面壳 + 服务端（双击即用）' } else { '仅服务端（浏览器访问）' }))
Write-Host ("包内文件：{0}" -f ((Get-ChildItem -LiteralPath $stage -Recurse -File |
  ForEach-Object { $_.FullName.Substring($stage.Length + 1) }) -join ', '))
if ($includeShell) {
  if ($wv2Version) {
    Write-Host "WebView2 Runtime（本打包机）：$wv2Version"
  } else {
    Write-Warning '本打包机未检测到 WebView2 Runtime；目标机器仍需安装，包内 README 已写明下载地址。'
  }
}
if (-not $NoArchive) {
  $zip = Get-Item -LiteralPath $zipPath
  $hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash
  Write-Host "分发包：$($zip.FullName)"
  Write-Host ("大小：{0:N2} MB" -f ($zip.Length / 1MB))
  Write-Host "SHA256：$hash"
  # 临时解压目录用完即删，避免残留在 dist/ 或临时目录
  Remove-Item -LiteralPath $stageRoot -Recurse -Force -ErrorAction SilentlyContinue
}
