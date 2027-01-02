#!/bin/bash
# Clean GitHub-hosted Apple Silicon builder. Generated sources must have
# already been supplied through an authorized pinned checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ "$(uname -m)" == arm64 ]]
test -f generated/default/sources.cmake

export HOMEBREW_NO_AUTO_UPDATE=1
brew install cmake ninja
xcodebuild -version
clang++ --version
df -h .
sdk="$PWD/out/sdk-source"
mkdir -p "$sdk"
checkout_pin() {
    local url="$1" rev="$2" dir="$3"
    [[ "$rev" =~ ^[a-f0-9]{40}$ ]]
    git init "$dir"
    git -C "$dir" remote add origin "$url"
    git -C "$dir" fetch --depth 1 origin "$rev"
    git -C "$dir" checkout --detach FETCH_HEAD
    [[ "$(git -C "$dir" rev-parse HEAD)" == "$rev" ]]
}
checkout_pin "$(sed -n 's/^repo=//p' netplay_sdk.txt | tr -d '[:space:]')" "$(sed -n 's/^commit=//p' netplay_sdk.txt | tr -d '[:space:]')" "$sdk/rexglue-sdk"
git -C "$sdk/rexglue-sdk" submodule update --init --recursive --depth 1
git -C "$sdk/rexglue-sdk" apply "$PWD/patches/rexglue-b6fa242d-macos-native-compat.patch"

# The pinned upstream SDK requires the Vulkan SDK for its optional Xenos
# fallback and shader toolchain. The packaged native renderer uses SDL_GPU
# Metal and does not link the Vulkan loader or a shader-converter dylib.
if [[ -z "${VULKAN_SDK:-}" ]]; then
    version=1.4.363.1
    vulkan_root="$HOME/VulkanSDK/$version"
    if [[ ! -f "$vulkan_root/setup-env.sh" ]]; then
        tmp=$(mktemp -d)
        trap 'rm -rf "$tmp"' EXIT
        curl -fsSL -o "$tmp/vulkan_sdk.zip" "https://sdk.lunarg.com/sdk/download/$version/mac/vulkan_sdk.zip"
        unzip -q "$tmp/vulkan_sdk.zip" -d "$tmp"
        installer=$(find "$tmp" -maxdepth 1 -name 'vulkansdk-*.app' -print -quit)
        [[ -n "$installer" ]]
        app=$(basename "$installer" .app)
        sudo "$installer/Contents/MacOS/$app" --root "$vulkan_root" --accept-licenses --default-answer --confirm-command install com.lunarg.vulkan.vma copy_only=1
    fi
    source "$vulkan_root/setup-env.sh"
fi

# Pass the official release identity defines so macOS matches Windows/Linux cross-play build IDs.
sdk_commit="$(sed -n 's/^commit=//p' netplay_sdk.txt | tr -d '[:space:]')"
cmake_release_args=(
    -DDOA4_RELEASE_REPO="${GITHUB_REPOSITORY:-Dwreckgg/doa4-online}"
    -DDOA4_RELEASE_CHANNEL=alpha
    -DDOA4_RPO_RELEASE=ON
    -DDOA4_RPO_TEST_BUILD=OFF
)
if [[ -n "${DOA4_RELEASE_TAG:-}" ]]; then
    cmake_release_args+=(-DDOA4_RELEASE_TAG="$DOA4_RELEASE_TAG")
fi
if [[ -n "${GITHUB_SHA:-}" ]]; then
    cmake_release_args+=(-DDOA4_RELEASE_PORT_COMMIT="$GITHUB_SHA")
fi
if [[ -n "$sdk_commit" ]]; then
    cmake_release_args+=(-DDOA4_RELEASE_SDK_COMMIT="$sdk_commit")
fi
cmake --preset mac-arm64-metal "${cmake_release_args[@]}"
cmake --build --preset mac-arm64-metal --target doa4_spirv_compiler_test dead_or_alive_4 -j 2
out/build/mac-arm64-metal/doa4_spirv_compiler_test
