# 王的五笔 —— 换壳升级脚本（不需要重启任何已打开的程序）
#
# 原理：Windows 的输入法（TSF TIP）DLL 是加载进每个程序进程里的，同一个 CLSID 的 DLL
# 一旦被某个程序加载，那个进程内就永远是旧代码，除非关掉程序。这就是"改个输入法还要
# 重启浏览器"的根源。
# 反过来，如果换一对全新的 CLSID + Profile GUID，系统会把它当成"另一个新输入法"：
# 用户切过去时程序会重新创建对象、重新加载新目录里的 DLL，于是**已打开的程序无需重启**，
# 只需在 Win+Space 里选一下新条目。
#
# 因此约定：
#   · 只改引擎（编码/候选/词库/排序）→ 不用跑本脚本，重启 WubiEngine.exe 即可（甚至自动热重载词库）。
#   · 改了壳（WubiIME.dll 里的收键/上屏/候选窗/切换代码）→ 跑本脚本，换 GUID + 装到新的版本目录。
#
# 用法：  pwsh -File tools\upgrade.ps1 -Version 1.6.1
#         pwsh -File tools\upgrade.ps1 -Version 1.6.1 -SkipBuild   # 用现成的 build\*.dll/.exe

param(
    [Parameter(Mandatory = $true)][string]$Version,
    [switch]$SkipBuild,
    [switch]$KeepOldInList
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$CommonH = Join-Path $Root 'src\common.h'
$BrandH = Join-Path $Root 'src\brand.h'
$StateFile = Join-Path $PSScriptRoot '.tip-version.json'
$AppRoot = Join-Path $env:LOCALAPPDATA 'WubiIME'
$TargetDir = Join-Path $AppRoot $Version

function GuidToSs([guid]$g) { '{' + $g.ToString().ToUpper() + '}' }
function GuidToCpp([guid]$g) {
    $b = $g.ToByteArray()
    ('0x{0:x8}, 0x{1:x4}, 0x{2:x4}, {{0x{3:x2}, 0x{4:x2}, 0x{5:x2}, 0x{6:x2}, 0x{7:x2}, 0x{8:x2}, 0x{9:x2}, 0x{10:x2}}}' -f `
        [BitConverter]::ToUInt32($b, 0), [BitConverter]::ToUInt16($b, 4), [BitConverter]::ToUInt16($b, 6), `
        $b[8], $b[9], $b[10], $b[11], $b[12], $b[13], $b[14], $b[15])
}

# 把 `static const CLSID CLSID_WubiIME = { ... };` 整块（含上面那行 // {GUID} 注释）替换掉。
# 注意：不能再用 `\{[^}]*\}` 这种写法——CLSID 结构体里嵌套了 {0x..,..} 子括号，会被提前截断，
# 这也是 1.6.1 第一次升级"GUID 没换成功、只把注册表指向了新目录"的原因。
function SetGuidBlock([string]$text, [string]$marker, [string]$cppBody, [string]$commentSs) {
    $m = [regex]::Match($text, "static const (CLSID|GUID)\s+" + [regex]::Escape($marker) + "\s*=\s*\{")
    if (-not $m.Success) { throw "common.h 里找不到 $marker 的声明" }
    $end = $text.IndexOf('};', $m.Index)
    if ($end -lt 0) { throw "$marker 结构体没有结尾" }
    $end += 2
    $head = $text.Substring(0, $m.Index)
    # 去掉紧邻上方的旧注释行 `// {XXXX-...}`
    $head = [regex]::Replace($head, '(?m)[ \t]*//[ \t]*\{[0-9A-Fa-f-]{36}\}[ \t]*\r?\n[ \t]*$', '')
    $head = $head.TrimEnd("`r", "`n", " ", "`t")
    $tail = $text.Substring($end)
    $decl = 'static const ' + $m.Groups[1].Value + ' ' + $marker + ' = {' + "`r`n    " + $cppBody + "`r`n};"
    return $head + "`r`n// " + $commentSs + "`r`n" + $decl + $tail
}

# ---------- 1. 读取旧 GUID（用于从输入法列表里摘掉旧条目、修回旧键指向）----------
$oldTipStr = $null
$oldClsidSs = $null
$oldVersion = $null
if (Test-Path $StateFile) {
    $st = Get-Content $StateFile -Raw | ConvertFrom-Json
    if ($st.clsid -and $st.profile) { $oldTipStr = "0804:$($st.clsid)$($st.profile)" }
    if ($st.clsid) { $oldClsidSs = [string]$st.clsid }
    if ($st.version) { $oldVersion = [string]$st.version }
}

# ---------- 2. 生成新 GUID 并写回 common.h / brand.h ----------
$newClsid = [guid]::NewGuid()
$newProfile = [guid]::NewGuid()
$clsSs = GuidToSs $newClsid
$profSs = GuidToSs $newProfile

$src = Get-Content $CommonH -Raw -Encoding UTF8
$src = SetGuidBlock $src 'CLSID_WubiIME' (GuidToCpp $newClsid) $clsSs
$src = SetGuidBlock $src 'GUID_WubiProfile' (GuidToCpp $newProfile) $profSs
$src = [regex]::Replace($src, 'WUBI_VERSION\s*=\s*L"[^"]*"', "WUBI_VERSION   = L`"$Version`"")
Set-Content $CommonH -Value $src -Encoding UTF8 -NoNewline

$brand = Get-Content $BrandH -Raw -Encoding UTF8
$brand = [regex]::Replace($brand, 'WUBI_VERSION_STR\s*=\s*L"[^"]*"', "WUBI_VERSION_STR = L`"$Version`"")
# 版本说明第一条的版本号必须跟着发版号走，否则设置程序左上角和版本说明第一张卡片
# 会一直对不上（以前只有 WUBI_VERSION_STR 是自动改的，正文是手写的）。正文内容仍由人维护。
$vtRe = [regex]'(# )\d+\.\d+\.\d+(\|)'
$brand = $vtRe.Replace($brand, ('# ' + $Version + '|'), 1)
Set-Content $BrandH -Value $brand -Encoding UTF8 -NoNewline

# 资源版本（DLL 属性里的 版本 页），有就同步
$rcFile = Get-ChildItem (Join-Path $Root 'src') -Filter '*.rc' -ErrorAction SilentlyContinue | Select-Object -First 1
if ($rcFile) {
    $rc = Get-Content $rcFile.FullName -Raw -Encoding UTF8
    $v4 = ($Version -split '\.') + @('0', '0', '0')
    $v4 = $v4[0..3] -join ','
    $rc = [regex]::Replace($rc, 'FILEVERSION\s+[0-9,\s]+', "FILEVERSION $v4")
    $rc = [regex]::Replace($rc, 'PRODUCTVERSION\s+[0-9,\s]+', "PRODUCTVERSION $v4")
    $rc = [regex]::Replace($rc, '"FileVersion",\s*"[^"]*"', "`"FileVersion`", `"$Version`"")
    $rc = [regex]::Replace($rc, '"ProductVersion",\s*"[^"]*"', "`"ProductVersion`", `"$Version`"")
    Set-Content $rcFile.FullName -Value $rc -Encoding UTF8 -NoNewline
    "已同步资源版本 → $($rcFile.Name) $v4"
}

# 自检：确认 GUID 真的换了
$check = Get-Content $CommonH -Raw -Encoding UTF8
if ($check -notmatch [regex]::Escape(($newClsid.ToString() -replace '-', '').ToLower().Substring(0, 8)) -and
    $check -notmatch [regex]::Escape(('0x' + $newClsid.ToString('N').Substring(0, 8)))) {
    throw "GUID 没写进 common.h，已中止（避免又变成'只换目录不换 CLSID'）"
}
"新 CLSID   : $clsSs"
"新 Profile : $profSs"

# ---------- 3. 编译 ----------
if (-not $SkipBuild) {
    "编译引擎..."
    cmd /c "`"$Root\tools\build_engine.bat`"" | Select-Object -Last 2
    if ($LASTEXITCODE -ne 0) { throw "引擎编译失败" }
    "编译薄壳..."
    cmd /c "`"$Root\tools\build_mingw.bat`"" | Select-Object -Last 2
    if ($LASTEXITCODE -ne 0) { throw "薄壳编译失败" }
    # 设置程序也要重编：版本号写死在编译产物里，不编就会一直显示旧版本
    "编译设置程序..."
    cmd /c "`"$Root\tools\build_manager.bat`"" | Select-Object -Last 2
    if ($LASTEXITCODE -ne 0) { throw "设置程序编译失败" }
}

# ---------- 4. 部署到新版本目录 ----------
New-Item -ItemType Directory -Path $TargetDir -Force | Out-Null
Copy-Item (Join-Path $Root 'build\WubiIME.dll')    (Join-Path $TargetDir 'WubiIME.dll')    -Force
Copy-Item (Join-Path $Root 'build\WubiEngine.exe') (Join-Path $TargetDir 'WubiEngine.exe') -Force
$dataLink = Join-Path $TargetDir 'data'
if (-not (Test-Path $dataLink)) {
    cmd /c mklink /J "`"$dataLink`"" "`"$(Join-Path $AppRoot 'data')`"" | Out-Null
}
$setExe = Join-Path $Root 'dist\王的五笔设置.exe'
if (Test-Path $setExe) {
    Copy-Item $setExe (Join-Path $TargetDir '王的五笔设置.exe') -Force
    # 安装根目录也放一份：从根目录启动的旧副本会一直显示旧版本
    Copy-Item $setExe (Join-Path $AppRoot '王的五笔设置.exe') -Force
}
# 桌面与开始菜单快捷方式必须指向本次版本目录。以前不重建，发完版点快捷方式
# 打开的还是上一版设置程序，左上角版本号自然和版本说明对不上。
$setTarget = Join-Path $TargetDir '王的五笔设置.exe'
$icoDeployed = Join-Path $TargetDir 'logo.ico'
if (Test-Path $setTarget) {
    $wsh = New-Object -ComObject WScript.Shell
    foreach ($dir in @([Environment]::GetFolderPath('Desktop'), [Environment]::GetFolderPath('Programs'))) {
        if (-not $dir -or -not (Test-Path -LiteralPath $dir)) { continue }
        $lnk = Join-Path $dir '王的五笔设置.lnk'
        $sc = $wsh.CreateShortcut($lnk)
        $sc.TargetPath = $setTarget
        $sc.WorkingDirectory = $TargetDir
        if (Test-Path -LiteralPath $icoDeployed) { $sc.IconLocation = "$icoDeployed,0" }
        $sc.Description = '王的五笔 86 输入法设置'
        $sc.Save()
    }
    "已更新快捷方式 -> $setTarget"
}
# 输入法图标必须和 DLL 同目录：注册代码会从 DLL 所在目录找 logo.ico 写进 IconFile
$icoSrc = Join-Path $Root 'assets\logo.ico'
if (Test-Path $icoSrc) {
    Copy-Item $icoSrc (Join-Path $TargetDir 'logo.ico') -Force
    "已部署图标 logo.ico"
}
# 候选窗右键菜单要能拉起词库更新程序
$updExe = Join-Path $Root 'dist\词库更新.exe'
if (Test-Path $updExe) {
    Copy-Item $updExe (Join-Path $TargetDir '词库更新.exe') -Force
    "已部署 词库更新.exe"
}
"已部署到 $TargetDir"

# ---------- 4.5 写入卸载注册项 ----------
# 历史缺口：一直走 upgrade.ps1 覆盖升级、从没跑过安装向导第 6 步，
# 于是系统「设置 → 应用」里根本没有「王的五笔」这一条，卸载入口只能靠手动找目录。
# 这里补上，保证每个版本目录都注册卸载入口，且 UninstallString 指向本目录的安装程序。
$setupInDir = Join-Path $TargetDir '王的五笔安装程序.exe'
$setupSrc = Join-Path $Root 'dist\王的五笔安装程序.exe'
if (Test-Path -LiteralPath $setupSrc) {
    Copy-Item $setupSrc $setupInDir -Force
}
if (Test-Path -LiteralPath $setupInDir) {
    $unKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\WubiIME'
    if (-not (Test-Path $unKey)) { New-Item -Path $unKey -Force | Out-Null }
    $unStr = '"' + $setupInDir + '" --uninstall'
    $kv = @{
        DisplayName          = '王的五笔（五笔86）'
        DisplayVersion       = $Version
        Publisher            = '王的五笔'
        InstallLocation      = $TargetDir
        DisplayIcon          = (Join-Path $TargetDir '王的五笔设置.exe')
        UninstallString      = $unStr
        QuietUninstallString = $unStr
        InstallDate          = (Get-Date).ToString('yyyyMMdd')
    }
    foreach ($k in $kv.Keys) { Set-ItemProperty -Path $unKey -Name $k -Value $kv[$k] -Type String }
    Set-ItemProperty -Path $unKey -Name NoModify -Value 1 -Type DWord
    Set-ItemProperty -Path $unKey -Name NoRepair -Value 1 -Type DWord
    Set-ItemProperty -Path $unKey -Name EstimatedSize -Value 12360 -Type DWord
    "已写入卸载注册项 -> HKCU\...\Uninstall\WubiIME（设置→应用 可见）"
} else {
    "跳过卸载注册项：未找到 王的五笔安装程序.exe"
}

# ---------- 5. 一次提权：注册新 CLSID + 修回旧 CLSID 指向 ----------
# regsvr32 /s 即使 DllRegisterServer 失败也返回 0，所以必须回读注册表校验。
$dllPath = Join-Path $TargetDir 'WubiIME.dll'
$logPath = Join-Path $Root 'build\register.log'
$fixOld = ''
if ($oldClsidSs -and $oldVersion -and $oldClsidSs -ne $clsSs) {
    $oldDll = Join-Path (Join-Path $AppRoot $oldVersion) 'WubiIME.dll'
    if (Test-Path $oldDll) {
        # 上一轮升级可能把旧 CLSID 的 InprocServer32 指到了新目录（不换 GUID 的副作用），这里修回去
        $fixOld = "reg add `"HKLM\SOFTWARE\Classes\CLSID\$oldClsidSs\InprocServer32`" /ve /t REG_SZ /d `"$oldDll`" /f`r`n"
    }
}
$inner = @"
`$out = @()
& `$env:WINDIR\System32\regsvr32.exe /s "$dllPath"
`$out += 'regsvr32 exit=' + `$LASTEXITCODE
$fixOld
`$v = (Get-ItemProperty 'HKLM:\SOFTWARE\Classes\CLSID\$clsSs\InprocServer32' -ErrorAction SilentlyContinue).'(default)'
`$out += 'regdll=' + `$v
`$out | Set-Content -LiteralPath '$logPath' -Encoding UTF8
"@
$innerFile = Join-Path $Root 'build\_reg_inner.ps1'
Set-Content -LiteralPath $innerFile -Value $inner -Encoding UTF8
"注册新 CLSID（会弹一次 UAC，请点『是』）..."
try {
    $p = Start-Process -FilePath 'pwsh.exe' -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$innerFile`"" -Verb RunAs -PassThru -Wait
} catch {
    throw "提权被取消，注册未执行：$($_.Exception.Message)"
}
$regDll = (Get-ItemProperty "HKLM:\SOFTWARE\Classes\CLSID\$clsSs\InprocServer32" -ErrorAction SilentlyContinue).'(default)'
if ($regDll -ne $dllPath) {
    $log = if (Test-Path $logPath) { Get-Content $logPath -Raw } else { '(无日志)' }
    throw "注册失败：注册表未指向 $dllPath`r`n实际：$regDll`r`n日志：`r`n$log"
}
"注册表已指向新路径"

# ---------- 6. 加入输入法列表 + 摘掉旧条目 ----------
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class WangInputTip {
    [DllImport("input.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool InstallLayoutOrTip(string psz, uint dwFlags);
}
'@ -ErrorAction SilentlyContinue

$newTip = "0804:$clsSs$profSs"
if (-not [WangInputTip]::InstallLayoutOrTip($newTip, 0)) {
    $err = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    throw "加入输入法列表失败（错误码 $err）"
}
"已加入输入法列表：$newTip"

if ($oldTipStr -and -not $KeepOldInList) {
    # 注意：input.dll 没有 UninstallLayoutOrTip，卸载只能靠 InstallLayoutOrTip(psz, 1)
    if ([WangInputTip]::InstallLayoutOrTip($oldTipStr, 1)) {
        "已从列表摘除旧条目：$oldTipStr"
    } else {
        "警告：旧条目摘除失败（可忽略）：$oldTipStr"
    }
}

# ---------- 7. 记录状态 ----------
$state = [pscustomobject]@{
    tip        = $newTip
    clsid      = $clsSs
    version    = $Version
    profile    = $profSs
    deployedAt = (Get-Date).ToString('o')
}
$state | ConvertTo-Json | Set-Content $StateFile -Encoding UTF8
"完成：$Version（$clsSs）"
"提示：已打开的程序无需重启，按 Win+Space 选一下新条目即可。"
