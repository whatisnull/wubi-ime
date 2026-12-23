@echo off
setlocal
set "ROOT=%~dp0.."
set "MINGW=%ROOT%\tools\mingw\mingw64\bin"
if not exist "%MINGW%\g++.exe" (
    echo [ERROR] MinGW not found: %MINGW%\g++.exe
    exit /b 1
)
if not exist "%ROOT%\dist" mkdir "%ROOT%\dist"
echo Compiling DictDeploy.exe...
"%MINGW%\g++.exe" -std=c++17 -O2 -DUNICODE -D_UNICODE -municode -mwindows -static-libstdc++ -static-libgcc "%ROOT%\tools\dictdeploy.cpp" -o "%ROOT%\dist\DictDeploy.exe" -lole32 -lshell32 -lcomdlg32 -luser32
if errorlevel 1 goto :fail
where python >nul 2>nul
if not errorlevel 1 python -c "import os; os.replace(r'%ROOT%\dist\DictDeploy.exe', os.path.join(r'%ROOT%\dist', '\u8bcd\u5e93\u66f4\u65b0.exe'))"
echo [OK] dist\DictDeploy.exe
exit /b 0
:fail
echo [FAIL] build failed
exit /b 1
