@echo off
rem ===========================================================================
rem AddressSanitizer campaign against half-written / tampered inputs.
rem Run run_checks.bat first so that fixtures\ exists.
rem Every case must terminate with the documented exit code and must NOT
rem produce an AddressSanitizer error report.
rem ===========================================================================
setlocal EnableDelayedExpansion
cd /d %~dp0

rem Ensure the MSVC toolchain (and ASan runtime PATH) is available.
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (echo [FAIL] vcvars64.bat not found & exit /b 1)

call build_asan.bat || exit /b 1
if not exist fixtures\bad_snapshot.snap (
  echo [FAIL] fixtures missing; run run_checks.bat first
  exit /b 1
)
if not exist out\logs mkdir out\logs

set EXE=bin\heatsim_asan.exe

echo --- ASan: half-written input deck (expect exit 2) ---
%EXE% run --deck fixtures\truncated_deck.in --out out\asan_deck 2> out\logs\asan_deck.err
if !errorlevel! neq 2 (echo [FAIL] expected exit 2 & exit /b 1)
findstr /C:"AddressSanitizer" out\logs\asan_deck.err >nul && (echo [FAIL] ASan report & exit /b 1)
echo [OK]

echo --- ASan: tampered snapshot resume (expect exit 3) ---
%EXE% run --deck inputs\pulse_base.in --out out\asan_bad --resume fixtures\bad_snapshot.snap 2> out\logs\asan_bad.err
if !errorlevel! neq 3 (echo [FAIL] expected exit 3 & exit /b 1)
findstr /C:"AddressSanitizer" out\logs\asan_bad.err >nul && (echo [FAIL] ASan report & exit /b 1)
echo [OK]

echo --- ASan: truncated snapshot resume (expect exit 3) ---
%EXE% run --deck inputs\pulse_base.in --out out\asan_trunc --resume fixtures\truncated_snapshot.snap 2> out\logs\asan_trunc.err
if !errorlevel! neq 3 (echo [FAIL] expected exit 3 & exit /b 1)
findstr /C:"AddressSanitizer" out\logs\asan_trunc.err >nul && (echo [FAIL] ASan report & exit /b 1)
echo [OK]

echo --- ASan: resume over a half-written frame (expect exit 0) ---
rmdir /s /q fixtures\asan_resumed 2>nul
xcopy /e /i /y /q fixtures\interrupted fixtures\asan_resumed >nul
%EXE% run --deck inputs\pulse_base.in --out fixtures\asan_resumed --resume fixtures\interrupted\recovery\s_001728.snap 2> out\logs\asan_resume.err
if !errorlevel! neq 0 (echo [FAIL] expected exit 0 & exit /b 1)
findstr /C:"AddressSanitizer" out\logs\asan_resume.err >nul && (echo [FAIL] ASan report & exit /b 1)
echo [OK]

echo.
echo ALL ADDRESSSANITIZER CHECKS PASSED
endlocal
