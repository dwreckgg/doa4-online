@echo off
rem Builds and runs the DOA ONLINE mode's start host test (src/retail/rpo_live.h, rpo_live.cpp; real online plan Task 12)
rem with clang-cl (no CMake), against the Task 10 fake server tests/host/rpo_fake_server.h. rpo_live uses the switch
rem (rp_switch.cpp, rp_answers.cpp), the client (rpo_client.cpp over rpo_wire, rpo_crypto and the vendored Monocypher
rem 4.0.2: third_party/monocypher's two .c files compiled as C in a separate step), the identity file (rpo_identity.cpp)
rem and rpo_addr.cpp; from Task 14 also the rooms' rpo_net.cpp, rp_async.cpp (the clock and the request type),
rem rp_session.cpp and rp_rules.cpp. Needs nothing from the SDK but rex/system/xam/live_endpoint.h (rpo_net.h); REXSDK_DIR is set (default sdk-ro beside this worktree) only to keep the
rem runners alike and for rpo_wire.h's include of rp_meet.h. Links ws2_32.lib (sockets) and bcrypt.lib (OsRandom). The
rem test opens TCP and UDP sockets on 127.0.0.1 only (the fake listens on port 0; an online start's carrier binds port 0
rem through rpo_live's SetCarrierPortForTest, Task 13; iphlpapi.lib for np_rules) and makes and removes its own folder under
rem %TEMP%. About 6 s when green (one start waits its 4 s bound).
setlocal
if "%REXSDK_DIR%"=="" set "REXSDK_DIR=%~dp0..\..\..\sdk-ro"
if not defined DOA4_VSDEVCMD set "DOA4_VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"
call "%DOA4_VSDEVCMD%" -arch=amd64 -host_arch=amd64 >nul 2>&1
if not defined DOA4_LLVM_BIN set "DOA4_LLVM_BIN=C:\Program Files\LLVM\bin"
set "PATH=%DOA4_LLVM_BIN%;%PATH%"
set "OUT=%TEMP%\doa4_rpo_live_start_test"
if not exist "%OUT%" mkdir "%OUT%"
if exist "%OUT%\rpo_live_start_host_test.exe" del "%OUT%\rpo_live_start_host_test.exe"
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
rem Task 13: the room carrier's transport (np_transport, np_wire, np_rules) compiled apart with the transport runner's
rem flags; the carrier itself (rpo_carrier.cpp, rpo_ping.cpp) with the rest
set "N=%~dp0..\..\src\net"
clang-cl /nologo /std:c++20 /EHsc /O2 /D_MSVC_STL_HARDENING=1 /D_WIN32_WINNT=0x0A00 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /c "%N%\np_transport.cpp" "%N%\np_wire.cpp" "%N%\np_rules.cpp" /Fo"%OUT%\\"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
rem Task 16a: rpo_live.cpp also calls rpo_stats.cpp (with rp_stats.cpp) and rpo_unsent.cpp (xxHash header only)
clang-cl /nologo /std:c++latest /EHsc /O2 /D_MSVC_STL_HARDENING=1 /DMINIZ_NO_STDIO /DMINIZ_NO_ARCHIVE_WRITING_APIS /DMINIZ_NO_TIME /I"%~dp0..\..\src" /I"%REXSDK_DIR%\include" /I"%REXSDK_DIR%\thirdparty\xxHash" /I"%MONO%" /I"%MINIZ%" "%~dp0rpo_live_start_host_test.cpp" "%~dp0..\..\src\retail\rpo_live.cpp" "%~dp0..\..\src\retail\rpo_friends.cpp" "%~dp0..\..\src\retail\rpo_economy.cpp" "%~dp0..\..\src\retail\rpo_promos.cpp" "%~dp0..\..\src\retail\rpo_catalog.cpp" "%~dp0..\..\src\retail\rpo_costume_gate.cpp" "%~dp0..\..\src\retail\rpo_stats.cpp" "%~dp0..\..\src\retail\rp_stats.cpp" "%~dp0..\..\src\retail\rpo_unsent.cpp" "%~dp0..\..\src\retail\rpo_carrier.cpp" "%~dp0..\..\src\retail\rpo_desync.cpp" "%~dp0..\..\src\retail\rpo_conn_type.cpp" "%~dp0..\..\src\retail\rpo_conn_type_win.cpp" "%~dp0..\..\src\retail\rpo_max_ping.cpp" "%~dp0..\..\src\retail\rpo_match.cpp" "%~dp0..\..\src\retail\rpo_paths.cpp" "%~dp0..\..\src\retail\rpo_ping.cpp" "%~dp0..\..\src\retail\rpo_client.cpp" "%~dp0..\..\src\retail\rpo_wire.cpp" "%~dp0..\..\src\retail\rpo_crypto.cpp" "%~dp0..\..\src\retail\rpo_identity.cpp" "%~dp0..\..\src\retail\rpo_addr.cpp" "%~dp0..\..\src\retail\rp_switch.cpp" "%~dp0..\..\src\retail\rp_answers.cpp" "%~dp0..\..\src\retail\rpo_net.cpp" "%~dp0..\..\src\retail\rp_async.cpp" "%~dp0..\..\src\retail\rp_session.cpp" "%~dp0..\..\src\retail\rp_rules.cpp" "%OUT%\np_transport.obj" "%OUT%\np_wire.obj" "%OUT%\np_rules.obj" "%OUT%\monocypher.obj" "%OUT%\monocypher-ed25519.obj" "%OUT%\miniz.obj" ws2_32.lib iphlpapi.lib bcrypt.lib /Fo"%OUT%\\" /Fe"%OUT%\rpo_live_start_host_test.exe"
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
"%OUT%\rpo_live_start_host_test.exe"
