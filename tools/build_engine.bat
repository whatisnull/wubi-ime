@echo off
setlocal
set "ROOT=%~dp0.."
set "MINGW=%ROOT%\tools\mingw\mingw64\bin"
if not exist "%MINGW%\g++.exe" (
    echo [ERROR] MinGW not found
    exit /b 1
)
set "PATH=%MINGW%;%PATH%"
if not exist "%ROOT%\build" mkdir "%ROOT%\build"
cd /d "%ROOT%\src"
echo [1/2] Compiling engine objects...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -I. -c engine_main.cpp core.cpp dict.cpp learner.cpp ranker.cpp discovery.cpp settings.cpp model.cpp ipc.cpp
if errorlevel 1 goto :fail
echo [2/2] Linking WubiEngine.exe...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -mwindows -municode -static -o "%ROOT%\build\WubiEngine.exe" engine_main.o core.o dict.o learner.o ranker.o discovery.o settings.o model.o ipc.o -lole32 -luuid -ladvapi32 -luser32 -lshell32
if errorlevel 1 goto :fail
echo [OK] build\WubiEngine.exe
exit /b 0
:fail
echo [FAIL] build failed
exit /b 1
