# macOS ARM64 native renderer (0.4.53+)

The Apple Silicon build now uses the upstream `doa4_native` SDL_GPU Metal renderer
and requires macOS 26 or later (Apple libc++ floating-point charconv support).
Windows and Linux presets are unchanged. No DXIL or Metal Shader Converter
runtime is needed by this renderer.

## Build

Install Git, Python 3, CMake, Ninja, Xcode 26+ and the Vulkan SDK (including
Vulkan Memory Allocator) required by the pinned SDK. The release workflow uses
Vulkan SDK 1.4.363.1. Initialize its environment in the shell before
configuring CMake (adjust the path to your installation):

```sh
source "$HOME/VulkanSDK/1.4.363.1/setup-env.sh"
```

From a fresh checkout of this repository, run the following from the project
root. The SDK location matches the `mac-arm64-metal` preset:

```sh
repo=$(sed -n 's/^repo=//p' netplay_sdk.txt)
commit=$(sed -n 's/^commit=//p' netplay_sdk.txt)
mkdir -p out/sdk-source
git clone --filter=blob:none "$repo" out/sdk-source/rexglue-sdk
git -C out/sdk-source/rexglue-sdk checkout "$commit"
git -C out/sdk-source/rexglue-sdk submodule update --init --recursive
```

The generated game sources are not tracked in this repository. If you have
authorized access to the private generated-source repository, fetch the exact
commit in `generated_pin.txt`:

```sh
python3 -I tools/fetch_generated.py
```

Otherwise, regenerate from your own matching Rev 1 game files as shown below.
Apply the compatibility patch once to the pinned SDK before building it:

```sh
git -C out/sdk-source/rexglue-sdk apply "$PWD/patches/rexglue-b6fa242d-macos-native-compat.patch"
```

If you did not fetch the generated sources, extract the disc you own into
`../xex/DOA4` (see [BUILDING.md sections 1 and 5](BUILDING.md#5-the-game-files)).
The manifest always reads `../xex/DOA4`, so existing matching extracted files
must be moved or symlinked there. If that path is absent, choose one of the two
methods below (do not run both):

```sh
# Extract from your own disc image:
python3 tools/xdvdfs_extract.py "/path/to/DOA4.iso" ../xex/DOA4

# OR symlink an existing extracted game folder:
mkdir -p ../xex
ln -s "/absolute/path/to/extracted/DOA4" ../xex/DOA4
```

Verify the SHA-1 of the executable before generating code:

```sh
shasum ../xex/DOA4/default.xex
# Expected: af8011945037b37c98fb8a78d5a4e844dd56c33f
```

Build the standalone SDK code generator first; the game itself cannot be
configured until its generated sources exist. Select the Vulkan loader dylib
explicitly so SDK install rules do not mistake the framework for a file:

```sh
cmake -S out/sdk-source/rexglue-sdk -B out/build/mac-codegen -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=26.0 -DREXGLUE_BUILD_TESTS=OFF \
  -DVulkan_LIBRARY="$VULKAN_SDK/lib/libvulkan.dylib"
cmake --build out/build/mac-codegen --target rexglue
out/sdk-source/rexglue-sdk/out/mac-arm64/rexglue codegen dead_or_alive_4_manifest.toml
```

With either source preparation method, configure and build from the project root:

```sh
test -f generated/default/sources.cmake
cmake --preset mac-arm64-metal
cmake --build --preset mac-arm64-metal --target doa4_spirv_compiler_test dead_or_alive_4
out/build/mac-arm64-metal/doa4_spirv_compiler_test
./tools/run_macos.sh
```

The Vulkan SDK is a build dependency; the native SDL Metal-only release does
not distribute the Vulkan loader or shader converter.

The `mac-arm64-metal` preset includes rollback and the built-in online server
configuration. To run offline, use `./tools/run_macos.sh --offline`.
The `mac-arm64-release` preset (with explicit `REXSDK_DIR`) remains available
for offline native renderer verification.

The release workflow stages only the executable and required native runtime
libraries, verifies Mach-O architecture, bundled dependencies, and archive
checksums. It does not include generated game code, game files or user data.

## Regression tests

Run the shader compiler test above and the standalone repeated Darwin write-watch
test:

```sh
bash tests/macos/run_repeated_write_watch.sh 512
```

The previous Mac renderer notes in [MACOS_METAL.md](MACOS_METAL.md) describe the
older ReXGlue Metal translation backend, not the new SDL_GPU renderer.
