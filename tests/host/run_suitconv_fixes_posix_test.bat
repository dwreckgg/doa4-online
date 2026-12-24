@echo off
rem Builds and runs the suit converter's portable whole-suit test with clang-cl (no CMake), under the converter's
rem floating-point flags for every translation unit (x86-64-v2 with FMA switched off, no contraction, no fast-math, no
rem errno). Nothing here scans the objects for FMA or C runtime math: run_suitconv_convert_test.bat scans the converter's
rem sources (its 18 converter objects, suitconv_fp_scan.py) built with the same flags; the other sources this test links
rem (afs overlay, xdvdfs, gamefiles) and the test itself are not scanned by either runner.
rem Output goes to %TEMP%\doa4_suitconv_posix_test; DOA4_SUITCONV_OUT, if set, replaces that folder.
rem Environment variables read by the test (optional, read-only): DOA4_SUITCONV_DISC (the DOAX2 ISO or an extracted
rem folder) and DOA4_SUITCONV_GAME_DIR (the DOA4 game folder): both or neither.
rem Prints "skipped sections: K" and "PASSED: N checks, 0 failures" (or FAILED) as its last lines.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_suitconv_posix_test"
if defined DOA4_SUITCONV_OUT set "OUT=%DOA4_SUITCONV_OUT%"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\suitconv_fixes_posix_test.exe" del /q "%OUT%\suitconv_fixes_posix_test.exe"
set "SRC=%~dp0..\..\src"
set FPFLAGS=/clang:-march=x86-64-v2 /clang:-mno-fma /clang:-ffp-contract=off /clang:-fno-fast-math /clang:-fno-math-errno
set CXXFLAGS=/nologo /std:c++latest /EHsc /O2 %FPFLAGS%
clang-cl %CXXFLAGS% "%~dp0suitconv_fixes_posix_test.cpp" "%SRC%\doa4_suitconv_num.cpp" "%SRC%\doa4_suitconv_sort.cpp" "%SRC%\doa4_suitconv_tpr.cpp" "%SRC%\doa4_suitconv_recipe.cpp" "%SRC%\doa4_suitconv_inputs.cpp" "%SRC%\doa4_suitconv_core.cpp" "%SRC%\doa4_suitconv_trace.cpp" "%SRC%\doa4_suitconv_catx.cpp" "%SRC%\doa4_suitconv_bust.cpp" "%SRC%\doa4_suitconv_waist.cpp" "%SRC%\doa4_suitconv_hands.cpp" "%SRC%\doa4_suitconv_cloth.cpp" "%SRC%\doa4_suitconv_gencloth.cpp" "%SRC%\doa4_suitconv_wrist.cpp" "%SRC%\doa4_suitconv_neck.cpp" "%SRC%\doa4_suitconv_chains.cpp" "%SRC%\doa4_suitconv_hair.cpp" "%SRC%\doa4_suitconv_slimread.cpp" "%SRC%\doa4_suitconv_slimgrid.cpp" "%SRC%\doa4_suitconv_slimscan.cpp" "%SRC%\doa4_suitconv_slimwrite.cpp" "%SRC%\doa4_suitconv_skirt.cpp" "%SRC%\doa4_suitconv_bustcover.cpp" "%SRC%\doa4_suitconv_sarong.cpp" "%SRC%\doa4_suitconv_sheet.cpp" "%SRC%\doa4_suitconv_leisheet.cpp" "%SRC%\doa4_suitconv_ayanesheet.cpp" "%SRC%\doa4_suitconv.cpp" "%SRC%\doa4_afs_overlay.cpp" "%SRC%\doa4_xdvdfs.cpp" "%SRC%\doa4_gamefiles.cpp" bcrypt.lib /Fo"%OUT%\\" /Fe"%OUT%\suitconv_fixes_posix_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\suitconv_fixes_posix_test.exe"
exit /b %errorlevel%
