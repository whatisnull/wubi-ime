# 发版前校验：版本说明（WUBI_VERSION_TEXT）的首条必须等于本次发布版本。
# 起因：1.7.32~1.7.36 连着五个版本只改代码没补说明，界面里一直显示 1.7.31。
# 用法：pwsh -NoProfile -File tools/ci_check_notes.ps1 -Version 1.7.37
param(
    [Parameter(Mandatory = $true)][string]$Version
)

$ErrorActionPreference = 'Stop'

if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "版本号必须是 x.y.z 形式，收到：$Version"
}

$root = Split-Path -Parent $PSScriptRoot
$brand = Join-Path $root 'src/brand.h'
if (-not (Test-Path -LiteralPath $brand)) {
    throw "找不到 $brand"
}

$text = [System.IO.File]::ReadAllText($brand, [System.Text.Encoding]::UTF8)
$idx = $text.IndexOf('WUBI_VERSION_TEXT')
if ($idx -lt 0) {
    throw 'src/brand.h 里没有 WUBI_VERSION_TEXT'
}

$m = [regex]::Match($text.Substring($idx), '#\s*(\d+\.\d+\.\d+)\s*\|')
if (-not $m.Success) {
    throw '版本说明里找不到「# 版本|日期|标题」条目'
}

$first = $m.Groups[1].Value
if ($first -ne $Version) {
    Write-Host "::error::版本说明首条是 $first，本次发布是 $Version"
    Write-Host '请先在 src/brand.h 的 WUBI_VERSION_TEXT 顶部补上「# 本次版本|日期|本次改了什么」，再发版。'
    exit 1
}

# 软件更新页靠这个固定地址取版本信息，地址一旦被删改，用户就再也点不出新版本。
$urlIdx = $text.IndexOf('WUBI_APP_UPDATE_URL')
if ($urlIdx -lt 0) { throw 'src/brand.h 里没有 WUBI_APP_UPDATE_URL（软件更新地址）' }
$u = [regex]::Match($text.Substring($urlIdx), 'https://[^"]+')
if (-not $u.Success) { throw 'WUBI_APP_UPDATE_URL 不是合法的 https 地址' }
if ($u.Value -notmatch '/releases/latest/download/latest\.txt$') {
    Write-Host "::warning::更新地址不是约定的 latest.txt：$($u.Value)"
}

Write-Host "版本说明校验通过：首条 = $Version"
Write-Host "更新地址：$($u.Value)"
