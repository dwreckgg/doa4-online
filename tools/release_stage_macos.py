#!/usr/bin/env python3
"""Create a clean Apple Silicon release archive from an existing Metal build.

Only the executable, runtime libraries, launcher, and notices are staged.
Never include a player's game files, settings, saves, generated sources or logs.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TAG = re.compile(r"(?:macos-)?alpha-v[0-9]+\.[0-9]+\.[0-9]+(?:-mac[0-9]+)?")
COMMIT = re.compile(r"[0-9a-f]{40}")
REQUIRED = {
    "libSDL3.0.dylib",
    "librexapp.dylib", "librexbase.dylib", "librexgpu.dylib",
    "librexgpu-xenos-null.dylib", "librexui-sdl3.dylib",
    "librexhid-sdl3.dylib", "librexapu-sdl3.dylib",
}


def run(*args):
    return subprocess.check_output(args, text=True).strip()


def copy_file(source, destination):
    if not source.is_file():
        raise ValueError(f"Required release file missing: {source}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def normalize_bundled_install_name(binary):
    """Relocate a copied dylib's own LC_ID_DYLIB, not its dependencies.

    Some vendor or locally built libraries identify themselves by an
    absolute path. otool -L includes that install ID as its first row,
    even though it is not a load dependency. Set a portable ID on the
    staged copy and re-sign it after modifying the Mach-O load command.
    """
    lines = run("otool", "-arch", "arm64", "-D", str(binary)).splitlines()
    if len(lines) != 2:
        raise ValueError(f"Unexpected install-name listing for {binary.name}: {lines}")
    install_id = lines[1].strip()
    if install_id.startswith(("@rpath/", "@loader_path/", "@executable_path/")):
        return
    if not install_id.startswith("/") or Path(install_id).name != binary.name:
        raise ValueError(f"Unexpected install ID in {binary.name}: {install_id}")
    subprocess.check_call(["install_name_tool", "-id", "@rpath/" + binary.name, str(binary)])
    subprocess.check_call(["codesign", "--force", "--sign", "-", str(binary)])
    subprocess.check_call(["codesign", "--verify", "--strict", str(binary)])


def runtime_search_paths(binary):
    listing = run("otool", "-arch", "arm64", "-l", str(binary))
    return [p.strip('"') for p in re.findall(
        r"cmd LC_RPATH\s+cmdsize \d+\s+path (.+?) \(offset \d+\)", listing)]


def relocate_sdk_search_paths(binary):
    # ReXGlue's build-tree rpaths refer to the SDK and tools on the runner.
    # All their runtime dependencies are copied alongside the executable.
    # Do not modify the Apple converter's own vendor-supplied search paths.
    if not (binary.name.startswith("librex") or binary.name == "libdxilconv.dylib"):
        return
    paths = runtime_search_paths(binary)
    absolute = [p for p in paths if p.startswith("/") and
                not p.startswith(("/usr/lib/", "/System/Library/"))]
    if not absolute:
        return
    edits = []
    if "@loader_path" not in paths:
        edits.extend(("-rpath", absolute.pop(0), "@loader_path"))
    for path in absolute:
        edits.extend(("-delete_rpath", path))
    subprocess.check_call(["install_name_tool", *edits, str(binary)])
    subprocess.check_call(["codesign", "--force", "--sign", "-", str(binary)])
    subprocess.check_call(["codesign", "--verify", "--strict", str(binary)])


def resolve_loader_path(path, binary, runtime):
    for token, directory in (("@loader_path", binary.parent),
                             ("@executable_path", runtime)):
        if path == token:
            return directory
        if path.startswith(token + "/"):
            return directory / path[len(token) + 1:]
    return None


def verify_dependencies(binary, runtime, executable_rpaths):
    lines = run("otool", "-arch", "arm64", "-L", str(binary)).splitlines()[1:]
    if binary.suffix == ".dylib":
        # The first row is this dylib's own install ID, not a load command.
        lines = lines[1:]
    own_rpaths = runtime_search_paths(binary)
    directories = [resolve_loader_path(p, binary, runtime) for p in own_rpaths]
    directories += [resolve_loader_path(p, runtime / "dead_or_alive_4", runtime)
                    for p in executable_rpaths]
    for line in lines:
        dep = line.strip().split(" (compatibility", 1)[0]
        if dep.startswith(("/usr/lib/", "/System/Library/")):
            continue
        direct = resolve_loader_path(dep, binary, runtime)
        candidates = [direct] if direct is not None else []
        if dep.startswith("@rpath/"):
            candidates += [d / dep[len("@rpath/"):] for d in directories if d is not None]
        if not any(p.resolve().is_relative_to(runtime.resolve()) and p.is_file()
                   for p in candidates):
            raise ValueError(f"Unbundled dependency in {binary.name}: {dep}")


def stage(build, out, tag, port_commit, sdk_commit):
    if not TAG.fullmatch(tag) or not all(COMMIT.fullmatch(v) for v in (port_commit, sdk_commit)):
        raise ValueError("Invalid release tag or commit")
    if out.exists() and (not out.is_dir() or any(out.iterdir())):
        raise ValueError(f"Output must be an empty directory: {out}")
    sdk = ROOT / "out/sdk-source/rexglue-sdk"
    # An incremental build may contain old Xenos Vulkan/Metal modules.
    # The SDL_GPU native renderer uses the null Xenos driver instead.
    libs = {p.name: p for p in build.glob("*.dylib")
            if p.is_file() and not p.name.startswith(("librexgpu-xenos-vulkan", "librexgpu-xenos-metal"))
            and (p.name.startswith("librex") or p.name in REQUIRED or p.name == "libTracyClient.dylib")}
    if REQUIRED - libs.keys():
        raise ValueError("Missing runtime libraries: " + ", ".join(sorted(REQUIRED - libs.keys())))
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp) / f"DOA4-{tag}-macOS-arm64"
        runtime = base / "out/build/mac-arm64-metal"
        copy_file(build / "dead_or_alive_4", runtime / "dead_or_alive_4")
        for name, src in sorted(libs.items()):
            copy_file(src, runtime / name)
        copy_file(ROOT / "tools/run_macos.sh", base / "tools/run_macos.sh")
        copy_file(ROOT / "Play DOA4 macOS.command", base / "Play DOA4 macOS.command")
        copy_file(ROOT / "LICENSE", base / "LICENSE")
        copy_file(ROOT / "THIRD_PARTY_NOTICES.md", base / "THIRD_PARTY_NOTICES.md")
        notices = base / "licenses"
        copy_file(sdk / "LICENSE", notices / "ReXGlue/LICENSE")
        # Keep SDK attributions alongside distributed libraries.
        shutil.copytree(sdk / "docs/licenses", notices / "ReXGlue/third-party", dirs_exist_ok=True)
        for src in sorted((sdk / "thirdparty").iterdir()):
            if src.is_dir():
                for p in sorted(src.iterdir()):
                    if p.is_file() and p.name.upper().startswith(("LICENSE", "COPYING", "NOTICE")):
                        copy_file(p, notices / "ReXGlue" / src.name / p.name)
        # Verify architecture and dependencies before archiving. Use the
        # portable install IDs on copied libraries; continue rejecting any
        # real unbundled dependency from the host.
        binaries = [runtime / "dead_or_alive_4", *sorted(runtime.rglob("*.dylib"))]
        executable_rpaths = runtime_search_paths(runtime / "dead_or_alive_4")
        for binary in binaries:
            if "arm64" not in run("lipo", "-archs", str(binary)).split():
                raise ValueError(f"Not an Apple Silicon binary: {binary.name}")
            if binary.suffix == ".dylib":
                normalize_bundled_install_name(binary)
                relocate_sdk_search_paths(binary)
            verify_dependencies(binary, runtime, executable_rpaths)
        (base / "README.txt").write_text(
            f"DOA4 Online {tag} (Apple Silicon / native Metal only)\n"
            f"Port commit: {port_commit}\nSDK commit: {sdk_commit}\n\n"
            "Extract the archive and open Play DOA4 macOS.command, or run ./tools/run_macos.sh.\n"
            "On first launch provide your own matching extracted DOA4 (Rev 1) game files.\n"
            "No game data, personal saves, keys, or generated source files are included.\n"
            "This is an experimental Apple Silicon (native Metal) release for DOA4 Online.\n"
            "Online cross-play and rollback on macOS are still experimental. Manual release updates only.\n"
            "Requires macOS 26 or later. Uses the SDL_GPU Metal backend.\n"
            "This archive is not notarized; macOS may ask you to approve opening it.\n",
            encoding="utf-8")
        for script in (base / "Play DOA4 macOS.command", base / "tools/run_macos.sh"):
            os.chmod(script, 0o755)
        out.mkdir(parents=True, exist_ok=True)
        archive = out / (base.name + ".tar.gz")
        with tarfile.open(archive, "w:gz") as tf:
            tf.add(base, arcname=base.name)
        (out / "SHA256SUMS-macos.txt").write_text(f"{sha(archive)}  {archive.name}\n")
        print(archive)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--build", type=Path, default=ROOT / "out/build/mac-arm64-metal")
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--tag", required=True)
    p.add_argument("--port-commit", required=True)
    p.add_argument("--sdk-commit", required=True)
    a = p.parse_args()
    stage(a.build, a.out, a.tag, a.port_commit, a.sdk_commit)
