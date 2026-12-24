# Build 32-bit WubiIME_x86.dll with the bundled i686 MinGW-w64 toolchain.
# Produces build\WubiIME_x86.dll next to the 64-bit build\WubiIME.dll.
# Objects go to build\x86 so they never mix with the 64-bit ones.
$ErrorActionPreference = "Stop"

$toolsDir = $PSScriptRoot
$root     = Split-Path -Parent $toolsDir
# Toolchain lookup: WUBI_MINGW_X86 wins (CI points it at MSYS2's mingw32\bin),
# otherwise use the bundled portable toolchain at tools\mingw\mingw32.
$mingwBin = $env:WUBI_MINGW_X86
if (-not $mingwBin) { $mingwBin = Join-Path $toolsDir "mingw\mingw32\bin" }
$gxx      = Join-Path $mingwBin "i686-w64-mingw32-g++.exe"

if (-not (Test-Path $gxx)) {
    Write-Host "[ERROR] 32-bit toolchain not found: $gxx" -ForegroundColor Red
    Write-Host "        Unpack winlibs i686 so that mingw32\\bin\\i686-w64-mingw32-g++.exe exists."
    exit 1
}

# MSYS2 的 g++ 依赖同目录下的若干 DLL（libisl / libwinpthread / zlib 等），
# 只给绝对路径而不把该目录放进 PATH 时，进程会因找不到 DLL 直接启动失败，
# 表现为"没有任何编译输出、只有非零退出码"。先把它加进 PATH 再试跑一次。
$env:PATH = "$mingwBin;$env:PATH"
try {
    $verOut = & $gxx --version 2>&1
    if ($LASTEXITCODE -ne 0) { throw "g++ exited with $LASTEXITCODE" }
    Write-Host "compiler: $(($verOut | Select-Object -First 1))"
} catch {
    Write-Host "[ERROR] cannot run ${gxx}: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}

$srcDir = Join-Path $root "src"
$objDir = Join-Path $root "build\x86"
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

$units = @(
    "guids","dict","learner","ranker","discovery","settings","displayattr",
    "candidate","model","ipc","wubi_tsf","register","functionprovider","dllmain"
)

$flags = @("-std=c++17","-O2","-DUNICODE","-D_UNICODE","-DWIN32","-D_WINDOWS","-I$srcDir","-c")

Write-Host "[1/2] Compiling 32-bit objects ($($units.Count) units, parallel)..." -ForegroundColor Cyan
$sw = [System.Diagnostics.Stopwatch]::StartNew()

$results = $units | ForEach-Object -Parallel {
    $g   = $using:gxx
    $sd  = $using:srcDir
    $od  = $using:objDir
    $fl  = $using:flags
    $u   = $_
    $obj = Join-Path $od "$u.o"
    $argv = $fl + @((Join-Path $sd "$u.cpp"), "-o", $obj)
    try {
        $log = & $g @argv 2>&1
        [pscustomobject]@{
            Unit = $u
            Exit = $LASTEXITCODE
            Log  = ($log | Out-String)
        }
    } catch {
        [pscustomobject]@{
            Unit = $u
            Exit = 99
            Log  = "EXCEPTION: $($_.Exception.Message)"
        }
    }
} -ThrottleLimit 10

$bad = $results | Where-Object { $_.Exit -ne 0 }
if ($bad) {
    Write-Host "[FAIL] Compilation failed:" -ForegroundColor Red
    foreach ($b in $bad) {
        Write-Host "---- $($b.Unit) ----" -ForegroundColor Yellow
        Write-Host $b.Log
    }
    exit 1
}
Write-Host ("      done in {0:N1}s" -f $sw.Elapsed.TotalSeconds) -ForegroundColor Green

Write-Host "[2/2] Linking WubiIME_x86.dll..." -ForegroundColor Cyan
$dll  = Join-Path $root "build\WubiIME_x86.dll"
$objs = $units | ForEach-Object { Join-Path $objDir "$_.o" }
$linkArgs = @("-shared","-static","-o",$dll) + $objs + @(
    (Join-Path $srcDir "exports.def"),
    "-lole32","-luuid","-luser32","-lgdi32","-lgdiplus",
    "-lcomctl32","-lshell32","-ladvapi32","-loleaut32"
)
$linkLog = & $gxx @linkArgs 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "[FAIL] Link failed:" -ForegroundColor Red
    Write-Host ($linkLog | Out-String)
    exit 1
}
Write-Host ("      total {0:N1}s" -f $sw.Elapsed.TotalSeconds) -ForegroundColor Green

$f = Get-Item $dll
Write-Host ""
Write-Host ("[OK] {0}  ({1:N0} bytes)" -f $f.FullName, $f.Length) -ForegroundColor Green
