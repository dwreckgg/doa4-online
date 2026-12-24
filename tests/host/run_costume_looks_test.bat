@echo off
rem Builds and runs the host test of Alpha-152's Christmas looks (src/doa4_costume_looks.h) with clang-cl (no CMake, no SDK).
rem The sources are those of run_alpha_colours_test.bat: the slot table (src/doa4_colour_costumes.cpp) and what it needs.
rem Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_costume_looks_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\costume_looks_host_test.exe" del /q "%OUT%\costume_looks_host_test.exe"
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 "%~dp0costume_looks_host_test.cpp" "%~dp0..\..\src\doa4_colour_costumes.cpp" "%~dp0..\..\src\doa4_library.cpp" "%~dp0..\..\src\doa4_suit_pack.cpp" "%~dp0..\..\src\doa4_suits.cpp" "%~dp0..\..\src\doa4_suits_manifest.cpp" "%~dp0..\..\src\doa4_tweaks.cpp" "%~dp0..\..\src\doa4_afs_overlay.cpp" "%~dp0..\..\src\doa4_costumes.cpp" "%~dp0..\..\src\doa4_file_rows.cpp" "%~dp0..\..\src\doa4_gamefiles.cpp" "%~dp0..\..\src\doa4_xdvdfs.cpp" /Fo"%OUT%\\" /Fe"%OUT%\costume_looks_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\costume_looks_host_test.exe"
