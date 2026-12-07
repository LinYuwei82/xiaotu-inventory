# ---- NotesOnly：只补发说明页并重签清单 ----
if ($NotesOnly) {
    Write-Host ""
    Write-Host "===== 仅补发说明页（-NotesOnly）====="
    $NotesFile = Join-Path $root "docs\release-notes-$Version.html"
    if (-not (Test-Path -LiteralPath $NotesFile)) {
        Fail "发行说明不存在：$NotesFile（请先把说明页放到 docs\release-notes-$Version.html）"
    }
    $NotesKey = "$ProductDir/release-notes-$Version.html"
    $NotesUrl = "$CdnDomain/$NotesKey"
    Write-Host "说明页：$NotesFile"
    Write-Host "远端：$NotesUrl"

    # 签名私钥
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

    $python = (Get-Command python -ErrorAction SilentlyContinue).Source
    if (-not $python) { Fail "找不到 python" }

    $manifestUrl = "$CdnDomain/$ProductDir/updates/$Channel/manifest.json"
    $live = Join-Path $env:TEMP "xiaotu-manifest-live-$Version.json"
    $signed = Join-Path $root "dist\manifest.json"

    Write-Host "拉取线上清单：$manifestUrl"
    try {
        Invoke-WebRequest -Uri $manifestUrl -OutFile $live -UseBasicParsing -TimeoutSec 30
    } catch {
        Fail "拉取线上清单失败：$($_.Exception.Message)"
    }

    # 校验线上清单版本与本地 VERSION 一致
    $body = Get-Content -LiteralPath $live -Raw | ConvertFrom-Json
    $onlineVersions = @{}
    foreach ($platform in $body.platforms.PSObject.Properties) {
        $onlineVersions[$platform.Name] = $platform.Value.version
    }
    if ($onlineVersions.Count -eq 0 -or ($onlineVersions.Values | Select-Object -Unique).Count -ne 1 -or
        ($onlineVersions.Values | Select-Object -First 1) -ne $Version) {
        Fail "线上清单版本 $($onlineVersions.Values -join ',') 与 VERSION=$Version 不一致，已中止"
    }
    Write-Host "线上清单版本：$Version（$($onlineVersions.Keys -join ', ')）"

    Write-Host "重签清单：notes_url=$NotesUrl（platform=all）"
    & $python (Join-Path $root "tools\release\manifest_v2.py") resign `
        --manifest $live --key $SignKeyPath --notes-url $NotesUrl --platform all --out $signed
    if ($LASTEXITCODE -ne 0) { Fail "manifest_v2 resign 失败" }
    & $python (Join-Path $root "tools\release\manifest_v2.py") verify --manifest $signed --key $SignKeyPath
    if ($LASTEXITCODE -ne 0) { Fail "本地验签失败" }

    if ($SkipUpload) {
        Write-Host ""
        Write-Host "[SkipUpload] 生成完毕："
        Write-Host "  manifest.json：$signed"
        Write-Host "  release-notes：$NotesFile"
    } else {
        Write-Host ""
        Write-Host "===== 上传 ====="
        foreach ($name in @("OSS_ACCESS_KEY_ID", "OSS_ACCESS_KEY_SECRET", "OSS_BUCKET", "OSS_REGION")) {
            if (-not (Get-Item -Path "Env:$name" -ErrorAction SilentlyContinue)) {
                Fail "缺少环境变量 $name（或写进 $EnvFile）"
            }
        }

        # 凭据轮换自检：AccessKey 不得出现在受版本控制的文件里。
        # 用 git grep 直接扫已跟踪内容，避免 git ls-files 的转义路径在 PS 5.1
        # 下触发「Illegal characters in path」。
        $ak = $env:OSS_ACCESS_KEY_ID
        if (Test-Path -LiteralPath (Join-Path $root ".git")) {
            Push-Location $root
            $hits = @(git grep -l -F -- $ak 2>$null)
            Pop-Location
            if ($hits.Count -gt 0) {
                Fail ("AccessKey 出现在受版本控制的文件 {0} 里，已拒绝发布。请先移除该值，再到 RAM 控制台轮换这对密钥后重跑。" -f
                    ($hits -join ', '))
            }
        }

        $uploadScript = Join-Path $env:TEMP "xiaotu-notes-upload.py"
        $pyCode = @'
import os, oss2
bucket, region = os.environ["OSS_BUCKET"], os.environ["OSS_REGION"]
endpoint = f"https://oss-{region}.aliyuncs.com"
bkt = oss2.Bucket(oss2.Auth(os.environ["OSS_ACCESS_KEY_ID"],
                            os.environ["OSS_ACCESS_KEY_SECRET"]), endpoint, bucket)
bkt.put_object_from_file(os.environ["UPLOAD_NOTES_KEY"], os.environ["UPLOAD_NOTES_PATH"],
                         headers={"Cache-Control": "public, max-age=3600",
                                  "Content-Type": "text/html; charset=utf-8"})
bkt.put_object_from_file(os.environ["UPLOAD_MANIFEST_KEY"], os.environ["UPLOAD_MANIFEST_PATH"],
                         headers={"Cache-Control": "no-cache, max-age=60",
                                  "Content-Type": "application/json"})
print("  release-notes -> " + os.environ["UPLOAD_NOTES_KEY"])
print("  manifest.json -> " + os.environ["UPLOAD_MANIFEST_KEY"])
'@
        [IO.File]::WriteAllText($uploadScript, $pyCode, (New-Object System.Text.UTF8Encoding($false)))
        $env:UPLOAD_NOTES_PATH = $NotesFile
        $env:UPLOAD_NOTES_KEY = $NotesKey
        $env:UPLOAD_MANIFEST_PATH = $signed
        $env:UPLOAD_MANIFEST_KEY = "$ProductDir/updates/$Channel/manifest.json"
        & $python $uploadScript
        if ($LASTEXITCODE -ne 0) { Fail "上传失败" }
        Write-Host ""
        Write-Host "完成：仅补发说明页，setup / zip 未改动"
    }
    exit 0
}

