@echo off
rem Builds and runs the DOA2U one-pick import flow host test (src/doa4_doa2u_import_flow.cpp, one-pick plan Task 5a) with
rem clang-cl (no CMake). Links the real LogTail and ParseAtLine (doa4_doa2u_import_runner.cpp); the child and the disc
rem extract are fakes. Also links doa4_doa2u_importer_get.cpp (Decide, DownloadNote, SameDrive, ReadMarker: importer
rem download plan Task 3); the download itself (get_importer) is a fake. doa4_doa2u_import_swap.cpp (with its SHA-1) is
rem linked for the library helpers the flow uses. Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_doa2u_import_flow_test"
if not exist "%OUT%" mkdir "%OUT%"
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 "%~dp0doa2u_import_flow_host_test.cpp" "%~dp0..\..\src\doa4_doa2u_import_flow.cpp" "%~dp0..\..\src\doa4_doa2u_import_runner.cpp" "%~dp0..\..\src\doa4_doa2u_importer_get.cpp" "%~dp0..\..\src\doa4_doa2u_import_swap.cpp" "%~dp0..\..\src\doa4_gamefiles.cpp" "%~dp0..\..\src\doa4_xdvdfs.cpp" /Fo"%OUT%\\" /Fe"%OUT%\doa2u_import_flow_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\doa2u_import_flow_host_test.exe"
