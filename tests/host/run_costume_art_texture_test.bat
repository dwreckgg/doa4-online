@echo off
rem Builds and runs the costume art texture host test (src/doa4_costume_art_texture.h, src/doa4_costume_art_texture.cpp)
rem with clang-cl (no CMake). doa4_colourgen_dxt.cpp is here to be compared with. Needs nothing from the SDK. Prints
rem "PASSED: N checks, 0 failures" (or FAILED) as its last line.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_costume_art_texture_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\costume_art_texture_host_test.exe" del /q "%OUT%\costume_art_texture_host_test.exe"
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 "%~dp0costume_art_texture_host_test.cpp" "%~dp0..\..\src\doa4_costume_art_texture.cpp" "%~dp0..\..\src\doa4_colourgen_dxt.cpp" "%~dp0..\..\src\doa4_gamefiles.cpp" "%~dp0..\..\src\doa4_xdvdfs.cpp" /Fo"%OUT%\\" /Fe"%OUT%\costume_art_texture_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\costume_art_texture_host_test.exe" %*
