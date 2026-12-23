@echo off
rem Builds and runs the DOA ONLINE rooms host test (src/retail/rpo_live.h "Rooms", rpo_live.cpp; real online plan Task
rem 14) with clang-cl (no CMake), against the fake server tests/host/rpo_fake_server.h, with the same sources as
rem run_rpo_live_start_test.bat (the start, the client, the carrier and its transport, the identity, the switch, the
rem request queue rp_async.cpp, rp_session.cpp, rp_rules.cpp, rpo_net.cpp). From the SDK it includes one header,
rem rex/system/xam/live_endpoint.h (standard library only), from REXSDK_DIR (default sdk-ro beside this worktree). Links
rem ws2_32.lib, iphlpapi.lib and bcrypt.lib. The test opens TCP and UDP sockets on 127.0.0.1 port 0 only and makes and
rem removes its own folder under %TEMP%. About 10 s when green.
setlocal
if "%REXSDK_DIR%"=="" set "REXSDK_DIR=%~dp0..\..\..\sdk-ro"
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_rpo_live_rooms_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\rpo_live_rooms_host_test.exe" del "%OUT%\rpo_live_rooms_host_test.exe"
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
set "R=%~dp0..\..\src\retail"
rem Task 16a: rpo_live.cpp also calls rpo_stats.cpp (with rp_stats.cpp) and rpo_unsent.cpp (xxHash header only)
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%~dp0..\..\src" /I"%REXSDK_DIR%\include" /I"%REXSDK_DIR%\thirdparty\xxHash" /I"%MONO%" /I"%MINIZ%" "%~dp0rpo_live_rooms_host_test.cpp" "%R%\rpo_live.cpp" "%R%\rpo_friends.cpp" "%R%\rpo_economy.cpp" "%R%\rpo_promos.cpp" "%R%\rpo_catalog.cpp" "%R%\rpo_costume_gate.cpp" "%R%\rpo_stats.cpp" "%R%\rp_stats.cpp" "%R%\rpo_unsent.cpp" "%R%\rpo_carrier.cpp" "%R%\rpo_desync.cpp" "%R%\rpo_conn_type.cpp" "%R%\rpo_conn_type_win.cpp" "%R%\rpo_max_ping.cpp" "%R%\rpo_match.cpp" "%R%\rpo_paths.cpp" "%R%\rpo_ping.cpp" "%R%\rpo_client.cpp" "%R%\rpo_wire.cpp" "%R%\rpo_crypto.cpp" "%R%\rpo_identity.cpp" "%R%\rpo_addr.cpp" "%R%\rp_switch.cpp" "%R%\rp_answers.cpp" "%R%\rpo_net.cpp" "%R%\rp_async.cpp" "%R%\rp_session.cpp" "%R%\rp_rules.cpp" "%OUT%\np_transport.obj" "%OUT%\np_wire.obj" "%OUT%\np_rules.obj" "%OUT%\monocypher.obj" "%OUT%\monocypher-ed25519.obj" "%OUT%\miniz.obj" ws2_32.lib iphlpapi.lib bcrypt.lib /Fo"%OUT%\\" /Fe"%OUT%\rpo_live_rooms_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\rpo_live_rooms_host_test.exe"
