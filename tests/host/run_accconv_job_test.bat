@echo off
rem Builds and runs the DOAX2 accessory parallel import job + fast-path host test with clang-cl (no CMake),
rem compiling converter objects under strict FP flags and scanning them with suitconv_fp_scan.py.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_accconv_job_test"
if defined DOA4_SUITCONV_OUT set "OUT=%DOA4_SUITCONV_OUT%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
if not exist "%OUT%\testobj" mkdir "%OUT%\testobj"
set "SRC=%~dp0..\..\src"
set FPFLAGS=/clang:-march=x86-64-v2 /clang:-mno-fma /clang:-ffp-contract=off /clang:-fno-fast-math /clang:-fno-math-errno
set CXXFLAGS=/nologo /std:c++latest /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" %FPFLAGS%
set STRICTFLAGS=/W4 /WX
if exist "%OUT%\obj\*.obj" del /q "%OUT%\obj\*.obj"
if exist "%OUT%\testobj\*.obj" del /q "%OUT%\testobj\*.obj"
if exist "%OUT%\accconv_job_host_test.exe" del /q "%OUT%\accconv_job_host_test.exe"
type nul > "%OUT%\accconv_job_build.log"
for %%f in (num sort tpr recipe inputs core trace catx bust waist hands cloth gencloth wrist neck chains hair slimread slimgrid slimscan slimwrite skirt bustcover sarong sheet leisheet ayanesheet) do (
  clang-cl %CXXFLAGS% /c "%SRC%\doa4_suitconv_%%f.cpp" /Fo"%OUT%\obj\doa4_suitconv_%%f.obj" >> "%OUT%\accconv_job_build.log" 2>&1 || goto failed
)
clang-cl %CXXFLAGS% /c "%SRC%\doa4_suitconv.cpp" /Fo"%OUT%\obj\doa4_suitconv.obj" >> "%OUT%\accconv_job_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% /c "%SRC%\doa4_suitconv_job.cpp" /Fo"%OUT%\obj\doa4_suitconv_job.obj" >> "%OUT%\accconv_job_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% %STRICTFLAGS% /c "%SRC%\doa4_acc_recipe.cpp" /Fo"%OUT%\obj\doa4_acc_recipe.obj" >> "%OUT%\accconv_job_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% %STRICTFLAGS% /c "%SRC%\doa4_accconv.cpp" /Fo"%OUT%\obj\doa4_accconv.obj" >> "%OUT%\accconv_job_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% %STRICTFLAGS% /c "%SRC%\doa4_accconv_job.cpp" /Fo"%OUT%\obj\doa4_accconv_job.obj" >> "%OUT%\accconv_job_build.log" 2>&1
if errorlevel 1 goto failed
for %%f in (afs_overlay xdvdfs gamefiles suit_pack suits_manifest acc_manifest suits costumes file_rows suits_import_flow suits_import_runner) do (
  clang-cl /nologo /std:c++latest /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%SRC%\doa4_%%f.cpp" /Fo"%OUT%\testobj\doa4_%%f.obj" >> "%OUT%\accconv_job_build.log" 2>&1 || goto failed
)
clang-cl /nologo /std:c++latest /EHsc /O2 %STRICTFLAGS% /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%~dp0accconv_job_host_test.cpp" /Fo"%OUT%\testobj\accconv_job_host_test.obj" >> "%OUT%\accconv_job_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo "%OUT%\testobj\accconv_job_host_test.obj" "%OUT%\obj\doa4_suitconv_num.obj" "%OUT%\obj\doa4_suitconv_sort.obj" "%OUT%\obj\doa4_suitconv_tpr.obj" "%OUT%\obj\doa4_suitconv_recipe.obj" "%OUT%\obj\doa4_suitconv_inputs.obj" "%OUT%\obj\doa4_suitconv_core.obj" "%OUT%\obj\doa4_suitconv_trace.obj" "%OUT%\obj\doa4_suitconv_catx.obj" "%OUT%\obj\doa4_suitconv_bust.obj" "%OUT%\obj\doa4_suitconv_waist.obj" "%OUT%\obj\doa4_suitconv_hands.obj" "%OUT%\obj\doa4_suitconv_cloth.obj" "%OUT%\obj\doa4_suitconv_gencloth.obj" "%OUT%\obj\doa4_suitconv_wrist.obj" "%OUT%\obj\doa4_suitconv_neck.obj" "%OUT%\obj\doa4_suitconv_chains.obj" "%OUT%\obj\doa4_suitconv_hair.obj" "%OUT%\obj\doa4_suitconv_slimread.obj" "%OUT%\obj\doa4_suitconv_slimgrid.obj" "%OUT%\obj\doa4_suitconv_slimscan.obj" "%OUT%\obj\doa4_suitconv_slimwrite.obj" "%OUT%\obj\doa4_suitconv_skirt.obj" "%OUT%\obj\doa4_suitconv_bustcover.obj" "%OUT%\obj\doa4_suitconv_sarong.obj" "%OUT%\obj\doa4_suitconv_sheet.obj" "%OUT%\obj\doa4_suitconv_leisheet.obj" "%OUT%\obj\doa4_suitconv_ayanesheet.obj" "%OUT%\obj\doa4_suitconv.obj" "%OUT%\obj\doa4_suitconv_job.obj" "%OUT%\obj\doa4_acc_recipe.obj" "%OUT%\obj\doa4_accconv.obj" "%OUT%\obj\doa4_accconv_job.obj" "%OUT%\testobj\doa4_afs_overlay.obj" "%OUT%\testobj\doa4_xdvdfs.obj" "%OUT%\testobj\doa4_gamefiles.obj" "%OUT%\testobj\doa4_suit_pack.obj" "%OUT%\testobj\doa4_suits_manifest.obj" "%OUT%\testobj\doa4_acc_manifest.obj" "%OUT%\testobj\doa4_suits.obj" "%OUT%\testobj\doa4_costumes.obj" "%OUT%\testobj\doa4_file_rows.obj" "%OUT%\testobj\doa4_suits_import_flow.obj" "%OUT%\testobj\doa4_suits_import_runner.obj" bcrypt.lib /Fe"%OUT%\accconv_job_host_test.exe" >> "%OUT%\accconv_job_build.log" 2>&1
if errorlevel 1 goto failed
py -3 -I "%~dp0suitconv_fp_scan.py" "%OUT%\obj" "%OUT%\obj\doa4_acc_recipe.obj" "%OUT%\obj\doa4_accconv.obj" "%OUT%\obj\doa4_accconv_job.obj" > "%OUT%\accconv_job_scan.log" 2>&1
if errorlevel 1 goto scanfailed
type "%OUT%\accconv_job_scan.log"
"%OUT%\accconv_job_host_test.exe"
exit /b %errorlevel%
:scanfailed
type "%OUT%\accconv_job_scan.log"
echo FP SCAN FAILED: a converter object has an FMA instruction or a C runtime math call, or the scan could not run
echo FAILED: 1 checks, 1 failures
exit /b 1
:failed
type "%OUT%\accconv_job_build.log"
echo BUILD FAILED
exit /b 1
