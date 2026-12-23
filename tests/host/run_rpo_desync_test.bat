@echo off
rem Builds and runs the host test of the in-match desync check (src/retail/rpo_desync.h/.cpp).
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_rpo_desync_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\rpo_desync_host_test.exe" del "%OUT%\rpo_desync_host_test.exe"
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 -fsanitize=undefined -fsanitize-trap=undefined "%~dp0rpo_desync_host_test.cpp" "%~dp0..\..\src\retail\rpo_desync.cpp" /Fo"%OUT%\\" /Fe"%OUT%\rpo_desync_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\rpo_desync_host_test.exe"
