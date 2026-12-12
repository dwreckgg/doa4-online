"""Stages a Linux x86-64 netplay release's assets: DOA4-<tag>-Linux-x64.tar.gz and SHA256SUMS-linux.txt.

  python3 -I tools/release_stage_linux.py --build <out/build/linux-amd64-release> --out <staging-linux>
      --tag <alpha-vX.Y.Z> --port-commit <sha> --sdk-commit <sha> [--changelog <path>] [--extra <name>]

<staging-linux> then holds exactly two files (so nothing collides with Windows' loose SHA256SUMS.txt or
THIRD_PARTY_NOTICES.md when both staging folders are uploaded to the same GitHub release):
  DOA4-<tag>-Linux-x64.tar.gz   dead_or_alive_4 (0755), all librex*.so*, libSDL3.so*, libTracyClient.so*
                                beside it (preserving valid intra-dir SONAME symlinks), SHA256SUMS.txt
                                (hashing dead_or_alive_4 and each regular .so), THIRD_PARTY_NOTICES.md,
                                and README-netplay.txt (Linux instructions + the tag's CHANGELOG.md section)
  SHA256SUMS-linux.txt          "<sha256 lower hex>  DOA4-<tag>-Linux-x64.tar.gz\n"
"""
import argparse
import io
import os
import sys
import tarfile

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import changelog_section  # noqa: E402
import release_stage  # noqa: E402

BINARY = "dead_or_alive_4"
BINARIES = (BINARY,)
REQUIRED_LIB = "librexapp.so"
LIB_PREFIXES = ("librex", "libSDL3", "libTracyClient", "libc++", "libunwind")
INNER_SUMS = "SHA256SUMS.txt"
OUTER_SUMS = "SHA256SUMS-linux.txt"
README = release_stage.README
NOTICES = release_stage.NOTICES
REPO = release_stage.REPO

Refused = release_stage.Refused


def is_runtime_lib(name):
    return ".so" in name and any(name.startswith(p) for p in LIB_PREFIXES)


def validate_symlink_target(build_dir, link_name, target):
    """Ensure a .so symlink stays in the same top-level build_dir and points to an existing bundled runtime lib."""
    if os.path.isabs(target):
        raise Refused(f"{link_name}: symlink target {target!r} escapes {build_dir} (absolute path)")
    build_real = os.path.realpath(build_dir)
    joined = os.path.normpath(os.path.join(build_real, target))
    if os.path.commonpath([build_real, joined]) != build_real:
        raise Refused(f"{link_name}: symlink target {target!r} points outside {build_dir}")
    resolved = os.path.realpath(joined)
    if os.path.commonpath([build_real, resolved]) != build_real:
        raise Refused(f"{link_name}: symlink target {target!r} resolves outside {build_dir}")
    if not os.path.isfile(resolved):
        raise Refused(f"{link_name}: broken symlink target {target!r} (missing in {build_dir})")
    if os.path.dirname(resolved) != build_real:
        raise Refused(f"{link_name}: symlink target {target!r} must be in the same folder as {link_name} (no subdirectory)")
    if not is_runtime_lib(os.path.basename(resolved)):
        raise Refused(f"{link_name}: symlink target {target!r} is not a bundled runtime library")
    return target


def discover_runtime_libs(build_dir):
    """Return sorted list of (name, is_symlink, link_target_or_none) for runtime .so files beside the binary."""
    if not os.path.isdir(build_dir):
        raise Refused(f"{build_dir}: build folder not found")
    libs = []
    for entry in os.scandir(build_dir):
        name = entry.name
        if entry.is_dir(follow_symlinks=False):
            continue
        if not is_runtime_lib(name):
            continue
        if entry.is_symlink():
            target = os.readlink(entry.path)
            validate_symlink_target(build_dir, name, target)
            libs.append((name, True, target))
        elif entry.is_file(follow_symlinks=False):
            libs.append((name, False, None))
    libs.sort(key=lambda item: (item[0].lower(), item[0]))
    return libs


def readme_text(tag, port_commit, sdk_commit, changes):
    lines = [
        f"Dead or Alive 4 Online {tag} (Linux x86-64)",
        f"Built from the port commit {port_commit} with the SDK commit {sdk_commit} (LLVM 23.1.4).",
        "",
        f"What's new in {release_stage.TAG.fullmatch(tag).group(1)}:",
        "",
        *changes.rstrip("\n").split("\n"),
        "",
        "Extract this archive into a folder and run ./dead_or_alive_4 (keep all .so libraries beside it).",
        "There is no game data in this release: on the first start the game asks for your own",
        "Dead or Alive 4 (USA, Europe) (Rev 1) disc image or extracted folder.",
        "SHA256SUMS.txt holds the SHA-256 of dead_or_alive_4 and the bundled runtime libraries.",
        "",
        "Cross-play: this official release shares its build identity with the matching Windows release,",
        "so Linux and Windows players can play together in both DOA ONLINE and Direct Netplay.",
        "",
        "Needs Linux x86-64 (Ubuntu 22.04+ / Debian 12+ / SteamOS / Fedora / Arch, glibc 2.35+),",
        "a CPU with SSE4.2 and at least two cores, and a Vulkan-capable GPU driver.",
        "Online play: DOA ONLINE from the title menu, or Esc menu -> Online tab (Host / Join).",
    ]
    return "\n".join(lines) + "\n"


def check_args(a):
    if not release_stage.TAG.fullmatch(a.tag or ""):
        raise Refused(f"--tag {a.tag!r}: not <channel>-v<major>.<minor>.<patch> (for example alpha-v0.3.0)")
    for opt, value in (("--port-commit", a.port_commit), ("--sdk-commit", a.sdk_commit)):
        if not release_stage.COMMIT.fullmatch(value or ""):
            raise Refused(f"{opt} {value!r}: not a commit id (7 to 40 lower-case hex digits)")
    version = release_stage.TAG.fullmatch(a.tag).group(1)
    if not os.path.isfile(a.changelog):
        raise Refused(f"{a.changelog}: not found, so there is no section for {version}")
    with open(a.changelog, encoding="utf-8-sig") as f:
        try:
            a.changes = changelog_section.section(f.read(), version)
        except changelog_section.NoSection as e:
            raise Refused(f"{a.changelog}: {e}: add the release's notes first")
    if a.extra is not None:
        problem = release_stage.name_problem(a.extra)
        if problem:
            raise Refused(problem)
        if a.extra not in BINARIES and not is_runtime_lib(a.extra):
            raise Refused(f"{a.extra}: not an allowed Linux release file")
    for bin_name in BINARIES:
        bin_path = os.path.join(a.build, bin_name)
        if not os.path.isfile(bin_path) or os.path.islink(bin_path):
            raise Refused(f"{bin_name}: missing in {a.build}")
        if release_stage.holds_marker(bin_path, release_stage.TEST_BUILD_MARKER):
            raise Refused(f"{bin_name}: the two-PC test build (it holds the DOA4_RPO_TEST_BUILD marker): a release never carries it")
        if not release_stage.holds_marker(bin_path, release_stage.RELEASE_MARKER):
            raise Refused(f"{bin_name}: not the release build (it lacks the DOA4_RPO_RELEASE marker, src/retail/rpo_config.h "
                          "kReleaseMarker): a release carries only the binary configured with -DDOA4_RPO_RELEASE=ON")
    a.libs = discover_runtime_libs(a.build)
    lib_names = {name for name, _, _ in a.libs}
    if REQUIRED_LIB not in lib_names:
        raise Refused(f"{REQUIRED_LIB}: missing in {a.build}")
    if not os.path.isfile(os.path.join(REPO, NOTICES)):
        raise Refused(f"{NOTICES}: missing in {REPO}")
    if os.path.exists(a.out) and (not os.path.isdir(a.out) or os.listdir(a.out)):
        raise Refused(f"{a.out}: the staging folder is not empty")


def _add_bytes(tf, name, data, mode=0o644):
    ti = tarfile.TarInfo(name=name)
    ti.size = len(data)
    ti.mode = mode
    ti.mtime = 0
    tf.addfile(ti, io.BytesIO(data))


def _add_file(tf, src_path, arcname, mode):
    with open(src_path, "rb") as f:
        data = f.read()
    _add_bytes(tf, arcname, data, mode=mode)


def stage(a):
    os.makedirs(a.out, exist_ok=True)
    regular_libs = [name for name, is_sym, _ in a.libs if not is_sym]
    inner_sums = "".join(
        f"{release_stage.sha256(os.path.join(a.build, name))}  {name}\n"
        for name in list(BINARIES) + regular_libs
    )
    tar_name = f"DOA4-{a.tag}-Linux-x64.tar.gz"
    tar_path = os.path.join(a.out, tar_name)
    with tarfile.open(tar_path, "w:gz") as tf:
        for bin_name in BINARIES:
            _add_file(tf, os.path.join(a.build, bin_name), bin_name, mode=0o755)
        for name, is_sym, target in a.libs:
            if is_sym:
                ti = tarfile.TarInfo(name=name)
                ti.type = tarfile.SYMTYPE
                ti.linkname = target
                ti.mode = 0o777
                ti.mtime = 0
                tf.addfile(ti)
            else:
                _add_file(tf, os.path.join(a.build, name), name, mode=0o755)
        _add_bytes(tf, INNER_SUMS, inner_sums.encode("ascii"), mode=0o644)
        _add_file(tf, os.path.join(REPO, NOTICES), NOTICES, mode=0o644)
        _add_bytes(tf, README, readme_text(a.tag, a.port_commit, a.sdk_commit, a.changes).encode("utf-8"), mode=0o644)
    outer_sums = f"{release_stage.sha256(tar_path)}  {tar_name}\n"
    with open(os.path.join(a.out, OUTER_SUMS), "w", encoding="ascii", newline="\n") as f:
        f.write(outer_sums)
    expected = {tar_name, OUTER_SUMS}
    got = set(os.listdir(a.out))
    if got != expected:
        raise Refused(f"{a.out}: holds {sorted(got)}, expected {sorted(expected)}")
    for name in sorted(got):
        print(f"staged {name}  {os.path.getsize(os.path.join(a.out, name))} bytes")


def main(argv=None):
    ap = argparse.ArgumentParser(description="Stages a Linux x86-64 netplay release's assets.")
    ap.add_argument("--build", required=True, help="the build folder (out/build/linux-amd64-release)")
    ap.add_argument("--out", required=True, help="the staging folder (new or empty)")
    ap.add_argument("--tag", required=True)
    ap.add_argument("--port-commit", required=True)
    ap.add_argument("--sdk-commit", required=True)
    ap.add_argument("--changelog", default=changelog_section.DEFAULT)
    ap.add_argument("--extra", help="tests only: one more name to exercise refusal rules")
    a = ap.parse_args(argv)
    try:
        check_args(a)
        stage(a)
    except Refused as e:
        print(f"release_stage_linux: refused: {e}")
        return 1
    print(f"release_stage_linux: {a.tag} staged in {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
