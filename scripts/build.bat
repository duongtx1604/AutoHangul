@echo off
rem Usage: build.bat [output-dir] [test]
rem   output-dir  Where to put the EXE (default: build)
rem   test        Build AutoHangulTest.exe, an isolated instance used by the automated tests
setlocal EnableDelayedExpansion

set "ROOT=%~dp0.."
set "OUT_DIR=%~1"
if not defined OUT_DIR set "OUT_DIR=%ROOT%\build"
set "EXE=AutoHangul.exe"
set "DEFS="
if /i "%~2"=="test" (
    set "EXE=AutoHangulTest.exe"
    set "DEFS=/DAH_TEST_INSTANCE"
)
set "OBJ_DIR=%OUT_DIR%\obj"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"

call "%~dp0msvc_env.bat"
if errorlevel 1 exit /b 1

echo [1/2] Compiling Windows resources (icons, manifest, version info)...
rc /nologo /fo "%OBJ_DIR%\app.res" "%ROOT%\src\app.rc"
if errorlevel 1 exit /b 1

echo [2/2] Compiling %EXE% (x64 /O2 /GL /LTCG)...
rem /DEPENDENTLOADFLAG:0x800 loads DLLs from System32 only, never from the EXE's own folder
cl /nologo /utf-8 /W4 /WX /O2 /GL /MT /DUNICODE /D_UNICODE %DEFS% ^
    /I"%ROOT%\src" ^
    /Fo"%OBJ_DIR%\\" ^
    "%ROOT%\src\core.c" "%ROOT%\src\main.c" "%OBJ_DIR%\app.res" ^
    /Fe:"%OBJ_DIR%\%EXE%" ^
    /link /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /DEPENDENTLOADFLAG:0x800 ^
    user32.lib ole32.lib uuid.lib imm32.lib shell32.lib advapi32.lib winmm.lib wtsapi32.lib
if errorlevel 1 exit /b 1

move /y "%OBJ_DIR%\%EXE%" "%OUT_DIR%\%EXE%" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Cannot replace "%OUT_DIR%\%EXE%" - it is probably running.
    echo         Exit it first ^("%EXE%" --stop^), then build again.
    echo         The new build was kept at "%OBJ_DIR%\%EXE%".
    exit /b 1
)
rmdir /s /q "%OBJ_DIR%" 2>nul
echo [OK] Built: %OUT_DIR%\%EXE%
