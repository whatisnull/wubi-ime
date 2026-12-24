@echo off
setlocal enabledelayedexpansion
REM Usage: tools\build_manager.bat [version]
REM   version omitted -> use nearest git tag (v1.7.36 -> 1.7.36).
REM   Version files are restored after build, so the worktree stays clean.
set "ROOT=%~dp0.."
set "MINGW=%WUBI_MINGW%"
if not defined MINGW set "MINGW=%ROOT%\tools\mingw\mingw64\bin"
if exist "%MINGW%\g++.exe" (
    set "PATH=%MINGW%;%PATH%"
) else (
    where g++ >nul 2>nul
    if errorlevel 1 (
        echo [ERROR] MinGW not found. Set WUBI_MINGW to the folder containing g++.exe,
        echo         or put g++ on PATH, or drop a portable toolchain at tools\mingw\mingw64.
        exit /b 1
    )
)

REM ---- version: argument first, then nearest tag ----
set "INJVER=%~1"
if not defined INJVER (
    for /f "delims=" %%t in ('git -C "%ROOT%" describe --tags --abbrev=0 2^>nul') do set "INJVER=%%t"
    if defined INJVER set "INJVER=!INJVER:~1!"
)
set "INJECTED="
if defined INJVER (
    echo [0/3] Injecting version !INJVER! ...
    REM Back up the four version files first; restore from the copies afterwards,
    REM so uncommitted edits in them are NOT thrown away by git checkout.
    set "VBAK=%ROOT%\build\.verinject"
    if exist "!VBAK!" rd /s /q "!VBAK!"
    mkdir "!VBAK!" >nul 2>nul
    copy /y "%ROOT%\src\brand.h" "!VBAK!\brand.h" >nul
    copy /y "%ROOT%\src\common.h" "!VBAK!\common.h" >nul
    copy /y "%ROOT%\manager\manager.rc" "!VBAK!\manager.rc" >nul
    copy /y "%ROOT%\installer\setup.rc" "!VBAK!\setup.rc" >nul
    pwsh -NoProfile -File "%ROOT%\tools\ci_inject_version.ps1" -Version "!INJVER!" >nul 2>nul
    if errorlevel 1 (
        echo [WARN] version inject failed, building with source constants
    ) else (
        set "INJECTED=1"
    )
) else (
    echo [0/3] No version given, building with source constants
)

if not exist "%ROOT%\dist" mkdir "%ROOT%\dist"
cd /d "%ROOT%\manager"
echo [1/3] windres...
windres manager.rc -O coff -o manager_res.o
if errorlevel 1 goto :fail
echo [2/3] Compiling settings.cpp...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -I "%ROOT%\src" -c "%ROOT%\src\settings.cpp" -o settings.o
if errorlevel 1 goto :fail
echo [3/3] Building WubiCenter.exe...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -mwindows -municode -static -I "%ROOT%\src" manager.cpp settings.o manager_res.o -o "%ROOT%\dist\WubiCenter.exe" -lgdiplus -lcomctl32 -lshell32 -lole32 -luuid -lwinhttp -luser32 -lgdi32 -ladvapi32 -loleaut32 -lcomdlg32
if errorlevel 1 goto :fail
where python >nul 2>nul
if not errorlevel 1 python -c "import shutil, os; d=r'%ROOT%\dist'; shutil.copyfile(os.path.join(d,'WubiCenter.exe'), os.path.join(d, '\u738b\u7684\u4e94\u7b14\u8bbe\u7f6e.exe')); [os.remove(os.path.join(d,f)) for f in os.listdir(d) if f.startswith('\u58a8\u7801') and f.endswith('.exe')]"
if defined INJECTED call :restore
echo [OK] dist\WubiCenter.exe  (version=!INJVER!)
exit /b 0
:fail
if defined INJECTED call :restore
echo [FAIL] build failed
exit /b 1
:restore
copy /y "!VBAK!\brand.h" "%ROOT%\src\brand.h" >nul 2>nul
copy /y "!VBAK!\common.h" "%ROOT%\src\common.h" >nul 2>nul
copy /y "!VBAK!\manager.rc" "%ROOT%\manager\manager.rc" >nul 2>nul
copy /y "!VBAK!\setup.rc" "%ROOT%\installer\setup.rc" >nul 2>nul
if exist "!VBAK!" rd /s /q "!VBAK!"
echo [--] version files restored
exit /b 0
