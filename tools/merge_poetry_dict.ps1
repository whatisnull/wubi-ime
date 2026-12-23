# 把 poetry.dict + poetry_extra.txt 合并后追加进 wubi86.txt
#
# 幂等：如果 wubi86.txt 里已经出现诗句条目（以「床前明月光」为探针），就整体重来一遍
# （先还原到 wubi86.pre-poetry.txt 再追加），不会越跑越多。

param(
    [string]$RepoRoot = 'C:\Magics\workspaces\wubi-ime',
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$dataDir  = Join-Path $RepoRoot 'data'
$dictPath = Join-Path $dataDir 'wubi86.txt'
$backup   = Join-Path $dataDir 'wubi86.pre-poetry.txt'
$poetry   = Join-Path $dataDir 'poetry.dict'
$extra    = Join-Path $dataDir 'poetry_extra.txt'
$allPath  = Join-Path $dataDir 'poetry_all.dict'
$probe    = "床前明月光`t"

# ---------- 1. 单字全码表 ----------
Write-Host '[1/4] 读单字全码表...'
$single = @{}
foreach ($line in [System.IO.File]::ReadLines($dictPath)) {
    $p = $line -split "`t"
    if ($p.Count -lt 2 -or $p[0].Length -ne 1) { continue }
    if (-not $single.ContainsKey($p[0]) -or $p[1].Length -gt $single[$p[0]].Length) { $single[$p[0]] = $p[1] }
}

function Get-Code([string]$s) {
    if ($s.Length -lt 5) { return $null }
    $ch = $s.ToCharArray()
    $need = @([string]$ch[0], [string]$ch[1], [string]$ch[2], [string]$ch[$ch.Length - 1])
    foreach ($c in $need) { if (-not $single.ContainsKey($c)) { return $null } }
    return '' + $single[$need[0]][0] + $single[$need[1]][0] + $single[$need[2]][0] + $single[$need[3]][0]
}
function Get-Weight([int]$len) { if ($len -le 6) { 30 } elseif ($len -le 8) { 42 } else { 36 } }

# 诗句权重策略（2026-12-23 定）：
# 原先把诗句权重写成 30~42，实测有 41 个码位把「中午」「管理员」「武士」「水滴」
# 这类权重 30~40 的常用词顶到第二位（khtf→路上行人欲断魂、tgkm→行到中庭数花朵），
# 日常打字会被打扰。改为：诗句基准 7.0（低于主流常用词 8/10，高于生僻组合 4），
# 只在独占码位时排第一；用户明确点名问过的这几句单独抬到 55 保证第一。
$poemBaseW = '7.0'
$poemKeyW  = '55'
$keyLines = @(
    '雄关漫道真如铁', '而今迈步从头越', '人生自古谁无死',
    '床前明月光', '山重水复疑无路', '海内存知己',
    '春眠不觉晓', '床前明月光，疑是地上霜'
)
function Poem-Weight([string]$s) { if ($keyLines -contains $s) { $poemKeyW } else { $poemBaseW } }

# ---------- 2. 汇总条目（按文本去重）----------
Write-Host '[2/4] 汇总条目...'
$merged = [ordered]@{}
foreach ($line in [System.IO.File]::ReadLines($poetry)) {
    $p = $line -split "`t"
    if ($p.Count -ge 2 -and -not $merged.Contains($p[0])) {
        $merged[$p[0]] = ($p[0] + "`t" + $p[1] + "`t" + (Poem-Weight $p[0]))
    }
}
$added = 0; $miss = 0
foreach ($raw in [System.IO.File]::ReadLines($extra)) {
    $s = $raw.Trim()
    if ($s.Length -eq 0) { continue }
    if ($merged.Contains($s)) { continue }
    $code = Get-Code $s
    if (-not $code) { Write-Host "      跳过（缺字码）: $s"; $miss++; continue }
    $merged[$s] = ($s + "`t" + $code + "`t" + (Poem-Weight $s))
    $added++
}
Write-Host ("      诗句条目 {0} 条（其中补充名句 {1} 条）" -f $merged.Count, $added)
[System.IO.File]::WriteAllLines($allPath, @($merged.Values), (New-Object System.Text.UTF8Encoding($false)))

# ---------- 3. 幂等处理：先还原 ----------
Write-Host '[3/4] 准备词库（幂等）...'
if (-not (Test-Path $backup)) {
    Copy-Item $dictPath $backup -Force
    Write-Host "      已备份 -> $backup"
}
$alreadyHas = ([System.IO.File]::ReadAllText($dictPath)).Contains($probe)
if ($alreadyHas) {
    Copy-Item $backup $dictPath -Force
    Write-Host '      检测到已追加过，已从备份还原后再追加'
}

# ---------- 4. 追加 + 同步 ----------
$before = ([System.IO.File]::ReadAllLines($dictPath)).Count
if ($DryRun) {
    Write-Host ("[4/4] DryRun：词库 {0} 行 + 诗句 {1} 行 → {2} 行（未写入）" -f $before, $merged.Count, ($before + $merged.Count))
    return
}
$utf8 = New-Object System.Text.UTF8Encoding($false)
# 词库末尾若没换行，先补一个
$tail = [System.IO.File]::ReadAllBytes($dictPath)
$endsNL = ($tail.Length -gt 0 -and $tail[$tail.Length - 1] -eq 10)
$sw = New-Object System.IO.StreamWriter($dictPath, $true, $utf8)
if (-not $endsNL) { $sw.Write("`n") }
foreach ($v in $merged.Values) { $sw.Write($v + "`n") }
$sw.Close()
$after = ([System.IO.File]::ReadAllLines($dictPath)).Count
Write-Host ("      词库 {0} 行 → {1} 行（+{2}）" -f $before, $after, ($after - $before))

$userDict = Join-Path $env:LOCALAPPDATA 'WubiIME\data\wubi86.txt'
if (Test-Path $userDict) {
    Copy-Item $dictPath $userDict -Force
    Write-Host "      已同步到 $userDict"
}
Write-Host ('      文件大小 {0:N0} 字节' -f (Get-Item $dictPath).Length)
