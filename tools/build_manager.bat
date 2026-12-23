@echo off
setlocal
set "ROOT=%~dp0.."
set "MINGW=%ROOT%\tools\mingw\mingw64\bin"
if not exist "%MINGW%\g++.exe" (
    echo [ERROR] MinGW not found: %MINGW%\g++.exe
    exit /b 1
)
if not exist "%ROOT%\dist" mkdir "%ROOT%\dist"
cd /d "%ROOT%\manager"
echo [1/3] windres...
"%MINGW%\windres.exe" manager.rc -O coff -o manager_res.o
if errorlevel 1 goto :fail
echo [2/3] Compiling settings.cpp...
"%MINGW%\g++.exe" -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -I "%ROOT%\src" -c "%ROOT%\src\settings.cpp" -o settings.o
if errorlevel 1 goto :fail
echo [3/3] Building WubiCenter.exe...
"%MINGW%\g++.exe" -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -mwindows -municode -static -I "%ROOT%\src" manager.cpp settings.o manager_res.o -o "%ROOT%\dist\WubiCenter.exe" -lgdiplus -lcomctl32 -lshell32 -lole32 -luuid -lwinhttp -luser32 -lgdi32 -ladvapi32 -loleaut32 -lcomdlg32
if errorlevel 1 goto :fail
where python >nul 2>nul
if not errorlevel 1 python -c "import shutil, os; d=r'%ROOT%\dist'; shutil.copyfile(os.path.join(d,'WubiCenter.exe'), os.path.join(d, '\u738b\u7684\u4e94\u7b14\u8bbe\u7f6e.exe')); [os.remove(os.path.join(d,f)) for f in os.listdir(d) if f.startswith('\u58a8\u7801') and f.endswith('.exe')]"
echo [OK] dist\WubiCenter.exe
exit /b 0
:fail
echo [FAIL] build failed
exit /b 1
