@echo off
setlocal
set "ROOT=%~dp0.."
set "MINGW=%ROOT%\tools\mingw\mingw64\bin"
if not exist "%ROOT%\build\WubiIME.dll" (
    echo [ERROR] build\WubiIME.dll not found. Run tools\build_mingw.bat first.
    exit /b 1
)
if not exist "%ROOT%\dist\WubiCenter.exe" (
    echo [ERROR] dist\WubiCenter.exe not found. Run tools\build_manager.bat first.
    exit /b 1
)
if not exist "%ROOT%\dist" mkdir "%ROOT%\dist"
if not exist "%ROOT%\installer\payload" mkdir "%ROOT%\installer\payload"
copy /Y "%ROOT%\build\WubiIME.dll" "%ROOT%\installer\payload\WubiIME.dll" >nul
copy /Y "%ROOT%\data\wubi86.txt" "%ROOT%\installer\payload\wubi86.txt" >nul
copy /Y "%ROOT%\dist\WubiCenter.exe" "%ROOT%\installer\payload\WubiCenter.exe" >nul
if not exist "%ROOT%\build\WubiEngine.exe" (
    echo [ERROR] build\WubiEngine.exe not found. Run tools\build_engine.bat first.
    exit /b 1
)
copy /Y "%ROOT%\build\WubiEngine.exe" "%ROOT%\installer\payload\WubiEngine.exe" >nul
copy /Y "%ROOT%\assets\logo.ico" "%ROOT%\installer\payload\logo.ico" >nul
cd /d "%ROOT%\installer"
echo [1/2] windres...
"%MINGW%\windres.exe" setup.rc -O coff -o setup_res.o
if errorlevel 1 goto :fail
echo [2/2] Compiling settings.cpp and Linking WubiSetup.exe...
"%MINGW%\g++.exe" -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -I "%ROOT%\src" -c "%ROOT%\src\settings.cpp" -o settings.o
if errorlevel 1 goto :fail
"%MINGW%\g++.exe" -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32 -D_WINDOWS -mwindows -municode -static -I "%ROOT%\src" setup.cpp settings.o setup_res.o -o "%ROOT%\dist\WubiSetup.exe" -lgdiplus -lcomctl32 -lshell32 -lole32 -luuid -luser32 -lgdi32 -ladvapi32 -loleaut32
if errorlevel 1 goto :fail
where python >nul 2>nul
if not errorlevel 1 python -c "import shutil, os; d=r'%ROOT%\dist'; shutil.copyfile(os.path.join(d,'WubiSetup.exe'), os.path.join(d, '\u738b\u7684\u4e94\u7b14\u5b89\u88c5\u7a0b\u5e8f.exe')); [os.remove(os.path.join(d,f)) for f in os.listdir(d) if f.startswith('\u58a8\u7801') and f.endswith('.exe')]"
echo [OK] dist\WubiSetup.exe
exit /b 0
:fail
echo [FAIL] build failed
exit /b 1
