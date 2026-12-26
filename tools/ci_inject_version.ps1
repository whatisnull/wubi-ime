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


# ---------- 换 CLSID + Profile GUID（每次 Windows 发版自动换一对） ----------
# Windows TSF 会把输入法 DLL 加载进每个用过输入法的进程。CLSID 不变时，升级前已经打开的
# 程序会一直用进程里缓存的旧壳 DLL（旧界面的 bug / 性能问题都修不到），即使注册表已经指向
# 新版本目录也没用；旧引擎也会被旧目录继续拉起。这里按版本号确定性地生成一对新 GUID：
# 安装器把新 GUID 注册为新输入法，把旧 GUID 的条目从列表和注册表里摘掉，已打开的程序
# 下次切到「王的五笔」就会加载新版 DLL，不用重启程序或注销。
function Get-DeterministicGuid([string]$seed) {
    $md5 = [System.Security.Cryptography.MD5]::Create()
    $hash = $md5.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($seed))
    $b = New-Object byte[] 16
    [Array]::Copy($hash, 0, $b, 0, 16)
    return [System.Guid]::new($b)
}
function GuidToSs([guid]$g) { '{' + $g.ToString().ToUpper() + '}' }
function GuidToCpp([guid]$g) {
    $b = $g.ToByteArray()
    ('0x{0:x8}, 0x{1:x4}, 0x{2:x4}, {{0x{3:x2}, 0x{4:x2}, 0x{5:x2}, 0x{6:x2}, 0x{7:x2}, 0x{8:x2}, 0x{9:x2}, 0x{10:x2}}}' -f `
        [BitConverter]::ToUInt32($b, 0), [BitConverter]::ToUInt16($b, 4), [BitConverter]::ToUInt16($b, 6), `
        $b[8], $b[9], $b[10], $b[11], $b[12], $b[13], $b[14], $b[15])
}
function Set-GuidBlock([string]$text, [string]$marker, [string]$cppBody, [string]$commentSs) {
    $m = [regex]::Match($text, "static const (CLSID|GUID)\s+" + [regex]::Escape($marker) + "\s*=\s*\{")
    if (-not $m.Success) { throw "common.h 里找不到 $marker 的声明" }
    $end = $text.IndexOf('};', $m.Index)
    if ($end -lt 0) { throw "$marker 结构体没有结尾" }
    $end += 2
    $head = $text.Substring(0, $m.Index)
    $head = [regex]::Replace($head, '(?m)[ \t]*//[ \t]*\{[0-9A-Fa-f-]{36}\}[ \t]*\r?\n[ \t]*$', '')
    $head = $head.TrimEnd("`r", "`n", " ", "`t")
    $tail = $text.Substring($end)
    $decl = 'static const ' + $m.Groups[1].Value + ' ' + $marker + ' = {' + "`r`n    " + $cppBody + "`r`n};"
    return $head + "`r`n// " + $commentSs + "`r`n" + $decl + $tail
}
$newClsid = Get-DeterministicGuid "whatisnull-wubi-ime-clsid-v$Version"
$newProfile = Get-DeterministicGuid "whatisnull-wubi-ime-profile-v$Version"
$clsSs = GuidToSs $newClsid
$profSs = GuidToSs $newProfile
$commonPath = Join-Path $root 'src\common.h'
$commonText = [System.IO.File]::ReadAllText($commonPath, [System.Text.Encoding]::UTF8)
$commonText = Set-GuidBlock $commonText 'CLSID_WubiIME' (GuidToCpp $newClsid) $clsSs
$commonText = Set-GuidBlock $commonText 'GUID_WubiProfile' (GuidToCpp $newProfile) $profSs
if ($DryRun) {
    Write-Host "[DryRun] 将更新 CLSID=$clsSs Profile=$profSs"
} else {
    [System.IO.File]::WriteAllText($commonPath, $commonText, $utf8NoBom)
    Write-Host "已换 CLSID=$clsSs Profile=$profSs"
}

Write-Host "版本号处理完成：$Version"
