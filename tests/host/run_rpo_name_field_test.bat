@echo off
rem Builds and runs the player name field's host test (src/retail/rpo_live.h PendingName, SetPendingName,
rem NameFieldShown, NameSetText; src/retail/rpo_identity.h ReadIdentity; real online plan Task 17, rulings R169-R173)
rem with clang-cl (no CMake). The same sources as run_rpo_live_start_test.bat (rpo_live.cpp needs them all; Monocypher's
rem two .c files compiled as C in a separate step; np_transport, np_wire, np_rules compiled apart with the transport
rem runner's flags). REXSDK_DIR is set (default sdk-ro beside this worktree) for rpo_net.h's live_endpoint.h and
rem rpo_wire.h's include of rp_meet.h. Links ws2_32.lib, iphlpapi.lib and bcrypt.lib. The test's one online start talks
rem to the fake server on 127.0.0.1 port 0 (its carrier binds port 0 through SetCarrierPortForTest) and makes and
rem removes its own folder under %TEMP%. About 1 s when green (no start waits its bound).
setlocal
if "%REXSDK_DIR%"=="" set "REXSDK_DIR=%~dp0..\..\..\sdk-ro"
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_rpo_name_field_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\rpo_name_field_host_test.exe" del "%OUT%\rpo_name_field_host_test.exe"
set "MONO=%~dp0..\..\third_party\monocypher"
clang-cl /nologo /c /O2 /I"%MONO%" "%MONO%\monocypher.c" "%MONO%\monocypher-ed25519.c" /Fo"%OUT%\\"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
set "MINIZ=%~dp0..\..\third_party\miniz"
clang-cl /nologo /c /O2 /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%MINIZ%" "%MINIZ%\miniz.c" /Fo"%OUT%\miniz.obj"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
set "N=%~dp0..\..\src\net"
clang-cl /nologo /std:c++20 /EHsc /O2 /D_MSVC_STL_HARDENING=1 /D_WIN32_WINNT=0x0A00 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /c "%N%\np_transport.cpp" "%N%\np_wire.cpp" "%N%\np_rules.cpp" /Fo"%OUT%\\"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%~dp0..\..\src" /I"%REXSDK_DIR%\include" /I"%REXSDK_DIR%\thirdparty\xxHash" /I"%MONO%" /I"%MINIZ%" "%~dp0rpo_name_field_host_test.cpp" "%~dp0..\..\src\retail\rpo_live.cpp" "%~dp0..\..\src\retail\rpo_friends.cpp" "%~dp0..\..\src\retail\rpo_economy.cpp" "%~dp0..\..\src\retail\rpo_promos.cpp" "%~dp0..\..\src\retail\rpo_catalog.cpp" "%~dp0..\..\src\retail\rpo_costume_gate.cpp" "%~dp0..\..\src\retail\rpo_stats.cpp" "%~dp0..\..\src\retail\rp_stats.cpp" "%~dp0..\..\src\retail\rpo_unsent.cpp" "%~dp0..\..\src\retail\rpo_carrier.cpp" "%~dp0..\..\src\retail\rpo_desync.cpp" "%~dp0..\..\src\retail\rpo_conn_type.cpp" "%~dp0..\..\src\retail\rpo_conn_type_win.cpp" "%~dp0..\..\src\retail\rpo_max_ping.cpp" "%~dp0..\..\src\retail\rpo_match.cpp" "%~dp0..\..\src\retail\rpo_paths.cpp" "%~dp0..\..\src\retail\rpo_ping.cpp" "%~dp0..\..\src\retail\rpo_client.cpp" "%~dp0..\..\src\retail\rpo_wire.cpp" "%~dp0..\..\src\retail\rpo_crypto.cpp" "%~dp0..\..\src\retail\rpo_identity.cpp" "%~dp0..\..\src\retail\rpo_addr.cpp" "%~dp0..\..\src\retail\rp_switch.cpp" "%~dp0..\..\src\retail\rp_answers.cpp" "%~dp0..\..\src\retail\rpo_net.cpp" "%~dp0..\..\src\retail\rp_async.cpp" "%~dp0..\..\src\retail\rp_session.cpp" "%~dp0..\..\src\retail\rp_rules.cpp" "%OUT%\np_transport.obj" "%OUT%\np_wire.obj" "%OUT%\np_rules.obj" "%OUT%\monocypher.obj" "%OUT%\monocypher-ed25519.obj" "%OUT%\miniz.obj" ws2_32.lib iphlpapi.lib bcrypt.lib /Fo"%OUT%\\" /Fe"%OUT%\rpo_name_field_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\rpo_name_field_host_test.exe"
