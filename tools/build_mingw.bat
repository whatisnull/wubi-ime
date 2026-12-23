@echo off
setlocal
REM Toolchain lookup: WUBI_MINGW env var first, then bundled tools\mingw,
REM finally g++ from PATH (this is the path CI uses with MSYS2 MinGW).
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
if not exist "%ROOT%\build" mkdir "%ROOT%\build"
cd /d "%ROOT%\src"
echo [1/2] Compiling objects...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -I. -c guids.cpp dict.cpp learner.cpp ranker.cpp discovery.cpp settings.cpp displayattr.cpp candidate.cpp model.cpp ipc.cpp wubi_tsf.cpp register.cpp functionprovider.cpp dllmain.cpp
if errorlevel 1 goto :fail
echo [2/2] Linking WubiIME.dll...
g++ -shared -static -o "%ROOT%\build\WubiIME.dll" guids.o dict.o learner.o ranker.o discovery.o settings.o displayattr.o candidate.o model.o ipc.o wubi_tsf.o register.o functionprovider.o dllmain.o exports.def -lole32 -luuid -luser32 -lgdi32 -lgdiplus -lcomctl32 -lshell32 -ladvapi32 -loleaut32
if errorlevel 1 goto :fail
echo [OK] build\WubiIME.dll
exit /b 0
:fail
echo [FAIL] build failed
exit /b 1
