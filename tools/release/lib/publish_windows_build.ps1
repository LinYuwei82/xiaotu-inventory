# ---- Build：必须等于编译时的 -DXIAOTU_BUILD ----
# 解析顺序：-Build 显式传入 → CMakeCache → 绿色包内 xiaotu-shell.exe 的
# "XIAOTU_BUILD=<digits>" 标记 → gen_build.py 兜底；取到后与 CMakeCache 交叉校验。
# 与 Mote / DevCard 的 Windows 发布脚本同一口径。
$BuildSource = "参数 -Build"
if ([string]::IsNullOrWhiteSpace($Build)) {
    $cachePath = Join-Path $root "build\windows\CMakeCache.txt"
    if (-not (Test-Path -LiteralPath $cachePath)) {
        # 兼容旧 preset 的构建目录
        foreach ($candidate in @(
            (Join-Path $root "build\windows\CMakeCache.txt"),
            (Join-Path $root "build\CMakeCache.txt")
        )) {
            if (Test-Path -LiteralPath $candidate) { $cachePath = $candidate; break }
        }
    }
    if (Test-Path -LiteralPath $cachePath) {
        $cacheText = Get-Content -LiteralPath $cachePath -Raw
        $match = [regex]::Match($cacheText, 'XIAOTU_BUILD:[A-Z]+=(\d+)')
        if ($match.Success) { $Build = $match.Groups[1].Value; $BuildSource = "CMakeCache" }
    }
}
if ([string]::IsNullOrWhiteSpace($Build)) {
    # 兜底：直接从绿色包里的 xiaotu-shell.exe 识别（updater_win.cpp 内嵌 "XIAOTU_BUILD=<digits>"）
    if ([string]::IsNullOrWhiteSpace($ZipPath)) {
        $ZipPath = Join-Path $root "dist\xiaotu-inventory-$Version-win64.zip"
    }
    if (Test-Path -LiteralPath $ZipPath) {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zipForBuild = [IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $ZipPath).Path)
        try {
            $entryForBuild = $zipForBuild.Entries | Where-Object {
                $_.FullName.EndsWith("xiaotu-shell.exe", [StringComparison]::OrdinalIgnoreCase)
            } | Select-Object -First 1
            if ($entryForBuild) {
                $tmpExe = Join-Path $env:TEMP ("xiaotu-build-" + [guid]::NewGuid().ToString("N") + ".exe")
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entryForBuild, $tmpExe)
                try {
                    $ascii = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($tmpExe))
                    $m = [regex]::Match($ascii, 'XIAOTU_BUILD=(\d+)')
                    if ($m.Success) { $Build = $m.Groups[1].Value; $BuildSource = "绿色包内 xiaotu-shell.exe" }
                } finally {
                    Remove-Item $tmpExe -Force -ErrorAction SilentlyContinue
                }
            }
        } finally {
            $zipForBuild.Dispose()
        }
    }
}
if ([string]::IsNullOrWhiteSpace($Build)) {
    # 最后兜底：按当前 git 计数生成（与编译值不一定相同，因此显式提示来源）
    $genBuild = Join-Path $root "tools\release\gen_build.py"
    if (Test-Path -LiteralPath $genBuild) {
        # PS 5.1 下原生命令写 stderr 会被当成终止错误并绕过 $LASTEXITCODE 判断，
        # 这里临时放宽 EAP 并合并 stderr，失败时仍落到下面的统一提示。
        $prevEap = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        $genOutput = & $pyArgs.Source $genBuild --product xiaotu --repo-root $root 2>&1
        $ErrorActionPreference = $prevEap
        $genText = ($genOutput | Out-String).Trim()
        if ($LASTEXITCODE -eq 0 -and $genText -match '^\d+$') {
            $Build = $genText
            $BuildSource = "gen_build.py"
            Write-Host "[警告] 未找到 CMakeCache / 绿色包构建痕迹，按当前 git 计数生成构建号；如与编译值不一致，请用 -Build 显式指定"
        }
    }
}
if ([string]::IsNullOrWhiteSpace($Build)) {
    Fail "未能确定编译时的 XIAOTU_BUILD。请用 -Build <构建号> 显式传入，或先跑 tools\package\package_windows.ps1（会自动生成并写进 CMakeCache）"
}
if ($Build -notmatch '^\d+$') { Fail "非法构建号：$Build（应为纯数字）" }

# 二次验证：与 CMakeCache 里的 XIAOTU_BUILD 一致（防止 -Build 与编译值不同步）
if ($BuildSource -ne "CMakeCache") {
    $cachePath = Join-Path $root "build\windows\CMakeCache.txt"
    if (-not (Test-Path -LiteralPath $cachePath)) {
        foreach ($candidate in @(
            (Join-Path $root "build\windows\CMakeCache.txt"),
            (Join-Path $root "build\CMakeCache.txt")
        )) {
            if (Test-Path -LiteralPath $candidate) { $cachePath = $candidate; break }
        }
    }
    if (Test-Path -LiteralPath $cachePath) {
        $cachedMatch = [regex]::Match((Get-Content -LiteralPath $cachePath -Raw), 'XIAOTU_BUILD:[A-Z]+=(\d+)')
        if ($cachedMatch.Success) {
            $cachedBuild = $cachedMatch.Groups[1].Value
            if ($cachedBuild -ne $Build) {
                Fail "-Build $Build 与编译时 CMakeCache XIAOTU_BUILD=$cachedBuild 不一致；请保持同步（或清理构建目录重编）"
            }
            Write-Host "构建号：$Build（来源 $BuildSource，CMakeCache 一致 ✓）"
        } else {
            Write-Host "构建号：$Build（来源 $BuildSource，CMakeCache 未找到 XIAOTU_BUILD，跳过二次验证）"
        }
    } else {
        Write-Host "构建号：$Build（来源 $BuildSource，无 CMakeCache，跳过二次验证）"
    }
} else {
    Write-Host "构建号：$Build（来源 $BuildSource）"
}

