#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
sdk="${REXSDK_DIR:-$PWD/out/sdk-source/rexglue-sdk}"
build="${DOA4_MAC_BUILD_DIR:-$PWD/out/build/mac-arm64-metal}"
mkdir -p out/macos-check
clang++ -std=c++23 -O2 -DREX_PHYSICAL_OFFSET_IN_CODE=1 -I"$sdk/include" \
  -I"$build/rexglue-sdk/include" -I"$sdk/thirdparty" -I"$sdk/thirdparty/simde" \
  tests/macos/repeated_write_watch.cpp -L"$build" -Wl,-rpath,"$build" \
  -lrexppc -lrexbase -o out/macos-check/repeated_write_watch
exec out/macos-check/repeated_write_watch "$@"
