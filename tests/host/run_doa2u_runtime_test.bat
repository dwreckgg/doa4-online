@echo off
rem Builds and runs the DOA2U runtime host test with clang-cl (no CMake).
rem It compiles src/doa2u_*.cpp, src/doa4_sha256.cpp, src/doa4_doa2u_hooks.cpp with src/doa4_doa2u_select.cpp (Task 7's
rem select hooks live in the hooks file), src/doa4_doa2u_eyes.cpp (Task 9: the runtime's eye correction),
rem src/doa4_doa2u_neck.cpp (fix 4 Task 2: the neck correction), src/doa4_doa2u_portrait.cpp (fix 5: the box portrait raise),src/doa4_doa2u_swap_lock.cpp (fix 2b flicker: the per-model swap lock the hooks file holds) and (DOA2U Task 6: the start-up cases load
rem a library, order it and map package refusals back) src/doa4_library_layout.cpp with the sources it links with (the
rem list of run_library_layout_test.bat) with the SDK's headers (REXSDK_DIR, default sdk-np0 beside this
rem worktree) and the repository's generated/default/dead_or_alive_4_init.h, the way the game build does. The folder
rem tests/host/doa2u_shim comes first on the include path: its rex/logging/macros.h replaces the SDK's log macros (whose
rem functions live in the SDK library, which no host test links). Optional first argument: an extra include folder
rem searched before everything else (a mutation probe's header copies); "" for none. Optional second argument (DOA2U fix 4
rem Task 5, plan P7): extra compiler flags, e.g. "" /DDOA4_DOA2U_EYE_COUNTERS builds the test build's eye counters.
rem With no argument it compiles exactly as before.
rem Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.
setlocal
if "%REXSDK_DIR%"=="" set "REXSDK_DIR=%~dp0..\..\..\sdk-np0"
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
if "%OUT%"=="" set "OUT=%TEMP%\doa4_doa2u_runtime_test"
if not exist "%OUT%" mkdir "%OUT%"
set EXTRA=
if not "%~1"=="" set EXTRA=/I"%~1"
set EXTRA2=
if not "%~2"=="" set EXTRA2=%~2
clang-cl /nologo /std:c++latest /EHsc /O2 /MT /D_MSVC_STL_HARDENING=1 /DREX_PHYSICAL_OFFSET_IN_CODE=0 /DDOA4_ACC_OVERLAY_HOST_TEST -march=x86-64-v2 %EXTRA% %EXTRA2% /I"%~dp0doa2u_shim" /I"%~dp0..\.." /I"%~dp0..\..\src" /I"%REXSDK_DIR%\include" /I"%REXSDK_DIR%\thirdparty\simde" /I"%REXSDK_DIR%\thirdparty\fmt\include" /I"%REXSDK_DIR%\thirdparty\spdlog\include" "%~dp0doa2u_runtime_host_test.cpp" "%~dp0..\..\src\doa4_sha256.cpp" "%~dp0..\..\src\doa2u_runtime.cpp" "%~dp0..\..\src\doa2u_surface.cpp" "%~dp0..\..\src\doa2u_frames.cpp" "%~dp0..\..\src\doa2u_arm_roll.cpp" "%~dp0..\..\src\doa2u_chain.cpp" "%~dp0..\..\src\doa2u_grid.cpp" "%~dp0..\..\src\doa2u_guest_chain.cpp" "%~dp0..\..\src\doa2u_guest_accessory.cpp" "%~dp0..\..\src\doa2u_guest_effects.cpp" "%~dp0..\..\src\doa2u_guest_material.cpp" "%~dp0..\..\src\doa2u_shader_recipe.cpp" "%~dp0..\..\src\doa4_doa2u_hooks.cpp" "%~dp0..\..\src\doa4_doa2u_select.cpp" "%~dp0..\..\src\doa4_acc_select.cpp" "%~dp0..\..\src\doa4_acc_recipe.cpp" "%~dp0..\..\src\doa4_acc_overlay.cpp" "%~dp0..\..\src\doa4_costume_filter.cpp" "%~dp0..\..\src\doa4_random_costume_slot.cpp" "%~dp0..\..\src\doa4_doa2u_arms.cpp" "%~dp0..\..\src\doa4_doa2u_eyes.cpp" "%~dp0..\..\src\doa4_doa2u_neck.cpp" "%~dp0..\..\src\doa4_doa2u_portrait.cpp" "%~dp0..\..\src\doa4_doa2u_swap_lock.cpp" "%~dp0..\..\src\doa4_library_layout.cpp" "%~dp0..\..\src\doa4_library.cpp" "%~dp0..\..\src\doa4_suit_pack.cpp" "%~dp0..\..\src\doa4_suits.cpp" "%~dp0..\..\src\doa4_afs_overlay.cpp" "%~dp0..\..\src\doa4_costumes.cpp" "%~dp0..\..\src\doa4_file_rows.cpp" "%~dp0..\..\src\doa4_suits_manifest.cpp" "%~dp0..\..\src\doa4_tweaks.cpp" "%~dp0..\..\src\doa4_gamefiles.cpp" "%~dp0..\..\src\doa4_xdvdfs.cpp" /Fo"%OUT%\\" /Fe"%OUT%\doa2u_runtime_host_test.exe" > "%OUT%\build.log" 2>&1
if errorlevel 1 (
  type "%OUT%\build.log"
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\doa2u_runtime_host_test.exe"
