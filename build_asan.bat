@echo off
rem AddressSanitizer build (debug info + /fsanitize=address).
rem Usage: build_asan.bat
setlocal
cd /d %~dp0
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (echo [FAIL] vcvars64.bat not found & exit /b 1)
if not exist bin mkdir bin
if not exist bin\asan mkdir bin\asan
cl /std:c++20 /EHsc /O2 /Zi /Fd"bin\asan\vc140.pdb" /fsanitize=address /MT /W4 /nologo ^
   /D_CRT_SECURE_NO_WARNINGS ^
   /Fo:bin\asan\ /Fe:bin\heatsim_asan.exe ^
   src\common.cpp src\deck.cpp src\solver.cpp src\io.cpp src\main.cpp
if errorlevel 1 (echo [FAIL] ASan build failed & exit /b 1)
rem Ship the dynamic ASan runtime next to the executable so it can be
rem launched without inheriting the vcvars PATH.
copy /y "%VCToolsInstallDir%bin\Hostx64\x64\clang_rt.asan_dynamic-x86_64.dll" bin\ >nul
if errorlevel 1 (echo [FAIL] cannot copy ASan runtime DLL & exit /b 1)
echo [OK] built bin\heatsim_asan.exe (+ clang_rt.asan_dynamic-x86_64.dll)
endlocal
