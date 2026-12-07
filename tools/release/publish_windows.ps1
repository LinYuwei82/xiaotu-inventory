# 小兔进销存 · Windows 在线更新发布（OSS 清单，更新清单 Schema v2）
#
# 输入：tools\package\package_windows.ps1 产出的 setup.exe + 可选绿色包 zip
# 动作：生成 Ed25519 签名的 manifest.json（v2）→ 上传 dl.xiaotu.online → 线上门禁
#
# 与 macOS（publish_macos.sh）的分工：
#   macOS   appcast.xml（Sparkle 验签）+ manifest.json（v2）→ .dmg
#   Windows 没有 Sparkle，只发 manifest.json（v2）→ setup.exe + 可选绿色包 zip
#   客户端只读 platforms.windows：先比 version、同版本再比 build
#
# 重要：BUILD 必须等于 Windows 侧编译时的 -DXIAOTU_BUILD，否则客户端会反复提示同一版本。
# -Build 可省略：依次从 CMakeCache、绿色包内 xiaotu-shell.exe 的 "XIAOTU_BUILD=<digits>"
# 标记自动识别，最后才用 gen_build.py 按当前 git 计数生成；识别后与 CMakeCache 交叉校验。
#
# 目录约定（v2 命名：<product>-<version>-<os>-<arch>-<type>.<ext>）：
#   oss://<bucket>/xiaotu/xiaotu-<ver>-win64-setup.exe           长缓存 immutable
#   oss://<bucket>/xiaotu/xiaotu-<ver>-win64-portable.zip        存在时一并上传
#   oss://<bucket>/xiaotu/updates/<channel>/manifest.json         60 秒缓存
#   oss://<bucket>/xiaotu/release-notes-<ver>.html               3600 秒缓存（仓库存在说明页时）
#
# 凭据与签名私钥：
#   OSS 凭据：环境变量 OSS_ACCESS_KEY_ID / OSS_ACCESS_KEY_SECRET，或
#             %USERPROFILE%\.config\xiaotu-updates\.env（与 Mac 同路径风格）
#   清单签名私钥：~/.config/xiaotu-updates/update_signing_2026.pem（Ed25519 PKCS#8 PEM）
#             或 CI 环境变量 XIAOTU_UPDATE_SIGNING_KEY（PEM 内容）
#
# 用法：
#   powershell -ExecutionPolicy Bypass -File tools\release\publish_windows.ps1 -Build <tag 序号>
#   powershell -ExecutionPolicy Bypass -File tools\release\publish_windows.ps1 -SkipUpload   # 构建号自动识别
#   powershell ... -NotesOnly                         # 只补发说明页，不需要 setup / zip / Build
#   powershell ... -SetupPath ... -ZipPath ... -Build <tag 序号>
#   powershell ... -Rollout 10 -Build <tag 序号>       # 灰度 10%
#   powershell ... -AllowBuildDrift -Build <tag 序号>  # 单平台热修：放行同版本 build 差异
#   powershell ... -Mandatory -MandatoryReason SECURITY -MandatoryDeadline 2026-12-01T00:00:00Z

param(
    [string]$SetupPath = "",
    [string]$ZipPath = "",
    [ValidateSet("stable", "beta")][string]$Channel = "stable",
    [string]$CdnDomain = "https://dl.xiaotu.online",
    [string]$ProductDir = "xiaotu",
    [string]$MinOs = "10.0",
    [string]$Build = "",
    [string]$EnvFile = "",
    [string]$SignKeyPath = "",
    [string]$KeyId = "2026-11",
    [switch]$SkipUpload,
    [switch]$NotesOnly,
    [switch]$AllowBuildDrift,
    [int]$Rollout = 100,
    [switch]$Mandatory,
    [string]$MandatoryReason = "",
    [string]$MandatoryDeadline = ""
)

$ErrorActionPreference = "Stop"

# ---- 仓库根 ----
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

# 本地产物与清单统一落在仓库根 dist\
$distDir = Join-Path $root "dist"
New-Item -ItemType Directory -Force -Path $distDir | Out-Null

function Fail([string]$message) {
    Write-Host "[失败] $message" -ForegroundColor Red
    exit 1
}

# 灰度 / 强制更新参数校验：唯一实现在 tools/release/publish_args.py（三仓库共享）。
# 非 0 退出直接 exit 2，脚本里不再重复 if 校验。
# Windows 上 python3 常是 Microsoft Store 的占位程序（退出码 9009），优先用 python
$pyArgs = Get-Command python -ErrorAction SilentlyContinue
if (-not $pyArgs) { $pyArgs = Get-Command python3 -ErrorAction SilentlyContinue }
if (-not $pyArgs) { Fail "找不到 python（publish_args / manifest_v2 需要）" }
$mandatoryArg = if ($Mandatory) { "1" } else { "0" }
$argsOutput = & $pyArgs.Source (Join-Path $root "tools\release\publish_args.py") validate `
    "--product=xiaotu" "--rollout=$Rollout" "--mandatory=$mandatoryArg" `
    "--mandatory-reason=$MandatoryReason" "--mandatory-deadline=$MandatoryDeadline" --emit sh
if ($LASTEXITCODE -ne 0) {
    $argsOutput | Out-Host
    Write-Host "[失败] 发布参数校验失败（publish_args.py 退出码 $LASTEXITCODE）"
    exit 2
}
foreach ($line in @($argsOutput)) {
    if ($line -notmatch "^([A-Z_]+)='(.*)'$") { continue }
    $key = $Matches[1]
    $val = $Matches[2].Replace("'\''", "'")
    switch ($key) {
        "ROLLOUT_PERCENT"    { $Rollout = [int]$val }
        "MANDATORY_ON"       { $Mandatory = ($val -eq "1") }
        "MANDATORY_REASON"   { $MandatoryReason = $val }
        "MANDATORY_DEADLINE" { $MandatoryDeadline = $val }
    }
}

# ---- 凭据文件解析：环境变量优先，其次 %USERPROFILE%\.config\xiaotu-updates\.env ----
function Import-EnvFile([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) { return }
    Get-Content -LiteralPath $path | ForEach-Object {
        $line = $_.Trim()
        if (-not $line -or $line.StartsWith("#")) { return }
        $pair = $line -split "=", 2
        if ($pair.Count -ne 2) { return }
        $name = $pair[0].Trim()
        if ($name -match '^export\s+(.+)$') { $name = $Matches[1].Trim() }
        $value = $pair[1].Trim().Trim('"').Trim("'")
        if ($name) { Set-Item -Path "Env:$name" -Value $value }
    }
}
if (-not $EnvFile) { $EnvFile = Join-Path $env:USERPROFILE ".config\xiaotu-updates\.env" }
Import-EnvFile $EnvFile

Write-Host "===== 小兔进销存 · Windows 发布 ====="
Write-Host ""

# ---- 读取版本 ----
$versionFile = Join-Path $root "VERSION.txt"
if (-not (Test-Path -LiteralPath $versionFile)) { Fail "无法读取 VERSION.txt：$versionFile" }
$Version = (Get-Content -LiteralPath $versionFile -Raw).Trim()
if ($Version -notmatch '^\d+\.\d+\.\d+$') { Fail "VERSION.txt 内容不是 x.y.z 形式：$Version" }
Write-Host "版本：$Version   通道：$Channel"

# NOTES_ONLY 分支保持原执行顺序；无论点源文件如何处理 exit，都不进入完整发布。
if ($NotesOnly) {
    . (Join-Path $PSScriptRoot "lib\publish_windows_notes.ps1")
    exit 0
}

# Build 识别顺序不变：-Build → CMakeCache → 绿色包内 xiaotu-shell.exe → gen_build.py。
# CMakeCache 交叉校验也在 lib\publish_windows_build.ps1。
. (Join-Path $PSScriptRoot "lib\publish_windows_build.ps1")

# ---- 签名私钥 ----
if (-not $SignKeyPath) {
    if (-not [string]::IsNullOrWhiteSpace($env:XIAOTU_UPDATE_SIGNING_KEY)) {
        $SignKeyPath = Join-Path $env:TEMP ("xiaotu-manifest-key-" + [guid]::NewGuid().ToString("N") + ".pem")
        [IO.File]::WriteAllText($SignKeyPath, $env:XIAOTU_UPDATE_SIGNING_KEY, (New-Object System.Text.UTF8Encoding($false)))
    } else {
        $SignKeyPath = Join-Path $env:USERPROFILE ".config\xiaotu-updates\update_signing_2026.pem"
    }
}
if (-not (Test-Path -LiteralPath $SignKeyPath)) {
    Fail "签名私钥不存在：$SignKeyPath（或设置环境变量 XIAOTU_UPDATE_SIGNING_KEY）"
}

# ---- 定位产物（setup.exe 必填，zip 可选）----
if (-not $SetupPath) {
    $SetupPath = Join-Path $root "dist\xiaotu-inventory-$Version-win64-setup.exe"
}
if (-not (Test-Path -LiteralPath $SetupPath)) {
    Fail "安装包不存在：$SetupPath（先跑 tools\package\package_windows.ps1）"
}
$SetupFull = (Resolve-Path $SetupPath).Path

if (-not $ZipPath) {
    $ZipPath = Join-Path $root "dist\xiaotu-inventory-$Version-win64.zip"
}
$ZipFull = ""
if (Test-Path -LiteralPath $ZipPath) {
    $ZipFull = (Resolve-Path $ZipPath).Path
}

# v2 远端命名（本地产物名保持构建输出不变，上传时按 v2 改名）
$V2SetupName = "$ProductDir-$Version-win64-setup.exe"
$V2ZipName = "$ProductDir-$Version-win64-portable.zip"
$SetupKey = "$ProductDir/$V2SetupName"
$ZipKey = "$ProductDir/$V2ZipName"
$SetupUrl = "$CdnDomain/$SetupKey"
$ZipUrl = "$CdnDomain/$ZipKey"
$ManifestKey = "$ProductDir/updates/$Channel/manifest.json"
$ManifestUrl = "$CdnDomain/$ManifestKey"

$SetupSize = (Get-Item -LiteralPath $SetupFull).Length
$SetupSha256 = (Get-FileHash -LiteralPath $SetupFull -Algorithm SHA256).Hash.ToLower()

if ($ZipFull) {
    $ZipSize = (Get-Item -LiteralPath $ZipFull).Length
    $ZipSha256 = (Get-FileHash -LiteralPath $ZipFull -Algorithm SHA256).Hash.ToLower()
} else {
    $ZipSize = 0
    $ZipSha256 = ""
}

# ---- 发行说明 ----
$NotesFile = Join-Path $root "docs\release-notes-$Version.html"
$NotesUrl = ""
$NotesKey = ""
if (Test-Path -LiteralPath $NotesFile) {
    $NotesKey = "$ProductDir/release-notes-$Version.html"
    $NotesUrl = "$CdnDomain/$NotesKey"
} else {
    Write-Host "提示：未找到 docs\release-notes-$Version.html，清单不写 notes_url"
}

Write-Host ""
Write-Host "产物："
Write-Host "  setup    : $SetupFull  ($SetupSize B)"
Write-Host "  zip      : $(if ($ZipFull) { $ZipFull + "  ($ZipSize B)" } else { '（未提供，仅发布安装包）' })"
Write-Host "  v2 setup : $SetupUrl"
if ($ZipFull) { Write-Host "  v2 zip   : $ZipUrl" }
Write-Host "  manifest : $ManifestUrl"
if ($NotesUrl) { Write-Host "  notes_url: $NotesUrl" }

# ---- Python ----
$python = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $python) { Fail "找不到 python（manifest_v2 / guard / oss2 都需要）" }

. (Join-Path $PSScriptRoot "lib\publish_windows_manifest_guard.ps1")

. (Join-Path $PSScriptRoot "lib\publish_windows_upload.ps1")

. (Join-Path $PSScriptRoot "lib\publish_windows_online_verify.ps1")

# ---- 完成 ----
Write-Host ""
Write-Host "================ 发布完成 ================"
Write-Host ("  版本 / build : {0} / {1}" -f $Version, $Build)
Write-Host ("  setup URL    : {0}" -f $SetupUrl)
Write-Host ("  setup SHA256 : {0}" -f $SetupSha256)
if ($ZipFull) {
    Write-Host ("  zip URL      : {0}" -f $ZipUrl)
    Write-Host ("  zip SHA256   : {0}" -f $ZipSha256)
}
Write-Host ("  manifest     : {0}" -f $ManifestUrl)
Write-Host ("  签名 key_id  : {0}" -f $KeyId)
Write-Host ""
Write-Host "  下载页（pre.xiaotu.online/download）由 site.js 读 manifest.json 自动同步，无需改 HTML"
