@echo off
rem Layer 6: end-to-end tests. They send REAL keystrokes and mouse clicks to the desktop, so do not
rem touch the keyboard or mouse while they run. Needs Korean + Vietnamese (Telex) keyboards, and
rem Edge or Chrome for the Chromium suite.
setlocal EnableDelayedExpansion

set "ROOT=%~dp0.."
set "E2E_DIR=%ROOT%\build\test\e2e"
set "FAILED=0"

call "%~dp0msvc_env.bat"
if errorlevel 1 exit /b 1
call "%~dp0build.bat" "%E2E_DIR%"
if errorlevel 1 exit /b 1

rem A second instance would exit at once and the suites would silently test the running one
start "" /wait "%E2E_DIR%\AutoHangul.exe" --status
if not errorlevel 1 (
    echo [ERROR] AutoHangul is already running. Exit it from the tray ^(or run AutoHangul.exe --stop^),
    echo         run this script, then start it again.
    exit /b 1
)

for %%t in (e2e_win32_tsf e2e_right_alt_switch e2e_chromium) do (
    cl /nologo /utf-8 /O2 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /Fo"%E2E_DIR%\\" "%ROOT%\tests\%%t.c" /Fe:"%E2E_DIR%\%%t.exe" /link user32.lib imm32.lib || exit /b 1
)
del /q "%E2E_DIR%\*.obj" 2>nul

echo.
echo === LAYER 6: REAL OS E2E TESTS, RightAlt=OFF ===
start "" /wait "%E2E_DIR%\AutoHangul.exe" --disable-ralt-switch
start "" "%E2E_DIR%\AutoHangul.exe"
ping -n 2 127.0.0.1 >nul
"%E2E_DIR%\e2e_win32_tsf.exe" || set "FAILED=1"

set "BROWSER="
for %%b in (
    "%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe"
    "%ProgramFiles%\Microsoft\Edge\Application\msedge.exe"
    "%ProgramFiles%\Google\Chrome\Application\chrome.exe"
    "%LocalAppData%\Google\Chrome\Application\chrome.exe"
) do if not defined BROWSER if exist %%b set "BROWSER=%%~b"
if defined BROWSER (
    rem Guest mode in a throwaway profile. Without it Edge signs in with the Windows account,
    rem syncs the user's extensions and lets their pages steal focus from the test page.
    rmdir /s /q "%E2E_DIR%\browser" 2>nul
    start "" "!BROWSER!" --user-data-dir="%E2E_DIR%\browser" --guest --disable-sync --disable-extensions --no-first-run --no-default-browser-check --new-window "%ROOT%\tests\ime_test_page.html"
    "%E2E_DIR%\e2e_chromium.exe" || set "FAILED=1"
) else (
    echo [SKIP] Chromium suite: neither Edge nor Chrome was found.
)

echo.
echo === LAYER 6: REAL OS E2E TESTS, RightAlt=ON ===
start "" /wait "%E2E_DIR%\AutoHangul.exe" --enable-ralt-switch
ping -n 2 127.0.0.1 >nul
"%E2E_DIR%\e2e_right_alt_switch.exe" || set "FAILED=1"

start "" /wait "%E2E_DIR%\AutoHangul.exe" --stop
exit /b %FAILED%
