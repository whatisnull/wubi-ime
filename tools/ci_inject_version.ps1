# 把版本号写进源码与资源：CI 用 tag 驱动发版时调用。
# 用法：pwsh -NoProfile -File tools\ci_inject_version.ps1 -Version 1.7.27 [-DryRun]
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'

if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "版本号必须是 x.y.z 形式，收到：$Version"
}

$root = Split-Path -Parent $PSScriptRoot
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)

function Update-Target {
    param([string]$RelPath, [string]$Pattern, [string]$Replacement)

    $full = Join-Path $root $RelPath
    if (-not (Test-Path -LiteralPath $full)) {
        throw "文件不存在：$full"
    }
    $text = [System.IO.File]::ReadAllText($full, [System.Text.Encoding]::UTF8)
    $new = [regex]::Replace($text, $Pattern, $Replacement)
    if ($new -eq $text) {
        Write-Warning "未匹配到可替换内容（可能已是目标版本）：$RelPath / $Pattern"
        return
    }
    if ($DryRun) {
        Write-Host "[DryRun] 将更新 $RelPath"
        return
    }
    [System.IO.File]::WriteAllText($full, $new, $utf8NoBom)
    Write-Host "已更新 $RelPath"
}

# 显示用版本字符串
Update-Target 'src/common.h' 'WUBI_VERSION\s*=\s*L"[^"]*"' "WUBI_VERSION   = L`"$Version`""
Update-Target 'src/brand.h' 'WUBI_VERSION_STR\s*=\s*L"[^"]*"' "WUBI_VERSION_STR = L`"$Version`""

# 安装程序资源里的四段式版本
$parts = $Version.Split('.')
$quad = "$($parts[0]),$($parts[1]),$($parts[2]),0"
Update-Target 'installer/setup.rc' 'FILEVERSION \d+,\d+,\d+,\d+' "FILEVERSION $quad"
Update-Target 'installer/setup.rc' 'PRODUCTVERSION \d+,\d+,\d+,\d+' "PRODUCTVERSION $quad"
Update-Target 'installer/setup.rc' 'VALUE "FileVersion", "[^"]*"' "VALUE `"FileVersion`", `"$Version.0`""
Update-Target 'installer/setup.rc' 'VALUE "ProductVersion", "[^"]*"' "VALUE `"ProductVersion`", `"$Version.0`""

# 设置中心资源里的四段式版本（漏了这处，设置程序右键属性会一直停在旧版本）
Update-Target 'manager/manager.rc' 'FILEVERSION \d+,\d+,\d+,\d+' "FILEVERSION $quad"
Update-Target 'manager/manager.rc' 'PRODUCTVERSION \d+,\d+,\d+,\d+' "PRODUCTVERSION $quad"
Update-Target 'manager/manager.rc' 'VALUE "FileVersion", "[^"]*"' "VALUE `"FileVersion`", `"$Version.0`""
Update-Target 'manager/manager.rc' 'VALUE "ProductVersion", "[^"]*"' "VALUE `"ProductVersion`", `"$Version.0`""

Write-Host "版本号处理完成：$Version"
