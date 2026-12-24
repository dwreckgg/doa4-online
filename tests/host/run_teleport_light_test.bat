@echo off
rem Builds and runs the teleport light host test (src/doa4_teleport_light.h: Alpha-152's teleport light in her colour
rem costume's colour) with clang-cl (no CMake), under the colour generator's floating-point flags for every translation
rem unit (as run_colourgen_test.bat: x86-64-v2 with FMA switched off, no contraction, no fast-math, no errno), with the
rem standard library's hardening on. It links the light recolour and the Alpha recipes (doa4_colourgen_light,
rem doa4_colourgen_alpha, with the converter objects they need: doa4_suitconv_num, doa4_suitconv_tpr) and the slot table
rem (doa4_colour_costumes, with suits_manifest, tweaks, afs_overlay, costumes, gamefiles, xdvdfs). Every object goes to
rem %TEMP%\doa4_teleport_light_test\obj\ and is deleted there first, so a stale object is never linked.
rem DOA4_TELEPORT_LIGHT_OUT, if set, replaces that output folder (the mutation probes build their copies elsewhere).
rem Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line; the exit code is the test's own.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_teleport_light_test"
if defined DOA4_TELEPORT_LIGHT_OUT set "OUT=%DOA4_TELEPORT_LIGHT_OUT%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
set "SRC=%~dp0..\..\src"
set FPFLAGS=/clang:-march=x86-64-v2 /clang:-mno-fma /clang:-ffp-contract=off /clang:-fno-fast-math /clang:-fno-math-errno
set CXXFLAGS=/nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 %FPFLAGS%
set "LOG=%OUT%\teleport_light_build.log"
if exist "%OUT%\obj\*.obj" del /q "%OUT%\obj\*.obj"
if exist "%OUT%\teleport_light_host_test.exe" del /q "%OUT%\teleport_light_host_test.exe"
type nul > "%LOG%"
for %%f in (doa4_suitconv_num doa4_suitconv_tpr doa4_colourgen_alpha doa4_colourgen_light doa4_colour_costumes doa4_library doa4_suit_pack doa4_suits doa4_file_rows doa4_suits_manifest doa4_tweaks doa4_afs_overlay doa4_costumes doa4_gamefiles doa4_xdvdfs) do (
  clang-cl %CXXFLAGS% /c "%SRC%\%%f.cpp" /Fo"%OUT%\obj\%%f.obj" >> "%LOG%" 2>&1 || goto failed
)
clang-cl %CXXFLAGS% /c "%~dp0teleport_light_host_test.cpp" /Fo"%OUT%\obj\teleport_light_host_test.obj" >> "%LOG%" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo "%OUT%\obj\*.obj" bcrypt.lib /Fe"%OUT%\teleport_light_host_test.exe" >> "%LOG%" 2>&1
if errorlevel 1 goto failed
"%OUT%\teleport_light_host_test.exe"
exit /b %errorlevel%
:failed
type "%LOG%"
echo BUILD FAILED
exit /b 1
