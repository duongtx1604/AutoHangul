@echo off
setlocal EnableDelayedExpansion

set "ROOT=%~dp0.."
set "BUILD_DIR=%ROOT%\build"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

where cl >nul 2>&1
if errorlevel 1 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        set "VS_PATH=%%i"
    )
    call "!VS_PATH!\VC\Auxiliary\Build\vcvars64.bat" >nul
)

cl /nologo /O2 /DUNICODE /D_UNICODE /Fo"%BUILD_DIR%\e2e_win32_tsf.obj" "%ROOT%\tests\e2e_win32_tsf.c" /Fe:"%BUILD_DIR%\e2e_win32_tsf.exe" /link user32.lib imm32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /DUNICODE /D_UNICODE /Fo"%BUILD_DIR%\e2e_chromium.obj" "%ROOT%\tests\e2e_chromium.c" /Fe:"%BUILD_DIR%\e2e_chromium.exe" /link user32.lib imm32.lib
if errorlevel 1 exit /b 1
del /q "%BUILD_DIR%\e2e_win32_tsf.obj" "%BUILD_DIR%\e2e_chromium.obj" 2>nul

echo Running Win32 EDIT + RichEdit50W (TSF) E2E suite...
"%BUILD_DIR%\e2e_win32_tsf.exe"
exit /b %errorlevel%
