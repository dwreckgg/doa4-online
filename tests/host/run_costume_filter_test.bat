@echo off
rem Builds and runs the Costume Set Filter host test (src/doa4_costume_filter.h/.cpp +
rem src/doa4_random_costume_slot.h/.cpp) with clang-cl (no CMake). Needs nothing from the SDK.
rem Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_costume_filter_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\costume_filter_host_test.exe" del "%OUT%\costume_filter_host_test.exe"
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 "%~dp0costume_filter_host_test.cpp" "%~dp0..\..\src\doa4_costume_filter.cpp" "%~dp0..\..\src\doa4_library_layout.cpp" "%~dp0..\..\src\doa4_library.cpp" "%~dp0..\..\src\doa4_suit_pack.cpp" "%~dp0..\..\src\doa4_suits.cpp" "%~dp0..\..\src\doa4_afs_overlay.cpp" "%~dp0..\..\src\doa4_costumes.cpp" "%~dp0..\..\src\doa4_file_rows.cpp" "%~dp0..\..\src\doa4_suits_manifest.cpp" "%~dp0..\..\src\doa4_tweaks.cpp" "%~dp0..\..\src\doa4_gamefiles.cpp" "%~dp0..\..\src\doa4_xdvdfs.cpp" "%~dp0..\..\src\doa4_random_costume_slot.cpp" /Fo"%OUT%\\" /Fe"%OUT%\costume_filter_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\costume_filter_host_test.exe"
