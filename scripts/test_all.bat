@echo off
setlocal EnableDelayedExpansion

set "ROOT=%~dp0.."
set "BUILD_DIR=%ROOT%\build"
set "FAILED=0"

call "%~dp0build.bat"
if errorlevel 1 exit /b 1

where cl >nul 2>&1
if errorlevel 1 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        set "VS_PATH=%%i"
    )
    call "!VS_PATH!\VC\Auxiliary\Build\vcvars64.bat" >nul
)

echo.
echo [Build] Compiling 6-layer test binaries...
cl /nologo /utf-8 /W4 /WX /O2 /DUNICODE /D_UNICODE /I"%ROOT%\src" /I"%ROOT%\tests" /Fo"%BUILD_DIR%\\" "%ROOT%\src\core.c" "%ROOT%\tests\test_unit.c"           /Fe:"%BUILD_DIR%\test_unit.exe"           /link user32.lib || exit /b 1
cl /nologo /utf-8 /W4 /WX /O2 /DUNICODE /D_UNICODE /I"%ROOT%\src" /I"%ROOT%\tests" /Fo"%BUILD_DIR%\\" "%ROOT%\src\core.c" "%ROOT%\tests\test_contract_error.c" /Fe:"%BUILD_DIR%\test_contract_error.exe" /link user32.lib || exit /b 1
cl /nologo /utf-8 /W4 /WX /O2 /DUNICODE /D_UNICODE /I"%ROOT%\src" /I"%ROOT%\tests" /Fo"%BUILD_DIR%\\" "%ROOT%\src\core.c" "%ROOT%\tests\test_integration.c"    /Fe:"%BUILD_DIR%\test_integration.exe"    /link user32.lib shell32.lib advapi32.lib || exit /b 1
cl /nologo /utf-8 /W4 /WX /O2 /DUNICODE /D_UNICODE /I"%ROOT%\src" /I"%ROOT%\tests" /Fo"%BUILD_DIR%\\" "%ROOT%\src\core.c" "%ROOT%\tests\test_perf_load.c"      /Fe:"%BUILD_DIR%\test_perf_load.exe"      /link user32.lib psapi.lib || exit /b 1
cl /nologo /utf-8 /W4 /WX /O2 /DUNICODE /D_UNICODE /I"%ROOT%\src" /I"%ROOT%\tests" /Fo"%BUILD_DIR%\\" "%ROOT%\src\core.c" "%ROOT%\tests\test_smoke_regression.c" /Fe:"%BUILD_DIR%\test_smoke_regression.exe" /link user32.lib psapi.lib || exit /b 1
cl /nologo /utf-8 /O2 /DUNICODE /D_UNICODE /Fo"%BUILD_DIR%\\" "%ROOT%\tests\e2e_win32_tsf.c"       /Fe:"%BUILD_DIR%\e2e_win32_tsf.exe"       /link user32.lib imm32.lib || exit /b 1
cl /nologo /utf-8 /O2 /DUNICODE /D_UNICODE /Fo"%BUILD_DIR%\\" "%ROOT%\tests\e2e_right_alt_switch.c" /Fe:"%BUILD_DIR%\e2e_right_alt_switch.exe" /link user32.lib imm32.lib || exit /b 1
cl /nologo /utf-8 /O2 /DUNICODE /D_UNICODE /Fo"%BUILD_DIR%\\" "%ROOT%\tests\e2e_chromium.c"         /Fe:"%BUILD_DIR%\e2e_chromium.exe"         /link user32.lib imm32.lib || exit /b 1

del /q "%BUILD_DIR%\*.obj" 2>nul

"%BUILD_DIR%\test_unit.exe"           || set "FAILED=1"
"%BUILD_DIR%\test_contract_error.exe" || set "FAILED=1"
"%BUILD_DIR%\test_integration.exe"    || set "FAILED=1"
"%BUILD_DIR%\test_perf_load.exe"      || set "FAILED=1"
"%BUILD_DIR%\test_smoke_regression.exe" || set "FAILED=1"

if "%~1"=="--with-e2e" (
    echo.
    echo === LAYER 6: REAL OS E2E TESTS [Mode A: RightAlt=OFF + Mode B: RightAlt=ON] ===
    "%BUILD_DIR%\AutoHangul.exe" --disable-ralt-switch
    start "" "%BUILD_DIR%\AutoHangul.exe"
    ping -n 2 127.0.0.1 >nul
    "%BUILD_DIR%\e2e_win32_tsf.exe" || set "FAILED=1"

    "%BUILD_DIR%\AutoHangul.exe" --enable-ralt-switch
    ping -n 2 127.0.0.1 >nul
    "%BUILD_DIR%\e2e_right_alt_switch.exe" || set "FAILED=1"

    "%BUILD_DIR%\AutoHangul.exe" --disable-ralt-switch
    "%BUILD_DIR%\AutoHangul.exe" --stop
)

del /q "%BUILD_DIR%\test_*.exe" "%BUILD_DIR%\e2e_*.exe" 2>nul

echo.
if "!FAILED!"=="0" (
    echo ==================================================
    echo   ALL TEST LAYERS PASSED 100%%!
    echo ==================================================
    exit /b 0
) else (
    echo ==================================================
    echo   SOME TESTS FAILED!
    echo ==================================================
    exit /b 1
)
