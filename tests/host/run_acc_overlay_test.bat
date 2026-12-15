@echo off
rem Builds and runs the Level 3 accessory plate overlay host test with clang-cl (no CMake, no SDK).
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_acc_overlay_test"
if not exist "%OUT%" mkdir "%OUT%"
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 /DDOA4_ACC_OVERLAY_HOST_TEST /clang:-march=x86-64-v2 /clang:-mno-fma /clang:-ffp-contract=off /clang:-fno-fast-math /clang:-fno-math-errno "%~dp0acc_overlay_host_test.cpp" "%~dp0..\..\src\doa4_acc_overlay.cpp" "%~dp0..\..\src\doa4_acc_select.cpp" "%~dp0..\..\src\doa4_acc_recipe.cpp" /Fo"%OUT%\\" /Fe"%OUT%\acc_overlay_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\acc_overlay_host_test.exe"
