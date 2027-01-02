@echo off
rem Layers 1-5 run against AutoHangulTest.exe, which has its own single-instance lock, window
rem class, INI file and Startup shortcut: a running AutoHangul is never stopped or reconfigured.
rem Add --with-e2e for layer 6, which types real keys on the desktop (see test.bat).
setlocal EnableDelayedExpansion

set "ROOT=%~dp0.."
set "TEST_DIR=%ROOT%\build\test"
set "FAILED=0"

call "%~dp0msvc_env.bat"
if errorlevel 1 exit /b 1
call "%~dp0build.bat" "%TEST_DIR%" test
if errorlevel 1 exit /b 1

echo.
echo [Build] Compiling test binaries...
set "CFLAGS=/nologo /utf-8 /W4 /WX /O2 /DUNICODE /D_UNICODE /DAH_TEST_INSTANCE"
set "TESTS=test_unit test_contract_error test_shell_sim test_integration test_perf_load test_smoke_regression"
set "SOURCES="
for %%t in (%TESTS%) do set SOURCES=!SOURCES! "%ROOT%\tests\%%t.c"
rem test_shell_sim.c includes main.c itself, with the Win32 input/IME/tray calls replaced by fakes
cl /c /MP %CFLAGS% /I"%ROOT%\src" /I"%ROOT%\tests" /Fo"%TEST_DIR%\\" "%ROOT%\src\core.c" !SOURCES! || exit /b 1
for %%t in (%TESTS%) do (
    link /nologo /SUBSYSTEM:CONSOLE /OUT:"%TEST_DIR%\%%t.exe" "%TEST_DIR%\core.obj" "%TEST_DIR%\%%t.obj" user32.lib shell32.lib advapi32.lib ole32.lib uuid.lib psapi.lib || exit /b 1
)
del /q "%TEST_DIR%\*.obj" 2>nul

for %%t in (%TESTS%) do (
    "%TEST_DIR%\%%t.exe" || set "FAILED=1"
)

set "SCOPE=LAYERS 1-5"
if "%~1"=="--with-e2e" (
    set "SCOPE=LAYERS 1-6"
    call "%~dp0test.bat" || set "FAILED=1"
)

echo.
if "!FAILED!"=="0" (
    echo === !SCOPE! PASSED ===
    exit /b 0
)
echo === SOME TESTS FAILED ===
exit /b 1
