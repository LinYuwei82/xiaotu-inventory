# ---- ① 生成 manifest.json（v2，Ed25519 签名）----
Write-Host ""
Write-Host "===== ① 生成 manifest.json（v2）"
$manifestPath = Join-Path $distDir "manifest.json"

# 另一平台段可能已在线上：先取线上清单，--prev 合并后整体重签
# （dist\manifest.json 是持久文件，每次都先拉线上覆盖，避免拿旧版本当 --prev）
try {
    Invoke-WebRequest -Uri $ManifestUrl -OutFile $manifestPath -UseBasicParsing -TimeoutSec 15
} catch {
    Remove-Item -LiteralPath $manifestPath -ErrorAction SilentlyContinue
}

$manifestArgs = @(
    "generate", "--product", $ProductDir, "--channel", $Channel,
    "--platform", "windows", "--version", $Version, "--build", $Build,
    "--min-os", $MinOs, "--key-id", $KeyId,
    "--artifact", "setup=$SetupFull",
    "--key", $SignKeyPath, "--out", $manifestPath
)
if ($ZipFull) { $manifestArgs += @("--artifact", "portable=$ZipFull") }
$manifestArgs += @("--rollout", "$Rollout")
if ($Mandatory) {
    $manifestArgs += @("--mandatory", "--mandatory-reason", $MandatoryReason)
    if ($MandatoryDeadline) { $manifestArgs += @("--mandatory-deadline", $MandatoryDeadline) }
    Write-Host "  更新策略：灰度 $Rollout% · 强制更新（$MandatoryReason$(if ($MandatoryDeadline) { "，截止 $MandatoryDeadline" })）"
} else {
    Write-Host "  更新策略：灰度 $Rollout% · 非强制"
}
if ($NotesUrl) { $manifestArgs += @("--notes-url", $NotesUrl) }
if (Test-Path -LiteralPath $manifestPath) { $manifestArgs += @("--prev", $manifestPath) }

& $python (Join-Path $root "tools\release\manifest_v2.py") @manifestArgs
if ($LASTEXITCODE -ne 0) { Fail "manifest_v2 generate 失败" }
if (-not (Test-Path -LiteralPath $manifestPath)) { Fail "清单未生成：$manifestPath" }

# 本地验签
& $python (Join-Path $root "tools\release\manifest_v2.py") verify `
    --manifest $manifestPath --key $SignKeyPath --artifact "setup=$SetupFull"
if ($LASTEXITCODE -ne 0) { Fail "本地验签失败" }
if ($ZipFull) {
    & $python (Join-Path $root "tools\release\manifest_v2.py") verify `
        --manifest $manifestPath --key $SignKeyPath --artifact "portable=$ZipFull"
    if ($LASTEXITCODE -ne 0) { Fail "绿色包验签失败" }
}

$pubHexLine = & $python (Join-Path $root "tools\release\manifest_v2.py") pubkey --key $SignKeyPath
$PubHex = (($pubHexLine -join "") -replace '.*：', '').Trim()
Write-Host "  key-id   : $KeyId"
Write-Host "  pub-hex  : $PubHex"
if ($NotesUrl) { Write-Host "  notes_url: $NotesUrl" }

# ---- ② 门禁（guard，v2）----
Write-Host ""
Write-Host "===== ② 发布门禁"
$guardArgs = @(
    "--product", $ProductDir, "--kind", "win", "--channel", $Channel,
    "--manifest", $manifestPath,
    "--pub-hex", $PubHex, "--build", $Build,
    "--file", $SetupFull, "--name", $V2SetupName
)
if ($ZipFull) {
    $guardArgs += @("--zip", $ZipFull, "--zip-name", $V2ZipName)
}
# 单平台热修：同版本时 Windows build 可以高于 macOS build，但必须显式放行，
# 并在发布记录写明原因（与 guard.py 的 --allow-build-drift 同一口径）。
if ($AllowBuildDrift) { $guardArgs += "--allow-build-drift" }
if ($SkipUpload) { $guardArgs += "--offline" }

& $python (Join-Path $root "tools\release\guard.py") preflight @guardArgs
if ($LASTEXITCODE -ne 0) { Fail "guard preflight 未通过（v2 命名/版本/覆盖/内嵌地址/签名）" }

