@echo off
setlocal
set "ROOT=%~dp0.."
set "MINGW=%ROOT%\tools\mingw\mingw64\bin"
if not exist "%MINGW%\g++.exe" (
    echo [ERROR] MinGW not found: %MINGW%\g++.exe
    exit /b 1
)
set "PATH=%MINGW%;%PATH%"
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
