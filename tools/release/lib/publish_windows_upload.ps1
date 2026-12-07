# ---- ③ 上传 OSS ----
if ($SkipUpload) {
    Write-Host ""
    Write-Host "===== ③ [SkipUpload] 跳过上传"
} else {
    Write-Host ""
    Write-Host "===== ③ 上传"
    foreach ($name in @("OSS_ACCESS_KEY_ID", "OSS_ACCESS_KEY_SECRET", "OSS_BUCKET", "OSS_REGION")) {
        if (-not (Get-Item -Path "Env:$name" -ErrorAction SilentlyContinue)) {
            Fail "缺少环境变量 $name（或写进 $EnvFile）"
        }
    }

    # 凭据轮换自检：AccessKey 不得出现在受版本控制的文件里。
    # 用 git grep 直接扫已跟踪内容：git ls-files 默认输出带引号的转义路径，
    # PS 5.1 下 Test-Path 会因中文路径报「Illegal characters in path」。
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

    $uploadScript = Join-Path $env:TEMP "xiaotu-publish-upload.py"
    $pyCode = @'
import os, oss2
bucket, region = os.environ["OSS_BUCKET"], os.environ["OSS_REGION"]
endpoint = f"https://oss-{region}.aliyuncs.com"
bkt = oss2.Bucket(oss2.Auth(os.environ["OSS_ACCESS_KEY_ID"],
                            os.environ["OSS_ACCESS_KEY_SECRET"]), endpoint, bucket)

bkt.put_object_from_file(os.environ["UPLOAD_SETUP_KEY"], os.environ["UPLOAD_SETUP_PATH"],
                         headers={"Cache-Control": "public, max-age=31536000, immutable",
                                  "Content-Type": "application/octet-stream"})
print("  setup        -> " + os.environ["UPLOAD_SETUP_KEY"])

if os.environ.get("UPLOAD_ZIP_KEY"):
    bkt.put_object_from_file(os.environ["UPLOAD_ZIP_KEY"], os.environ["UPLOAD_ZIP_PATH"],
                             headers={"Cache-Control": "public, max-age=31536000, immutable",
                                      "Content-Type": "application/zip"})
    print("  zip          -> " + os.environ["UPLOAD_ZIP_KEY"])

if os.environ.get("UPLOAD_NOTES_KEY"):
    bkt.put_object_from_file(os.environ["UPLOAD_NOTES_KEY"], os.environ["UPLOAD_NOTES_PATH"],
                             headers={"Cache-Control": "public, max-age=3600",
                                      "Content-Type": "text/html; charset=utf-8"})
    print("  release-notes-> " + os.environ["UPLOAD_NOTES_KEY"])

bkt.put_object_from_file(os.environ["UPLOAD_MANIFEST_KEY"], os.environ["UPLOAD_MANIFEST_PATH"],
                         headers={"Cache-Control": "no-cache, max-age=60",
                                  "Content-Type": "application/json"})
print("  manifest.json-> " + os.environ["UPLOAD_MANIFEST_KEY"])
'@
    [IO.File]::WriteAllText($uploadScript, $pyCode, (New-Object System.Text.UTF8Encoding($false)))

    $env:UPLOAD_SETUP_PATH = $SetupFull
    $env:UPLOAD_SETUP_KEY = $SetupKey
    $env:UPLOAD_MANIFEST_PATH = $manifestPath
    $env:UPLOAD_MANIFEST_KEY = $ManifestKey
    if ($ZipFull) {
        $env:UPLOAD_ZIP_PATH = $ZipFull
        $env:UPLOAD_ZIP_KEY = $ZipKey
    } else {
        Remove-Item Env:UPLOAD_ZIP_PATH -ErrorAction SilentlyContinue
        Remove-Item Env:UPLOAD_ZIP_KEY -ErrorAction SilentlyContinue
    }
    if ($NotesUrl) {
        $env:UPLOAD_NOTES_PATH = $NotesFile
        $env:UPLOAD_NOTES_KEY = $NotesKey
    } else {
        Remove-Item Env:UPLOAD_NOTES_PATH -ErrorAction SilentlyContinue
        Remove-Item Env:UPLOAD_NOTES_KEY -ErrorAction SilentlyContinue
    }

    & $python $uploadScript
    if ($LASTEXITCODE -ne 0) { Fail "上传失败（python 退出码 $LASTEXITCODE）" }
}

