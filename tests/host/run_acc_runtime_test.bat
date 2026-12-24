@echo off
rem Builds and runs the DOAX2 accessory runtime overlay + cache host test with clang-cl (no CMake),
rem compiling converter objects under strict FP flags and scanning them with suitconv_fp_scan.py.
setlocal
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_acc_runtime_test"
if defined DOA4_SUITCONV_OUT set "OUT=%DOA4_SUITCONV_OUT%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
if not exist "%OUT%\testobj" mkdir "%OUT%\testobj"
set "SRC=%~dp0..\..\src"
set FPFLAGS=/clang:-march=x86-64-v2 /clang:-mno-fma /clang:-ffp-contract=off /clang:-fno-fast-math /clang:-fno-math-errno
set CXXFLAGS=/nologo /std:c++latest /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" %FPFLAGS%
set STRICTFLAGS=/W4 /WX
if exist "%OUT%\obj\*.obj" del /q "%OUT%\obj\*.obj"
if exist "%OUT%\testobj\*.obj" del /q "%OUT%\testobj\*.obj"
if exist "%OUT%\acc_runtime_host_test.exe" del /q "%OUT%\acc_runtime_host_test.exe"
clang-cl %CXXFLAGS% /c "%SRC%\doa4_suitconv_num.cpp" /Fo"%OUT%\obj\doa4_suitconv_num.obj" > "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% /c "%SRC%\doa4_suitconv_tpr.cpp" /Fo"%OUT%\obj\doa4_suitconv_tpr.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% /c "%SRC%\doa4_suitconv_recipe.cpp" /Fo"%OUT%\obj\doa4_suitconv_recipe.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% /c "%SRC%\doa4_suitconv_inputs.cpp" /Fo"%OUT%\obj\doa4_suitconv_inputs.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% %STRICTFLAGS% /c "%SRC%\doa4_acc_recipe.cpp" /Fo"%OUT%\obj\doa4_acc_recipe.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% %STRICTFLAGS% /c "%SRC%\doa4_accconv.cpp" /Fo"%OUT%\obj\doa4_accconv.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% %STRICTFLAGS% /c "%SRC%\doa4_accconv_job.cpp" /Fo"%OUT%\obj\doa4_accconv_job.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl %CXXFLAGS% %STRICTFLAGS% /c "%SRC%\doa4_acc_splice.cpp" /Fo"%OUT%\obj\doa4_acc_splice.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo /std:c++latest /EHsc /O2 %STRICTFLAGS% /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%SRC%\doa4_acc_manifest.cpp" /Fo"%OUT%\testobj\doa4_acc_manifest.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo /std:c++latest /EHsc /O2 %STRICTFLAGS% /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%SRC%\doa4_acc_runtime.cpp" /Fo"%OUT%\testobj\doa4_acc_runtime.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo /std:c++latest /EHsc /O2 %STRICTFLAGS% /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%SRC%\doa4_suits_manifest.cpp" /Fo"%OUT%\testobj\doa4_suits_manifest.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo /std:c++latest /EHsc /O2 %STRICTFLAGS% /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%SRC%\doa4_afs_overlay.cpp" /Fo"%OUT%\testobj\doa4_afs_overlay.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo /std:c++latest /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%SRC%\doa4_xdvdfs.cpp" /Fo"%OUT%\testobj\doa4_xdvdfs.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo /std:c++latest /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%SRC%\doa4_gamefiles.cpp" /Fo"%OUT%\testobj\doa4_gamefiles.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo /std:c++latest /EHsc /O2 %STRICTFLAGS% /D_CRT_SECURE_NO_WARNINGS /I"%SRC%" /c "%~dp0acc_runtime_host_test.cpp" /Fo"%OUT%\testobj\acc_runtime_host_test.obj" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
clang-cl /nologo "%OUT%\testobj\acc_runtime_host_test.obj" "%OUT%\obj\doa4_suitconv_num.obj" "%OUT%\obj\doa4_suitconv_tpr.obj" "%OUT%\obj\doa4_suitconv_recipe.obj" "%OUT%\obj\doa4_suitconv_inputs.obj" "%OUT%\obj\doa4_acc_recipe.obj" "%OUT%\obj\doa4_accconv.obj" "%OUT%\obj\doa4_accconv_job.obj" "%OUT%\obj\doa4_acc_splice.obj" "%OUT%\testobj\doa4_acc_manifest.obj" "%OUT%\testobj\doa4_acc_runtime.obj" "%OUT%\testobj\doa4_suits_manifest.obj" "%OUT%\testobj\doa4_afs_overlay.obj" "%OUT%\testobj\doa4_xdvdfs.obj" "%OUT%\testobj\doa4_gamefiles.obj" bcrypt.lib /Fe"%OUT%\acc_runtime_host_test.exe" >> "%OUT%\acc_runtime_build.log" 2>&1
if errorlevel 1 goto failed
py -3 -I "%~dp0suitconv_fp_scan.py" "%OUT%\obj" "%OUT%\obj\doa4_acc_recipe.obj" "%OUT%\obj\doa4_accconv.obj" "%OUT%\obj\doa4_accconv_job.obj" "%OUT%\obj\doa4_acc_splice.obj" > "%OUT%\acc_runtime_scan.log" 2>&1
if errorlevel 1 goto scanfailed
type "%OUT%\acc_runtime_scan.log"
"%OUT%\acc_runtime_host_test.exe"
exit /b %errorlevel%
:scanfailed
type "%OUT%\acc_runtime_scan.log"
echo FP SCAN FAILED: a converter object has an FMA instruction or a C runtime math call, or the scan could not run
echo FAILED: 1 checks, 1 failures
exit /b 1
:failed
type "%OUT%\acc_runtime_build.log"
echo BUILD FAILED
exit /b 1
