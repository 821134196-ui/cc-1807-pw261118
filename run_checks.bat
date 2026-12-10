@echo off
rem ===========================================================================
rem Full local verification campaign (release build).
rem   1. build heatsim.exe
rem   2. generate input decks
rem   3. 4-grid analytic convergence study (order must be >= 3)
rem   4. two-layer pulse: baseline (N=300), independent fine grid (N=1200),
rem      and a planned interruption right after the pulse ends
rem   5. truncate/tamper the interrupted outputs into resume fixtures
rem   6. resume runs (normal, lagging heat report, rejected bad snapshot)
rem   7. million-cell RSS check
rem   8. independent Python verification of every criterion
rem Requires only the local MSVC Build Tools already installed on this machine.
rem ===========================================================================
setlocal EnableDelayedExpansion
cd /d %~dp0

call build.bat || exit /b 1
python scripts\gen_inputs.py || exit /b 1

if exist out rmdir /s /q out
if exist fixtures rmdir /s /q fixtures
mkdir out\logs

echo.
echo --- 1/7 analytic convergence (N = 150, 300, 600, 1200) ---
for %%N in (150 300 600 1200) do (
  bin\heatsim.exe run --deck inputs\convergence_n%%N.in --out out\convergence\n%%N > out\logs\conv_%%N.log 2>&1
  if errorlevel 1 (echo [FAIL] convergence run N=%%N & exit /b 1)
)

echo --- 2/7 two-layer pulse: baseline N=300 ---
bin\heatsim.exe run --deck inputs\pulse_base.in --out out\pulse_base > out\logs\pulse_base.log 2>&1
if errorlevel 1 (echo [FAIL] baseline run & exit /b 1)

echo --- 3/7 independent fine grid N=1200 ---
bin\heatsim.exe run --deck inputs\pulse_fine.in --out out\pulse_fine > out\logs\pulse_fine.log 2>&1
if errorlevel 1 (echo [FAIL] fine run & exit /b 1)

echo --- 4/7 planned interruption at step 1728 (pulse ends at 1680) ---
bin\heatsim.exe run --deck inputs\pulse_base.in --out out\interrupted --stop-after-steps 1728 > out\logs\interrupted.log 2>&1
if !errorlevel! neq 10 (echo [FAIL] interrupted run must exit with code 10, got !errorlevel! & exit /b 1)

echo --- 5/7 build half-frame / lag-report / bad-snapshot fixtures ---
python scripts\make_fixtures.py || exit /b 1

echo --- 6/7 resume runs ---
bin\heatsim.exe run --deck inputs\pulse_base.in --out fixtures\resumed --resume fixtures\interrupted\recovery\s_001728.snap > out\logs\resumed.log 2>&1
if errorlevel 1 (echo [FAIL] clean resume & exit /b 1)
bin\heatsim.exe run --deck inputs\pulse_base.in --out fixtures\resumed_heatlag --resume fixtures\interrupted_heatlag\recovery\s_001728.snap > out\logs\resumed_heatlag.log 2>&1
if errorlevel 1 (echo [FAIL] resume with lagging report & exit /b 1)
bin\heatsim.exe run --deck inputs\pulse_base.in --out fixtures\resumed_bad --resume fixtures\bad_snapshot.snap > out\logs\resumed_bad.log 2>&1
if !errorlevel! neq 3 (echo [FAIL] bad snapshot must be rejected with exit 3, got !errorlevel! & exit /b 1)
echo [OK] bad snapshot rejected with exit code 3
bin\heatsim.exe run --deck inputs\pulse_base.in --out fixtures\resumed_trunc --resume fixtures\truncated_snapshot.snap > out\logs\resumed_trunc.log 2>&1
if !errorlevel! neq 3 (echo [FAIL] truncated snapshot must be rejected with exit 3, got !errorlevel! & exit /b 1)
echo [OK] truncated snapshot rejected with exit code 3
bin\heatsim.exe run --deck fixtures\truncated_deck.in --out out\truncated_deck > out\logs\truncated_deck.log 2>&1
if !errorlevel! neq 2 (echo [FAIL] half-written deck must be rejected with exit 2, got !errorlevel! & exit /b 1)
echo [OK] half-written input deck rejected with exit code 2

echo --- 7/7 million-cell RSS and independent verification ---
bin\heatsim.exe memcheck --cells 1000000 --steps 3 > out\logs\memcheck.log 2>&1
if errorlevel 1 (echo [FAIL] memcheck & exit /b 1)
type out\logs\memcheck.log
python scripts\verify.py || exit /b 1

echo.
echo ALL CHECKS PASSED
endlocal
