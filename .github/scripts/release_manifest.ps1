param(
  [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Version,
  [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Build,
  [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Channel,
  [AllowEmptyString()][string]$RolloutInput = '',
  [AllowEmptyString()][string]$RolloutVariable = '',
  [AllowEmptyString()][string]$ServerWhitelist = '',
  [AllowEmptyString()][string]$ShellWhitelist = ''
)

$ErrorActionPreference = 'Stop'
# 灰度首档：手动输入优先，其次仓库变量；都没有就失败，绝不回退到 generate 的默认 100。
$rolloutRaw = $RolloutInput.Trim()
if (-not $rolloutRaw) { $rolloutRaw = $RolloutVariable.Trim() }
if (-not $rolloutRaw) {
  Write-Host "未指定灰度比例：请设仓库变量 RELEASE_ROLLOUT_PERCENT（首档建议 10），或手动触发时填 rollout 输入。"
  Write-Host "不回退到默认值——manifest_v2.py generate 默认 100，那是全量发布。"
  exit 1
}
if ($rolloutRaw -notmatch '^[0-9]+$' -or [int]$rolloutRaw -gt 100) {
  Write-Host "灰度比例非法：'$rolloutRaw'（必须是 0–100 的整数，0 = 停量，只放行白名单）"
  exit 1
}
"ROLLOUT=$rolloutRaw" | Out-File -FilePath $env:GITHUB_ENV -Append
Write-Host "本次发布灰度首档：$rolloutRaw%"
# manifest_v2.py generate 只接受 1–100；rollout=0（停量、仅白名单放行）
# 由后面的 manifest_whitelist.py 写入，因此生成阶段先用 1 占位。
$rolloutGen = if ([int]$rolloutRaw -eq 0) { '1' } else { $rolloutRaw }
if ([int]$rolloutRaw -eq 0) {
  Write-Host '生成阶段用 1% 占位，最终由白名单步骤写成 0%（仅白名单放行）'
}
New-Item -ItemType Directory -Force dist | Out-Null
$keyPath = Join-Path $env:RUNNER_TEMP 'update_signing.pem'
[IO.File]::WriteAllText($keyPath, $env:XIAOTU_UPDATE_SIGNING_KEY.Replace("`n", "`r`n"))
$v = $Version; $b = $Build
# 发行说明页随发布上传到 OSS；清单里写 notes_url，客户端「更新说明」直接可打开
$notesFile = "docs/release-notes-$v.html"
$notesArgs = @()
if (Test-Path -LiteralPath $notesFile) {
  $notesUrl = "https://dl.xiaotu.online/xiaotu/release-notes-$v.html"
  $notesArgs = @('--notes-url', $notesUrl)
  Write-Host "清单写 notes_url：$notesUrl"
} else {
  Write-Host "未找到 $notesFile：清单不写 notes_url（不阻断发布）"
}
# 另一平台段已在线上：先拉线上清单作为 --prev 合并，否则只写 windows 会把 macOS 段丢掉
$prev = "dist/manifest.prev.json"
$prevArgs = @()
try {
  Invoke-WebRequest -Uri "https://dl.xiaotu.online/xiaotu/updates/$Channel/manifest.json" `
    -OutFile $prev -UseBasicParsing -Headers @{ 'Cache-Control' = 'no-cache' }
  $prevArgs = @('--prev', $prev)
  Write-Host "合并线上清单：$prev"
} catch {
  Write-Host "线上清单不可读（首次发布？），不合并"
}
python tools/release/manifest_v2.py generate `
  --product xiaotu --channel $Channel --platform windows `
  --version $v --build $b --min-os 10.0 --key-id 2026-11 `
  --rollout $rolloutGen `
  --artifact "setup=dist/xiaotu-inventory-$v-win64-setup.exe" `
  --artifact "portable=dist/xiaotu-inventory-$v-win64.zip" `
  --key $keyPath --out dist/manifest.json @prevArgs @notesArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python tools/release/manifest_v2.py verify `
  --manifest dist/manifest.json --key $keyPath `
  --artifact "setup=dist/xiaotu-inventory-$v-win64-setup.exe" `
  --artifact "portable=dist/xiaotu-inventory-$v-win64.zip"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# 壳更新：独立 v2 壳清单 + relayup 源（feed 为 v3 统一信封，无 detached .sig）。
#   全量发布给安装版 setup（Inno 全量，壳与 server 一起换）、给绿色版
#   shell-tree（relayup archive 整树替换）。清单里**不写 shell**：安装版若
#   选到 artifacts.shell，file 模式只替换 xiaotu-shell.exe，server 会永远
#   停在旧版，服务端业务修复传不到安装版用户。
#   只改壳的紧急热修由 publish_windows.sh SHELL_UPDATE_MODE=file 发布。
$shellTmp = Join-Path $env:RUNNER_TEMP "shell-extract"
Remove-Item -LiteralPath $shellTmp -Recurse -Force -ErrorAction SilentlyContinue
Expand-Archive -Path "dist/xiaotu-inventory-$v-win64.zip" -DestinationPath $shellTmp
$shellExe = Get-ChildItem -Path $shellTmp -Recurse -Filter xiaotu-shell.exe | Select-Object -First 1
if (-not $shellExe) { throw "绿色包内没有 xiaotu-shell.exe" }
Copy-Item $shellExe.FullName "dist/xiaotu-shell-$v-win64.exe" -Force
python tools/release/relayup_manifest.py generate `
  --version $v --build $b --channel $Channel `
  --artifact "dist/xiaotu-shell-$v-win64.exe" `
  --artifact-url "https://dl.xiaotu.online/xiaotu/xiaotu-shell-$v-win64.exe" `
  --key $keyPath --out-dir dist/shell-relayup
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python tools/release/make_tree_zip.py `
  --src "dist/xiaotu-inventory-$v-win64.zip" `
  --out "dist/xiaotu-shell-$v-win64-tree.zip"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python tools/release/relayup_manifest.py generate `
  --version $v --build $b --channel $Channel `
  --artifact "dist/xiaotu-shell-$v-win64-tree.zip" --archive `
  --artifact-url "https://dl.xiaotu.online/xiaotu/xiaotu-shell-$v-win64-tree.zip" `
  --key $keyPath --out-dir dist/shell-relayup-tree
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python tools/release/manifest_v2.py generate `
  --product xiaotu --channel $Channel --platform windows `
  --version $v --build $b --min-os 10.0 --key-id 2026-11 `
  --rollout $rolloutGen `
  --artifact "setup=dist/xiaotu-inventory-$v-win64-setup.exe" `
  --artifact "shell-tree=dist/xiaotu-shell-$v-win64-tree.zip" `
  --key $keyPath --out dist/shell/manifest.json @notesArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python tools/release/manifest_v2.py verify `
  --manifest dist/shell/manifest.json --key $keyPath `
  --artifact "setup=dist/xiaotu-inventory-$v-win64-setup.exe" `
  --artifact "shell-tree=dist/xiaotu-shell-$v-win64-tree.zip"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
# 灰度白名单：命中名单的设备无视 rollout_percent（含 0）都收到更新。
# 服务端清单与壳清单的 install_id 形状不同，分别由两个参数指定；
# 未指定时回退到 deploy/rollout_whitelist.txt（兼容旧的单一文件）。
# manifest_whitelist.py 会先验原签名再重签，因此这一步之后必须重新 verify。
$wlFile = 'deploy/rollout_whitelist.txt'
$targets = @(
  @{ Path = 'dist/manifest.json'; Label = '服务端'; Ids = $ServerWhitelist.Trim() }
  @{ Path = 'dist/shell/manifest.json'; Label = '壳'; Ids = $ShellWhitelist.Trim() }
)
foreach ($t in $targets) {
  if ($t.Ids) {
    Write-Host "写入灰度白名单：$($t.Path) ← $($t.Label)指定：$($t.Ids)"
    python tools/package/manifest_whitelist.py --manifest $t.Path --key $keyPath `
      --add $t.Ids --platform windows --rollout $rolloutRaw --out $t.Path
  } elseif (Test-Path -LiteralPath $wlFile) {
    Write-Host "写入灰度白名单：$($t.Path) ← $wlFile（未指定$($t.Label)专用白名单）"
    python tools/package/manifest_whitelist.py --manifest $t.Path --key $keyPath `
      --file $wlFile --platform windows --rollout $rolloutRaw --out $t.Path
  } elseif ([int]$rolloutRaw -eq 0) {
    # 没有白名单文件时也必须把 generate 的 1% 占位改回 0，否则停量档会误放量。
    Write-Host "未提供白名单且未找到 $wlFile：$($t.Path) 写回 rollout=0（无白名单放行）"
    python tools/package/manifest_whitelist.py --manifest $t.Path --key $keyPath `
      --platform windows --rollout $rolloutRaw --out $t.Path
  } else {
    Write-Host "未提供白名单：$($t.Path) 仅按 rollout=$rolloutRaw 分桶"
    continue
  }
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
# 无论是否写入白名单都重新验签，确保 0% 占位修正及两份最终清单可用。
python tools/release/manifest_v2.py verify `
  --manifest dist/manifest.json --key $keyPath `
  --artifact "setup=dist/xiaotu-inventory-$v-win64-setup.exe" `
  --artifact "portable=dist/xiaotu-inventory-$v-win64.zip"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python tools/release/manifest_v2.py verify `
  --manifest dist/shell/manifest.json --key $keyPath `
  --artifact "setup=dist/xiaotu-inventory-$v-win64-setup.exe" `
  --artifact "shell-tree=dist/xiaotu-shell-$v-win64-tree.zip"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$pubHex = (python tools/release/manifest_v2.py pubkey --key $keyPath) -replace '.*：', ''
"PUB_HEX=$pubHex" | Out-File -FilePath $env:GITHUB_ENV -Append
