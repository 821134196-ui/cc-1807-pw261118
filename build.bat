@echo off
rem Regular (optimized) build of the heat-conduction checkpointing solver.
rem Usage: build.bat
setlocal
cd /d %~dp0
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (echo [FAIL] vcvars64.bat not found & exit /b 1)
if not exist bin mkdir bin
cl /std:c++20 /EHsc /O2 /MT /W4 /nologo /D_CRT_SECURE_NO_WARNINGS /Fo:bin\ /Fe:bin\heatsim.exe ^
   src\common.cpp src\deck.cpp src\solver.cpp src\io.cpp src\main.cpp
if errorlevel 1 (echo [FAIL] build failed & exit /b 1)
echo [OK] built bin\heatsim.exe
endlocal
