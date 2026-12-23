@echo off
chcp 65001 >nul
setlocal

REM ===== 配置 =====
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
)
if not exist "%VCVARS%" (
    echo [ERROR] 找不到 vcvars64.bat，请先安装 VS BuildTools + C++ 桌面开发工作负载 + Windows SDK
    exit /b 1
)

set "ROOT=%~dp0.."
set "OUT=%ROOT%\build"
set "SRC=%ROOT%\src"
if not exist "%OUT%" mkdir "%OUT%"

cd /d "%SRC%"
call "%VCVARS%" >nul

echo [1/2] 编译预编译头...
cl /c /nologo /W3 /EHsc /MD /DUNICODE /D_UNICODE /DWIN32 /D_WINDOWS /Ycpch.h /Fp"%OUT%\wubi.pch" pch.cpp /Fo"%OUT%\pch.obj"
if errorlevel 1 goto :fail

echo [2/2] 编译并链接 DLL...
cl /nologo /W3 /EHsc /MD /DUNICODE /D_UNICODE /DWIN32 /D_WINDOWS /Yupch.h /Fp"%OUT%\wubi.pch" /LD ^
   wubi_tsf.cpp register.cpp dllmain.cpp dict.cpp learner.cpp candidate.cpp ^
   /Fe:"%OUT%\WubiIME.dll" /Fo:"%OUT%\\" /link /DEF:exports.def ole32.lib uuid.lib user32.lib gdi32.lib comctl32.lib shell32.lib

if errorlevel 1 goto :fail

echo.
echo [OK] 构建成功: %OUT%\WubiIME.dll
exit /b 0

:fail
echo [FAIL] 编译失败
exit /b 1
