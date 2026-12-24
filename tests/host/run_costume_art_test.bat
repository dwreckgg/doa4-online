@echo off
rem Builds and runs the costume art pack host test (src/doa4_costume_art.h, src/doa4_costume_art.cpp) with clang-cl (no
rem CMake). Needs nothing from the SDK. miniz is compiled to take its memory from the test, which can refuse it.
rem Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_costume_art_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\miniz.obj" del /q "%OUT%\miniz.obj"
if exist "%OUT%\costume_art_host_test.exe" del /q "%OUT%\costume_art_host_test.exe"
set "MINIZ=%~dp0..\..\third_party\miniz"
clang-cl /nologo /c /O2 /Dmalloc=costume_art_test_malloc /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%MINIZ%" "%MINIZ%\miniz.c" /Fo"%OUT%\miniz.obj"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
clang-cl /nologo /std:c++latest /EHsc /O2 /W4 /WX /D_MSVC_STL_HARDENING=1 /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%MINIZ%" "%~dp0costume_art_host_test.cpp" "%~dp0..\..\src\doa4_costume_art.cpp" "%~dp0..\..\src\doa4_gamefiles.cpp" "%~dp0..\..\src\doa4_xdvdfs.cpp" "%OUT%\miniz.obj" /Fo"%OUT%\\" /Fe"%OUT%\costume_art_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\costume_art_host_test.exe" %*
