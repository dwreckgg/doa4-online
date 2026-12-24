@echo off
rem Builds and runs the costume moves host test (src/doa4_costume_moves.h, src/doa4_costume_moves.cpp) with clang-cl (no
rem CMake). The other sources are there for the art pack in the program, which holds the hats. Needs nothing from the SDK.
rem DOA4_XMAS_HAT_FRAMES, if set, is a file of recorded head frames (one line a step: model slot, the head's three rows,
rem its place, and after them the tail's tip as it has to come out, if it is known). Unset: that group prints SKIPPED.
rem Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_costume_moves_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\miniz.obj" del /q "%OUT%\miniz.obj"
if exist "%OUT%\costume_moves_host_test.exe" del /q "%OUT%\costume_moves_host_test.exe"
set "MINIZ=%~dp0..\..\third_party\miniz"
clang-cl /nologo /c /O2 /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%MINIZ%" "%MINIZ%\miniz.c" /Fo"%OUT%\miniz.obj"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
clang-cl /nologo /std:c++latest /EHsc /O2 /W4 /WX /D_MSVC_STL_HARDENING=1 /D_CRT_SECURE_NO_WARNINGS /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%MINIZ%" "%~dp0costume_moves_host_test.cpp" "%~dp0..\..\src\doa4_costume_moves.cpp" "%~dp0..\..\src\doa4_costume_art.cpp" "%~dp0..\..\src\doa4_costume_art_data.cpp" "%~dp0..\..\src\doa4_costume_art_texture.cpp" "%~dp0..\..\src\doa4_achievements.cpp" "%~dp0..\..\src\doa4_colourgen_dxt.cpp" "%~dp0..\..\src\doa4_afs_overlay.cpp" "%~dp0..\..\src\doa4_gamefiles.cpp" "%~dp0..\..\src\doa4_xdvdfs.cpp" "%OUT%\miniz.obj" /Fo"%OUT%\\" /Fe"%OUT%\costume_moves_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\costume_moves_host_test.exe" %*
