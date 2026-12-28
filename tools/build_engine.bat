@echo off
setlocal
REM Toolchain lookup: WUBI_MINGW env var first, then bundled tools\mingw, finally g++ from PATH.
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
echo [1/2] Compiling engine objects...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -I. -c engine_main.cpp core.cpp dict.cpp learner.cpp ranker.cpp discovery.cpp pinyin.cpp settings.cpp model.cpp ipc.cpp
if errorlevel 1 goto :fail
echo [2/2] Linking WubiEngine.exe...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -mwindows -municode -static -o "%ROOT%\build\WubiEngine.exe" engine_main.o core.o dict.o learner.o ranker.o discovery.o pinyin.o settings.o model.o ipc.o -lole32 -luuid -ladvapi32 -luser32 -lshell32
if errorlevel 1 goto :fail
echo [OK] build\WubiEngine.exe
exit /b 0
:fail
echo [FAIL] build failed
exit /b 1
