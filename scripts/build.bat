@echo off
setlocal EnableDelayedExpansion

set "ROOT=%~dp0.."
set "BUILD_DIR=%ROOT%\build"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

where cl >nul 2>&1
if errorlevel 1 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if not exist "!VSWHERE!" (
        echo [ERROR] Visual Studio Build Tools / MSVC not found.
        exit /b 1
    )
    for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        set "VS_PATH=%%i"
    )
    if not defined VS_PATH (
        echo [ERROR] MSVC x64 C/C++ workload not installed.
        exit /b 1
    )
    call "!VS_PATH!\VC\Auxiliary\Build\vcvars64.bat" >nul
    if errorlevel 1 (
        echo [ERROR] Failed to initialize MSVC environment.
        exit /b 1
    )
)

echo [1/2] Compiling Windows resources (icons, manifest, version info)...
rc /nologo /fo "%BUILD_DIR%\app.res" "%ROOT%\src\app.rc"
if errorlevel 1 exit /b 1

echo [2/2] Compiling AutoHangul.exe (x64 /O2 /GL /LTCG)...
cl /nologo /utf-8 /W4 /WX /O2 /GL /MT /DUNICODE /D_UNICODE ^
    /I"%ROOT%\src" ^
    /Fo"%BUILD_DIR%\\" ^
    "%ROOT%\src\core.c" "%ROOT%\src\main.c" "%BUILD_DIR%\app.res" ^
    /Fe:"%BUILD_DIR%\AutoHangul.exe" ^
    /link /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF ^
    user32.lib ole32.lib uuid.lib imm32.lib shell32.lib advapi32.lib winmm.lib wtsapi32.lib
if errorlevel 1 exit /b 1

del /q "%BUILD_DIR%\core.obj" "%BUILD_DIR%\main.obj" "%BUILD_DIR%\app.res" 2>nul
echo [OK] Built: %BUILD_DIR%\AutoHangul.exe
