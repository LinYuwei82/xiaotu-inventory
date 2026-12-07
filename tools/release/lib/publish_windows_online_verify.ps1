# ---- ④ 线上校验 ----
Write-Host ""
Write-Host "===== ④ 线上校验"
if ($SkipUpload) {
    Write-Host "  （跳过）本地清单：$manifestPath"
} else {
    $ProgressPreference = "SilentlyContinue"

    # 4a. setup.exe 可下载且大小一致
    try {
        $head = Invoke-WebRequest -Uri $SetupUrl -Method Head -UseBasicParsing -TimeoutSec 30
        if ($head.StatusCode -eq 200 -and [int64]$head.Headers["Content-Length"] -eq $SetupSize) {
            Write-Host "  ✓ setup.exe 可下载，长度与本地一致（$SetupSize B）"
        } else {
            Write-Host "  ✗ setup.exe 校验异常：HTTP $($head.StatusCode) 长度 $($head.Headers['Content-Length'])"
        }
    } catch {
        Write-Host "  ✗ setup.exe 不可访问：$($_.Exception.Message)"
    }

    # 4b. manifest.json 内容正确
    try {
        $live = Invoke-WebRequest -Uri $ManifestUrl -UseBasicParsing -TimeoutSec 30
        $shaPattern = [regex]::Escape($SetupSha256)
        $versionPattern = '"version":\s*"' + [regex]::Escape($Version) + '"'
        $setupUrlPattern = '"url":\s*"' + [regex]::Escape($SetupUrl) + '"'
        $buildPattern = '"build":\s*' + $Build
        if ($live.StatusCode -eq 200 -and
            $live.Content -match $shaPattern -and
            $live.Content -match $versionPattern -and
            $live.Content -match $buildPattern -and
            $live.Content -match $setupUrlPattern) {
            Write-Host "  ✓ manifest.json 版本 / build / SHA256 / URL 均与产物一致"
        } else {
            Write-Host "  ✗ manifest.json 内容异常"
        }
    } catch {
        Write-Host "  ✗ manifest.json 不可访问：$($_.Exception.Message)"
    }

    # 4c. zip（绿色包）
    if ($ZipFull) {
        try {
            $head = Invoke-WebRequest -Uri $ZipUrl -Method Head -UseBasicParsing -TimeoutSec 30
            if ($head.StatusCode -eq 200 -and [int64]$head.Headers["Content-Length"] -eq $ZipSize) {
                Write-Host "  ✓ portable.zip 可下载，长度与本地一致（$ZipSize B）"
            } else {
                Write-Host "  ✗ portable.zip 校验异常：HTTP $($head.StatusCode)"
            }
        } catch {
            Write-Host "  ✗ portable.zip 不可访问：$($_.Exception.Message)"
        }
    }

    # 4d. notes_url
    if ($NotesUrl) {
        try {
            $head = Invoke-WebRequest -Uri $NotesUrl -Method Head -UseBasicParsing -TimeoutSec 30
            if ($head.StatusCode -eq 200) {
                Write-Host "  ✓ release-notes 可访问"
            } else {
                Write-Host "  ✗ release-notes 校验异常：HTTP $($head.StatusCode)"
            }
        } catch {
            Write-Host "  ✗ release-notes 不可访问：$($_.Exception.Message)"
        }
    }

    # 4e. guard verify-live
    Write-Host ""
    Write-Host "===== ④b 线上门禁（guard）"
    & $python (Join-Path $root "tools\release\guard.py") verify-live @guardArgs
    if ($LASTEXITCODE -ne 0) { Fail "guard verify-live 未通过" }
}

