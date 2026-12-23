# 把古诗词语料转成五笔86 多字词条目：文本<TAB>编码<TAB>权重
#
# 编码规则（五笔86 词组标准）：
#   二字词 = 每字前两码
#   三字词 = 前两字首码 + 第三字前两码
#   四字词 = 每字首码
#   五字及以上 = 前三字首码 + 末字首码        ← 「雄关漫道真如铁」→ 雄d 关u 漫i 铁q = duiq
#
# 语料：chinese-poetry（唐诗三百首 / 千家诗 / 宋词），唐诗与千家诗为繁体，用系统
# Microsoft.VisualBasic StrConv(SimplifiedChinese, 2052) 转简；宋词本身是简体。

param(
    [string]$RepoRoot = 'C:\Magics\workspaces\wubi-ime',
    [int]$SongFiles  = 3,        # 拉几个宋词文件（每个 1000 首）
    [int]$SongPerCi  = 2,        # 每首词只取前 N 句（名句多在开头）
    [int]$MinLen     = 5,
    [int]$MaxLen     = 18
)

Add-Type -AssemblyName Microsoft.VisualBasic
$ErrorActionPreference = 'Stop'

$dictPath = Join-Path $RepoRoot 'data\wubi86.txt'
$outPath  = Join-Path $RepoRoot 'data\poetry.dict'
$tmpDir   = Join-Path $RepoRoot 'build\poetry_src'
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null

# ---------- 1. 建单字全码表 ----------
Write-Host '[1/5] 读单字全码表...'
$single = @{}
foreach ($line in [System.IO.File]::ReadLines($dictPath)) {
    $p = $line -split "`t"
    if ($p.Count -lt 2) { continue }
    if ($p[0].Length -ne 1) { continue }
    $ch = $p[0]; $code = $p[1]
    # 同一个字常有简码与全码，取最长的那条当全码
    if (-not $single.ContainsKey($ch) -or $code.Length -gt $single[$ch].Length) {
        $single[$ch] = $code
    }
}
Write-Host ("      单字 {0} 个" -f $single.Count)

# ---------- 2. 下载语料 ----------
Write-Host '[2/5] 下载语料...'
$base = 'https://cdn.jsdelivr.net/gh/chinese-poetry/chinese-poetry@master/'
$sources = @(
    @{ name='唐诗三百首'; url=$base + '%E8%92%99%E5%AD%A6/tangshisanbaishou.json'; tc=$true;  per=0 },
    @{ name='千家诗';     url=$base + '%E8%92%99%E5%AD%A6/qianjiashi.json';        tc=$true;  per=0 }
)
for ($i = 0; $i -lt $SongFiles; $i++) {
    $sources += @{ name="宋词$i"; url=$base + "%E5%AE%8B%E8%AF%8D/ci.song.$i.json"; tc=$false; per=$SongPerCi }
}

function Collect-Paragraphs($node, $acc) {
    if ($null -eq $node) { return }
    if ($node -is [System.Management.Automation.PSCustomObject]) {
        foreach ($p in $node.PSObject.Properties) {
            if ($p.Name -eq 'paragraphs' -and $p.Value -is [System.Collections.IEnumerable] -and $p.Value -isnot [string]) {
                foreach ($s in $p.Value) { if ($s -is [string]) { $acc.Add($s) } }
            } else {
                Collect-Paragraphs $p.Value $acc
            }
        }
    } elseif ($node -is [System.Collections.IEnumerable] -and $node -isnot [string]) {
        foreach ($e in $node) { Collect-Paragraphs $e $acc }
    }
}

$raw = New-Object System.Collections.Generic.List[string]
foreach ($src in $sources) {
    $file = Join-Path $tmpDir ($src.name + '.json')
    if (-not (Test-Path $file)) {
        try { Invoke-WebRequest -Uri $src.url -OutFile $file -TimeoutSec 40 -UseBasicParsing }
        catch { Write-Host ("      跳过 {0}：{1}" -f $src.name, $_.Exception.Message); continue }
    }
    $json = Get-Content $file -Raw -Encoding UTF8 | ConvertFrom-Json
    $acc  = New-Object System.Collections.Generic.List[string]
    Collect-Paragraphs $json $acc
    $got = 0
    if ($src.per -gt 0) {
        # 词：逐首取前 N 句
        foreach ($ci in @($json)) {
            $ps = $ci.paragraphs
            if ($null -eq $ps) { continue }
            $take = [Math]::Min($src.per, @($ps).Count)
            for ($k = 0; $k -lt $take; $k++) {
                $raw.Add([string]@($ps)[$k]); $got++
            }
        }
    } else {
        foreach ($s in $acc) { $raw.Add($s); $got++ }
    }
    Write-Host ("      {0}: {1} 段" -f $src.name, $got)
}

# ---------- 3. 拆分 + 转简 + 去重 ----------
Write-Host '[3/5] 拆句、繁转简、去重...'
$seen = New-Object 'System.Collections.Generic.HashSet[string]'
$sents = New-Object System.Collections.Generic.List[string]
# 这些是繁体字，但它们的规范简体落在扩展 B 区（貙→䝙、摐→𪭢、騧→䯄、諕→𬤀、澒→𭱊、
# 撝→㧑、鶄→䴖、壈→𡒄、嚬→𫫾、軿→𫐌、殢→𣨼、鵁→䴔），五笔字根表里没有码、
# 用户也打不出来 —— 与其在候选里留一堆怪字，不如连同那句冷僻诗一起剔除（各 1~2 条）。
$skipChars = '貙摐騧諕澒撝鶄壈嚬軿殢鵁'
$skipN = 0
# 常见异体字 → 通用字（只收诗句里安全、不会误伤的）
$variant = @{
    '牀'='床'; '裡'='里'; '裏'='里'; '衹'='只'; '麽'='么'; '喫'='吃'; '儘'='尽'
    '牠'='它'; '纔'='才'; '餘'='余'; '髮'='发'; '鬥'='斗'; '麪'='面'; '麫'='面'
    '鷄'='鸡'; '羣'='群'; '峯'='峰'; '慾'='欲'; '敍'='叙'; '敎'='教'; '卽'='即'
    '旣'='既'; '覩'='睹'; '麤'='粗'; '衆'='众'; '煖'='暖'; '窻'='窗'; '牕'='窗'
    # StrConv 只认标准繁体，下面这批异体它一律不处理（已逐字实测）
    '爲'='为'; '於'='于'; '綫'='线'; '槪'='概'; '竝'='并'; '幷'='并'; '蔴'='麻'
    '啓'='启'; '鬭'='斗'; '鬪'='斗'; '餧'='喂'; '牋'='笺'; '箒'='帚'
    '甯'='宁'; '墻'='墙'; '牎'='窗'; '疎'='疏'; '衒'='炫'; '舩'='船'
    '蚘'='蛔'; '裠'='裙'; '踈'='疏'; '逈'='迥'; '醻'='酬'; '釦'='扣'; '閟'='闭'
    '陞'='升'; '隣'='邻'; '雋'='隽'; '靑'='青'; '韲'='齑'; '顚'='颠'; '飜'='翻'
    '駡'='骂'; '驘'='骡'; '髣'='仿'; '麕'='麇'; '鼈'='鳖'; '齩'='咬'; '龢'='和'
    # 第三批：Unihan kSimplifiedVariant 里确认为「繁体/异体 → 常用简体」的安全项。
    # 注意 Unihan 不能照单全收：覆→复、藉→借、瑙→𰡻、譁→𲂊 都会把原意改坏或换成扩展区怪字，
    # 徵→征 会误伤「宫商角徵羽」，一律不用。
    '璫'='珰'; '痾'='疴'; '鶺'='鹡'; '鴒'='鸰'; '虯'='虬'; '蝟'='猬'; '竈'='灶'
    '澦'='滪'; '鵷'='鹓'; '曨'='昽'; '飀'='飗'; '籙'='箓'; '嶢'='峣'; '颻'='飖'; '颭'='飐'
    '譁'='哗'; '蹟'='迹'
}
$splitter = [regex]'[，。！？；、：,.!?;:\s“”‘’（）()《》]+'
foreach ($block in $raw) {
    foreach ($s in $splitter.Split($block)) {
        if ([string]::IsNullOrWhiteSpace($s)) { continue }
        $t = $s.Trim()
        # 繁转简（宋词本身是简体，转了也无害）
        try { $t = [Microsoft.VisualBasic.Strings]::StrConv($t, [Microsoft.VisualBasic.VbStrConv]::SimplifiedChinese, 2052) } catch { }
        if ($t.Length -lt $MinLen -or $t.Length -gt $MaxLen) { continue }
        if ($t -notmatch '^[\u4e00-\u9fa5]+$') { continue }
        # 异体字归一：StrConv 只做繁简，不管异体（源里「牀前明月光」会漏成 nuji）
        foreach ($k in $variant.Keys) { if ($t.Contains($k)) { $t = $t.Replace($k, $variant[$k]) } }
        if ($t.IndexOfAny($skipChars.ToCharArray()) -ge 0) { $skipN++; continue }
        if ($seen.Add($t)) { $sents.Add($t) }
    }
}
Write-Host ("      候选句 {0} 条" -f $sents.Count)

# ---------- 4. 生成编码 ----------
Write-Host '[4/5] 按多字词规则生成编码...'
function Get-Weight([int]$len) {
    if ($len -le 6) { return 30 }
    if ($len -le 8) { return 42 }
    return 36
}
$lines = New-Object System.Collections.Generic.List[string]
$skip  = 0
foreach ($s in $sents) {
    $ch = $s.ToCharArray()
    $need = @([string]$ch[0], [string]$ch[1], [string]$ch[2], [string]$ch[$ch.Length - 1])
    $ok = $true
    foreach ($c in $need) {
        if (-not $single.ContainsKey($c)) { $ok = $false; break }
    }
    if (-not $ok) { $skip++; continue }
    $code = '' + $single[$need[0]][0] + $single[$need[1]][0] + $single[$need[2]][0] + $single[$need[3]][0]
    $lines.Add(($s + "`t" + $code + "`t" + (Get-Weight $s.Length)))
}
Write-Host ("      生成 {0} 条，因生僻字缺码跳过 {1} 条" -f $lines.Count, $skip)

# ---------- 5. 输出 ----------
[System.IO.File]::WriteAllLines($outPath, $lines, (New-Object System.Text.UTF8Encoding($false)))
Write-Host ("[5/5] 已写出 {0}（{1} 条，{2:N0} 字节）" -f $outPath, $lines.Count, (Get-Item $outPath).Length)
Write-Host ''
Write-Host '样例：'
$lines | Get-Random -Count ([Math]::Min(10, $lines.Count)) | ForEach-Object { '  ' + $_ }
