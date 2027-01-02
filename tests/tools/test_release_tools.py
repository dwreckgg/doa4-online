"""Tests for the netplay release tools: tools/release_stage.py (the release's assets) and tools/run_host_tests.py (the host
tests as CI runs them). Synthetic folders only (no build, no game).

  py -3 -I tests/tools/test_release_tools.py
"""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import traceback
import unicodedata
import zipfile
import zlib

sys.dont_write_bytecode = True  # load() must not leave tools/__pycache__ in the tree

if os.name == "nt":
    # The fake runners are batch files: give every process started here a console without a window.
    _Popen = subprocess.Popen

    class _QuietPopen(_Popen):
        def __init__(self, *args, **kwargs):
            kwargs["creationflags"] = kwargs.get("creationflags", 0) | subprocess.CREATE_NO_WINDOW
            super().__init__(*args, **kwargs)

    subprocess.Popen = _QuietPopen

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))
TOOLS = os.path.join(REPO, "tools")
HOST = os.path.join(REPO, "tests", "host")
STAGE = os.path.join(TOOLS, "release_stage.py")
STAGE_LINUX = os.path.join(TOOLS, "release_stage_linux.py")
SECTION = os.path.join(TOOLS, "changelog_section.py")
RUN_HOST = os.path.join(TOOLS, "run_host_tests.py")
GAME_FILES = [
    "dead_or_alive_4.exe",
    "SDL3.dll",
    "TracyClient.dll",
    "rexapp.dll",
    "rexapu-sdl3.dll",
    "rexapu.dll",
    "rexbase.dll",
    "rexfilesystem.dll",
    "rexgpu-xenos-d3d12.dll",
    "rexgpu-xenos-null.dll",
    "rexgpu-xenos-vulkan.dll",
    "rexgpu.dll",
    "rexhid-sdl3.dll",
    "rexhid-xinput.dll",
    "rexhid.dll",
    "rexkernel.dll",
    "rexppc.dll",
    "rexui-sdl3.dll",
    "rexui.dll",
    "rexxam.dll",
    "rexxbdm.dll",
]
PORT = "0123456789abcdef0123456789abcdef01234567"
SDK = "b643ea14b38f8475382840a5eb360b0d4090ae5e"
TAG = "alpha-v0.3.0"
ZIP = "DOA4-alpha-v0.3.0-Windows-x64.zip"  # issue #27: RecompLauncher picks the release file by "Windows" + "x64"
NOTICES = "THIRD_PARTY_NOTICES.md"
RL_JSON = "recomplauncher.json"
# The top-level `properties` of RecompLauncher's schema (docs/recomplauncher.schema.json at elripalda/RecompLauncher
# ba3954c, saved in notes/plans/2026-11-28-doa4-recomplauncher/, plus `handles_discord_presence` from PR #75), copied by
# hand: the schema has additionalProperties false.
RL_SCHEMA_KEYS = frozenset(("inputs", "$schema", "format", "name", "repo", "game", "start", "prepare", "config", "folders",
                            "exit_codes", "settings", "groups", "saves", "games", "looks", "mods", "actions", "system",
                            "handles_discord_presence"))
# RL39 M4b: one level down, the `properties` of `start` and of the items of `inputs`, `config` and `settings` (each has
# additionalProperties false in the same saved schema), copied by hand.
RL_SCHEMA_NESTED = {
    "start": frozenset(("program", "args", "env")),
    "inputs": frozenset(("id", "label", "name", "role", "formats", "check", "contains", "destination", "dumps", "extract",
                         "into", "optional", "sha256", "shared")),
    "config": frozenset(("id", "format", "file", "always", "ensure", "game_path", "new")),
    "settings": frozenset(("id", "label", "help", "group", "advanced", "args", "bindings", "choices", "defaults", "in",
                           "slider", "when")),
}
checks = 0
failures = 0


def check(cond, what):
    global checks, failures
    checks += 1
    if not cond:
        failures += 1
        print("FAIL", what)


def load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(TOOLS, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def run(script, *args, env=None):
    p = subprocess.run([sys.executable, "-I", script, *args], capture_output=True, text=True, encoding="utf-8",
                       errors="replace", env=env)
    return p.returncode, p.stdout + p.stderr


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def read(path):
    with open(path, "rb") as f:
        return f.read()


_STAGE_RELEASE_MARKER = []


def stage_release_marker():
    """release_stage.py's RELEASE_MARKER (release plan Task 2: the bytes the release build's exe holds), loaded once;
    None when the tool has none."""
    if not _STAGE_RELEASE_MARKER:
        _STAGE_RELEASE_MARKER.append(getattr(load("release_stage"), "RELEASE_MARKER", None))
    return _STAGE_RELEASE_MARKER[0]


# Three different contents and sizes (one past 64 KiB, one empty), so a SHA256SUMS line that hashes the wrong file, or
# hashes one file for every name, gives a different line. The exe is the release build's (release plan Task 2: it ends
# with release_stage.RELEASE_MARKER, after the same first 300,001 bytes as before), so it stages.
def contents():
    out = {
        "dead_or_alive_4.exe": bytes((i * 7 + (i >> 8) * 13) % 256 for i in range(300_001)) + (stage_release_marker() or b""),
        "TracyClient.dll": b"",
    }
    for idx, name in enumerate(GAME_FILES):
        if name not in out:
            out[name] = f"{name} stand-in {idx}\n".encode("ascii") * (10 + idx)
    return {name: out[name] for name in GAME_FILES}


def make_build(root, skip=None, decoys=True):
    build = os.path.join(root, "build")
    for name, data in contents().items():
        if name != skip:
            write(os.path.join(build, name), data)
    if decoys:  # game data and other build outputs beside the three: the selection is by name, so none is staged
        for name in ("default.xex", "stg.afs", "intro.sfd", "x.dat", "dead_or_alive_4.pdb", "dead_or_alive_4.lib",
                     os.path.join("movie", "intro.sfd")):
            write(os.path.join(build, name), b"decoy " + name.encode())
    return build


# A synthetic CHANGELOG.md, newest first: the staged tag's version (0.3.0) sits between a newer and an older section,
# and each body has its own '###' headings, so a cut at the wrong line, or the wrong section, gives a different text.
BODY_030 = ("### New\n- Thirty feature one.\n- Thirty feature two.\n\n### Fixed\n- Thirty fix.\n\n"
            "### Notes\n- Thirty note.\n")
CHANGELOG = ("# Changelog\n\n"
             "## 0.3.1 (2026-11-11)\n\n### New\n- Thirty-one feature.\n\n"
             "## 0.3.0 (2026-11-08)\n\n" + BODY_030 + "\n"
             "## 0.2.9 (2026-11-01)\n\n### Fixed\n- Twenty-nine fix.\n")


def stage(root, build, *extra, launcher=True, out_name="staging", tag=TAG, changelog=CHANGELOG):
    """changelog: the text of a CHANGELOG.md passed with --changelog, or None to leave the option out (the repo's file)."""
    out = os.path.join(root, out_name)
    args = ["--build", build, "--out", out, "--tag", tag, "--port-commit", PORT, "--sdk-commit", SDK]
    if changelog is not None:
        cp = os.path.join(root, "CHANGELOG_" + out_name + ".md")
        write(cp, changelog.encode("utf-8"))
        args += ["--changelog", cp]
    if launcher:
        lz = os.path.join(root, "launcher_pkg.zip")
        write(lz, b"PK launcher stand-in")
        args += ["--launcher-zip", lz]
    code, text = run(STAGE, *args, *extra)
    return code, text, out


def staged_names(out):
    return sorted(os.listdir(out)) if os.path.isdir(out) else []


# ---- release_stage.py ---------------------------------------------------------------------------------------------

def test_stage_exact_set(root):
    build = make_build(root)
    code, text, out = stage(root, build)
    check(code == 0, f"stage: exit {code}\n{text}")
    outer_sums_name = "SHA256SUMS-windows.txt"
    bridge = bool(getattr(load("release_stage"), "BRIDGE_LOOSE_ASSETS", False))
    want = sorted([ZIP, outer_sums_name, "DOA4-launcher.zip"] + (GAME_FILES + ["SHA256SUMS.txt", NOTICES] if bridge else []))
    check(staged_names(out) == want, f"stage: the staging set is exactly {want}: {staged_names(out)}")
    # Outer SHA256SUMS-windows.txt: one LF line hashing the zip
    zp = os.path.join(out, ZIP)
    outer_sums = read(os.path.join(out, outer_sums_name)) if os.path.isfile(os.path.join(out, outer_sums_name)) else b""
    want_outer = f"{hashlib.sha256(read(zp)).hexdigest()}  {ZIP}\n".encode("ascii") if os.path.isfile(zp) else b""
    check(outer_sums == want_outer and outer_sums.count(b"\n") == 1 and b"\r" not in outer_sums,
          f"stage: {outer_sums_name} hashes {ZIP}\n{outer_sums!r}\nwant\n{want_outer!r}")
    # the zip: all GAME_FILES, inner SHA256SUMS.txt, the notices, README-netplay.txt and recomplauncher.json, nothing else
    members = {}
    if os.path.isfile(zp):
        with zipfile.ZipFile(zp) as z:
            members = {i.filename: z.read(i) for i in z.infolist()}
    want_members = sorted(GAME_FILES + ["SHA256SUMS.txt", NOTICES, "README-netplay.txt", RL_JSON])
    check(sorted(members) == want_members, f"stage: zip members exactly {want_members}: {sorted(members)}")
    for name, data in contents().items():
        check(name in members and members[name] == data, f"stage: zip member {name} is a byte copy of the build's")
        if bridge:
            p = os.path.join(out, name)
            check(os.path.isfile(p) and read(p) == data, f"stage (bridge): loose {name} equals the build's")
    # Inner SHA256SUMS.txt: one line per game file, '<lower hex>  <name>', LF, in GAME_FILES order
    want_sums = "".join(f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in contents().items())
    sums = members.get("SHA256SUMS.txt", b"")
    check(sums == want_sums.encode("ascii"), f"stage: inner SHA256SUMS.txt matches hashlib\n{sums!r}\nwant\n{want_sums!r}")
    check(sums.count(b"\n") == len(GAME_FILES) and b"\r" not in sums, f"stage: inner SHA256SUMS.txt has exactly {len(GAME_FILES)} LF lines: {sums!r}")
    if bridge:
        loose_sums = read(os.path.join(out, "SHA256SUMS.txt")) if os.path.isfile(os.path.join(out, "SHA256SUMS.txt")) else b""
        check(loose_sums == sums, "stage (bridge): loose SHA256SUMS.txt matches inner SHA256SUMS.txt")
    # R4-2: the BSD notice duty: THIRD_PARTY_NOTICES.md (the repository's own file) is in the zip, byte for byte
    notices = read(os.path.join(REPO, NOTICES))
    check(len(notices) > 100, f"stage: the repository's {NOTICES} is a real file ({len(notices)} bytes)")
    check(members.get(NOTICES) == notices, f"stage: zip member {NOTICES} is the repository's file")
    if bridge:
        check(os.path.isfile(os.path.join(out, NOTICES)) and read(os.path.join(out, NOTICES)) == notices,
              f"stage (bridge): loose {NOTICES} is the repository's file")
    # the notices of the ported code (P3D-12): numpy (BSD-3), CPython (PSF-2.0) and the libm of Plan 2 (musl), each by name
    for needle in ("numpy", "Python Software Foundation", "musl"):
        check(needle in notices.decode("utf-8", "replace"), f"stage: {NOTICES} names {needle!r}")
    readme = members.get("README-netplay.txt", b"").decode("utf-8", "replace")
    # R4-1: the firewall advice (both players, Private AND Public, Alt+Tab, UPnP or forward UDP 7200) and the R1-2 line
    for needle in ("first time you host or join", "both players", "Private", "Public", "Alt+Tab", "UPnP", "UDP 7200"):
        check(needle in readme, f"stage: README-netplay.txt says {needle!r}\n{readme}")
    for needle in (TAG, PORT, SDK, "SHA256SUMS.txt", "no game data"):
        check(needle.lower() in readme.lower(), f"stage: README-netplay.txt names {needle!r}\n{readme}")
    # P3D-6 / Task 7 step 5: the build's public name first, and the optional swimsuit line (no DOAX2 data in the release)
    check(readme.startswith(f"Dead or Alive 4 Online {TAG}"), f"stage: README-netplay.txt starts with the build's name and tag: {readme[:60]!r}")
    check("USA copy of Dead or Alive Xtreme 2" in readme and "No DOAX2 data is in this release." in readme,
          f"stage: README-netplay.txt has the optional swimsuit line: {readme}")
    # Task 13: the tag's CHANGELOG section (0.3.0's whole body, CRLF like the rest of the file), under its own line;
    # NOT the newer (0.3.1) or the older (0.2.9) section, and not a '## ' heading line
    want_changes = ("What's new in 0.3.0:\r\n\r\n" + BODY_030.replace("\n", "\r\n")).encode("ascii")
    raw = members.get("README-netplay.txt", b"")
    check(want_changes in raw, f"stage: README-netplay.txt carries 0.3.0's CHANGELOG section\n{raw!r}")
    for needle in ("Thirty-one", "Twenty-nine", "## 0."):
        check(needle not in readme, f"stage: README-netplay.txt has no {needle!r} (another version's section)\n{readme}")
    check(b"\r\n" in raw and b"\n" not in raw.replace(b"\r\n", b""), f"stage: README-netplay.txt has CRLF line ends only\n{raw!r}")
    lp = os.path.join(out, "DOA4-launcher.zip")
    check(os.path.isfile(lp) and read(lp) == b"PK launcher stand-in", "stage: DOA4-launcher.zip is a copy of --launcher-zip")


def test_stage_without_launcher(root):
    build = make_build(root, decoys=False)
    code, text, out = stage(root, build, launcher=False)
    bridge = bool(getattr(load("release_stage"), "BRIDGE_LOOSE_ASSETS", False))
    want = sorted([ZIP, "SHA256SUMS-windows.txt"] + (GAME_FILES + ["SHA256SUMS.txt", NOTICES] if bridge else []))
    check(code == 0 and staged_names(out) == want, f"stage without --launcher-zip: exit {code}, {staged_names(out)}\n{text}")


def test_stage_missing_file(root):
    for name in GAME_FILES:
        sub = os.path.join(root, "m_" + name)
        build = make_build(sub, skip=name)
        code, text, out = stage(sub, build)
        check(code == 1, f"stage, {name} missing: exit {code}\n{text}")
        check(name in text and "missing" in text, f"stage, {name} missing: the message names it\n{text}")
        check(staged_names(out) == [], f"stage, {name} missing: nothing staged: {staged_names(out)}")


def test_stage_game_data_refused_by_pattern(root):
    # the pattern rule is checked before the list rule, so its own message shows (a mutant without it still exits 1,
    # through the list rule, and is caught by the message check)
    build = make_build(root)
    for i, extra in enumerate(("default.xex", "stg.afs", "STG.AFS", "intro.sfd", "x.dat")):
        if not os.path.exists(os.path.join(build, extra)):
            write(os.path.join(build, extra), b"decoy")
        code, text, out = stage(root, build, "--extra", extra, out_name=f"out_p{i}")
        check(code == 1 and extra in text and "game data" in text, f"stage --extra {extra}: refused as game data: exit {code}\n{text}")
        check(staged_names(out) == [], f"stage --extra {extra}: nothing staged: {staged_names(out)}")
    for i, extra in enumerate(("movie/intro.sfd", "movie\\notes.txt")):
        write(os.path.join(build, *re.split(r"[\\/]", extra)), b"decoy")
        code, text, out = stage(root, build, "--extra", extra, out_name=f"out_s{i}")
        check(code == 1 and extra in text and "under a folder" in text, f"stage --extra {extra}: refused (under a folder): exit {code}\n{text}")
        check(staged_names(out) == [], f"stage --extra {extra}: nothing staged: {staged_names(out)}")


def test_stage_extra_file_refused(root):
    build = make_build(root)
    write(os.path.join(build, "notes.txt"), b"not a release file")
    code, text, out = stage(root, build, "--extra", "notes.txt")
    check(code == 1 and "notes.txt" in text and "not one of the release files" in text,
          f"stage --extra notes.txt: refused by the list rule: exit {code}\n{text}")
    check(staged_names(out) == [], f"stage --extra notes.txt: nothing staged: {staged_names(out)}")
    code, text, out = stage(root, build, "--extra", "rexapp.dll", out_name="out_dup")
    check(code == 1 and "rexapp.dll" in text and "twice" in text, f"stage --extra rexapp.dll: refused (named twice): exit {code}\n{text}")
    check(staged_names(out) == [], f"stage --extra rexapp.dll: nothing staged: {staged_names(out)}")


# ---- real online Task 22 (R282, R283): the two-PC test build's marker -----------------------------------------------

RPO_CONFIG = os.path.join(REPO, "src", "retail", "rpo_config.h")
EXE = "dead_or_alive_4.exe"


def header_marker():
    """kTestBuildMarker's text in src/retail/rpo_config.h (its one source), as bytes; None when it is not there."""
    m = re.search(r'kTestBuildMarker\[\]\s*=\s*"([^"\\]*)"\s*;', read(RPO_CONFIG).decode("utf-8"))
    return m.group(1).encode("ascii") if m else None


def filler(n):
    """n bytes that hold no 'D' (0x44), so no fixture holds the marker except where it is put."""
    return bytearray((i * 7) % 61 + 70 for i in range(n))


def exe_with(marker, where, size=1_500_000):
    """A synthetic exe of `size` bytes with `marker` at offset `where` (the read is in 1 MiB blocks: one fixture puts
    it across the first block boundary, so a scan that looks at each block alone misses it)."""
    data = filler(size)
    data[where:where + len(marker)] = marker
    return bytes(data)


def release_marker():
    """kReleaseMarker's text in src/retail/rpo_config.h (release plan Task 1), as bytes; None when it is not there."""
    m = re.search(r'kReleaseMarker\[\]\s*=\s*"([^"\\]*)"\s*;', read(RPO_CONFIG).decode("utf-8"))
    return m.group(1).encode("ascii") if m else None


def enclosing_block(text, needle):
    """Where `needle` sits among the preprocessor blocks of `text` (release plan Task 1, audit S1). Returns (opener,
    else_before, endif_after, line): the stripped line that opens the innermost #if/#ifdef/#ifndef block around the
    needle's line (scanning back with nesting; None when there is none), whether an #else/#elif of THAT block lies
    between its opener and the needle (the needle would then be in another branch), whether the block's own #endif
    comes after the needle, and the needle's line index. None when the needle is not on exactly one line."""
    lines = text.replace("\r\n", "\n").split("\n")
    at = [i for i, l in enumerate(lines) if needle in l]
    if len(at) != 1:
        return None
    i, depth, opener, else_before = at[0], 0, None, False
    for l in (s.strip() for s in reversed(lines[:i])):
        if l.startswith("#endif"):
            depth += 1
        elif re.match(r"#if(def|ndef)?\b", l):
            if depth == 0:
                opener = l
                break
            depth -= 1
        elif re.match(r"#(else|elif)\b", l) and depth == 0:
            else_before = True
    depth, endif_after = 0, False
    for l in (s.strip() for s in lines[i + 1:]):
        if re.match(r"#if(def|ndef)?\b", l):
            depth += 1
        elif l.startswith("#endif"):
            if depth == 0:
                endif_after = True
                break
            depth -= 1
    return opener, else_before, endif_after, at[0]


def test_test_build_marker_text(root):
    want = header_marker()
    check(want is not None and len(want) > 32 and want.startswith(b"DOA4_RPO_TEST_BUILD"),
          f"rpo_config.h: kTestBuildMarker starts with the define's name and is longer than a small-string buffer: {want!r}")
    text = read(RPO_CONFIG).decode("utf-8").replace("\r\n", "\n")
    # release plan Task 1 (audit S1): each marker sits inside its own #ifdef block, in that block's #if branch; and the
    # both-defines #error (the #error is that #if's body: the next line, then its #endif) comes before both markers
    lines = text.split("\n")
    both = [i for i, l in enumerate(lines)
            if re.fullmatch(r"#if\s+defined\(DOA4_RPO_TEST_BUILD\)\s*&&\s*defined\(DOA4_RPO_RELEASE\)", l.strip())]
    error_ok = (len(both) == 1 and both[0] + 2 < len(lines) and lines[both[0] + 1].strip().startswith("#error")
                and lines[both[0] + 2].strip() == "#endif")
    places = {}
    for marker, opener in (("kTestBuildMarker[]", "#ifdef DOA4_RPO_TEST_BUILD"), ("kReleaseMarker[]", "#ifdef DOA4_RPO_RELEASE")):
        got = enclosing_block(text, marker)
        places[marker] = got[3] if got else None
        check(got is not None and got[0] == opener and not got[1] and got[2],
              f"rpo_config.h: {marker} is defined once, inside {opener}'s own branch (before any #else, before its #endif): {got}")
    check(error_ok and all(p is not None and both[0] < p for p in places.values()),
          f"rpo_config.h: '#if defined(DOA4_RPO_TEST_BUILD) && defined(DOA4_RPO_RELEASE)' / #error / #endif comes before "
          f"both markers: #if lines {both}, markers {places}")
    for name in ("release_stage", "rpo_bundle"):
        got = getattr(load(name), "TEST_BUILD_MARKER", None)
        check(want is not None and got == want, f"{name}.py: TEST_BUILD_MARKER is rpo_config.h's kTestBuildMarker: {got!r}")


def test_release_marker_text(root):
    """Release plan Task 1 (audit S1): the release build's marker names its define, is longer than a small-string
    buffer, and does not hold the test build's marker (release_stage.py refuses an exe that holds that one)."""
    want, test_marker = release_marker(), header_marker()
    check(want is not None and len(want) > 32 and want.startswith(b"DOA4_RPO_RELEASE"),
          f"rpo_config.h: kReleaseMarker starts with the define's name and is longer than a small-string buffer: {want!r}")
    check(want is not None and test_marker is not None and test_marker not in want,
          f"rpo_config.h: kReleaseMarker does not hold kTestBuildMarker's bytes: {want!r}")
    # release plan Task 2: release_stage.py requires these bytes in a release exe (np_bundle.py refuses them)
    got = stage_release_marker()
    check(want is not None and got == want, f"release_stage.py: RELEASE_MARKER is rpo_config.h's kReleaseMarker: {got!r}")


RELEASE_AT = 600_000  # where with_release() puts the release marker: clear of every test-marker place below


def with_release(data, where=RELEASE_AT):
    """`data` with release_stage.RELEASE_MARKER written at `where` (release plan Task 2, audit BLOCK 2): an exe that the
    release-marker rule lets through, so a row is decided by the test-marker rule alone."""
    rel = stage_release_marker() or b""
    out = bytearray(data)
    out[where:where + len(rel)] = rel
    return bytes(out)


def test_stage_refuses_a_test_build_exe(root):
    marker = header_marker() or b"DOA4_RPO_TEST_BUILD (rpo_config.h holds no marker)"
    size = 1_500_000
    # the start, across 1 MiB, across 1 MiB with exactly one marker byte in the second block (the edge a scan that keeps
    # fewer than len(marker) - 1 bytes of the first block misses: review M2), the very end. Each exe also holds the
    # release marker (release plan Task 2): an exe with BOTH markers is refused by the test-marker rule, checked first.
    for i, where in enumerate((0, (1 << 20) - 10, (1 << 20) - (len(marker) - 1), size - len(marker))):
        sub = os.path.join(root, f"tb{i}")
        build = make_build(sub)
        write(os.path.join(build, EXE), with_release(exe_with(marker, where, size)))
        code, text, out = stage(sub, build)
        check(code == 1 and EXE in text and "DOA4_RPO_TEST_BUILD" in text and "test build" in text
              and "not the release build" not in text,
              f"stage, a test-build exe (marker at {where}, release marker too): refused as a test build, naming the exe and "
              f"the marker: exit {code}\n{text}")
        check(staged_names(out) == [], f"stage, a test-build exe (marker at {where}): nothing staged: {staged_names(out)}")
    # the test marker alone (a real test-build exe holds no release marker): still refused as a test build, so the
    # test-marker rule runs before the release-marker rule (release plan Task 2), whose message would name the release
    sub = os.path.join(root, "tb_only")
    build = make_build(sub)
    write(os.path.join(build, EXE), exe_with(marker, 5000, size))
    code, text, out = stage(sub, build)
    check(code == 1 and "DOA4_RPO_TEST_BUILD" in text and "test build" in text and "not the release build" not in text
          and staged_names(out) == [],
          f"stage, an exe with the test marker and no release marker: refused as a test build first: exit {code}\n{text}")
    # near miss: the marker less its last byte stages as today (the guard is the whole marker, not its first bytes); the
    # exe holds the release marker, so only the test-marker boundary is tested here (audit BLOCK 2)
    sub = os.path.join(root, "tb_near")
    build = make_build(sub)
    write(os.path.join(build, EXE), with_release(exe_with(marker[:-1], 5000, size)))
    code, text, out = stage(sub, build)
    check(code == 0 and ZIP in staged_names(out) and EXE in zip_members(out),
          f"stage, an exe with the marker less one byte: staged: exit {code}\n{text}")


def release_refused(code, text, out):
    """release_stage's release-marker refusal (release plan Task 2): exit 1, the message names the exe, the define and
    'not the release build' and not the test build's marker (so a test-marker refusal never passes for it); nothing
    staged."""
    return (code == 1 and EXE in text and "DOA4_RPO_RELEASE" in text and "not the release build" in text
            and "DOA4_RPO_TEST_BUILD" not in text and staged_names(out) == [])


def test_stage_requires_the_release_marker(root):
    """Release plan Task 2: release_stage refuses a dead_or_alive_4.exe without RELEASE_MARKER (any build but the one
    configured with DOA4_RPO_RELEASE=ON: the shipped exe must start DOA ONLINE by default)."""
    rel = stage_release_marker() or b"DOA4_RPO_RELEASE (release_stage.py holds no RELEASE_MARKER)"
    tmark = header_marker() or b"DOA4_RPO_TEST_BUILD (rpo_config.h holds no marker)"
    size = 1_500_000
    exe = contents()[EXE]
    check(exe.endswith(rel) and tmark not in exe and rel not in exe[:-len(rel)],
          "fixture: contents()'s exe ends with the release marker (once) and holds no test marker")
    # no marker; the marker less its last byte, less its first byte (the guard is the whole marker): refused
    for i, (what, data) in enumerate((("no marker", filler(size)), ("the marker less its last byte", exe_with(rel[:-1], 5000, size)),
                                      ("the marker less its first byte", exe_with(rel[1:], 5000, size)))):
        sub = os.path.join(root, f"rm{i}")
        build = make_build(sub)
        write(os.path.join(build, EXE), data)
        code, text, out = stage(sub, build)
        check(release_refused(code, text, out),
              f"stage, an exe with {what}: refused as not the release build, nothing staged: exit {code} "
              f"{staged_names(out)}\n{text}")
    # the marker across the first 1 MiB block boundary, with no test marker: staged
    sub = os.path.join(root, "rm_edge")
    build = make_build(sub)
    write(os.path.join(build, EXE), exe_with(rel, (1 << 20) - 10, size))
    code, text, out = stage(sub, build)
    check(code == 0 and ZIP in staged_names(out) and EXE in zip_members(out),
          f"stage, the release marker across 1 MiB: staged: exit {code}\n{text}")
    # (the --doa2u row of the release-0.3.9 line went with the option: since the importer download plan release_stage
    # stages no doa2u/ tree, so the exe check above covers every release)


# ---- tools/rpo_bundle.py (real online Task 22 Step 4): the test build's program files for the friend's PC -----------

BUNDLE = os.path.join(TOOLS, "rpo_bundle.py")
TEST_DOC = os.path.join(REPO, "docs", "REAL_ONLINE_TEST.md")
BUNDLE_SET = sorted(GAME_FILES + ["SHA256SUMS.txt", "REAL_ONLINE_TEST.md"])
TB_EXE_SIZE = 1_500_000  # over 1 MB: the one file the bundle must list as large


def make_test_build(root, marker=True):
    """A synthetic np_bin/<id> folder: the three program files (the exe a test build: it holds the marker, unless
    marker=False) and a .pdb beside them (picked by name: never staged)."""
    build = os.path.join(root, "np_bin", "t22x")
    for name, data in contents().items():
        write(os.path.join(build, name), data)
    m = header_marker() or b"DOA4_RPO_TEST_BUILD (rpo_config.h holds no marker)"
    write(os.path.join(build, EXE), exe_with(m if marker else m[:-1], 4096, TB_EXE_SIZE))
    write(os.path.join(build, "dead_or_alive_4.pdb"), b"pdb stand-in")
    return build


def bundle(build, out):
    return run(BUNDLE, "--build", build, "--out", out)


def test_bundle_stages_the_program_files(root):
    build = make_test_build(root)
    out = os.path.join(root, "friend")
    code, text = bundle(build, out)
    check(code == 0, f"rpo_bundle: exit {code}\n{text}")
    check(staged_names(out) == BUNDLE_SET, f"rpo_bundle: the staged set is exactly {BUNDLE_SET}: {staged_names(out)}")
    for name in GAME_FILES:
        a, b = os.path.join(build, name), os.path.join(out, name)
        check(os.path.isfile(b) and read(b) == read(a), f"rpo_bundle: {name} is a byte copy of the build's")
    want_sums = "".join(f"{hashlib.sha256(read(os.path.join(build, n))).hexdigest()}  {n}\n" for n in GAME_FILES)
    sums_p = os.path.join(out, "SHA256SUMS.txt")
    check(os.path.isfile(sums_p) and read(sums_p) == want_sums.encode("ascii"),
          f"rpo_bundle: SHA256SUMS.txt is hashlib's three LF lines in GAME_FILES order")
    doc_p = os.path.join(out, "REAL_ONLINE_TEST.md")
    check(os.path.isfile(TEST_DOC) and os.path.isfile(doc_p) and read(doc_p) == read(TEST_DOC),
          "rpo_bundle: REAL_ONLINE_TEST.md is a byte copy of docs/REAL_ONLINE_TEST.md")
    lines = text.strip().splitlines()
    big = [l for l in lines if l.startswith("over 1 MB: ")]
    check(big == [f"over 1 MB: {EXE}  {TB_EXE_SIZE} bytes"], f"rpo_bundle: lists the exe (only) as over 1 MB: {big}\n{text}")
    check(bool(lines) and lines[-1] == f"rpo_bundle: no game data in {out}: ok ({len(BUNDLE_SET)} files)",
          f"rpo_bundle: the last line is the staged folder's no-game-data verdict: {lines[-1:]}")


def test_bundle_refusals(root):
    rows = []  # (what, build, the text the message must hold)
    for name in GAME_FILES:
        b = make_test_build(os.path.join(root, "m_" + name))
        os.remove(os.path.join(b, name))
        rows.append((f"{name} missing", b, name))
    rows.append(("an exe without the marker", make_test_build(os.path.join(root, "nomark"), marker=False),
                 f"{EXE}: not the two-PC test build"))
    for i, rel in enumerate(("dead_or_alive_4.toml", os.path.join("cfg", "Dead_Or_Alive_4.TOML"))):
        b = make_test_build(os.path.join(root, f"toml{i}"))
        write(os.path.join(b, rel), b"[doa4]\n")
        rows.append((f"a toml at {rel}", b, "dead_or_alive_4.toml"))
    for i, rel in enumerate(("stg.afs", os.path.join("movie", "INTRO.SFD"), "default.xex", "x.dat")):
        b = make_test_build(os.path.join(root, f"gd{i}"))
        write(os.path.join(b, rel), b"decoy")
        rows.append((f"game data {rel}", b, os.path.basename(rel)))
    for what, b, needle in rows:
        out = os.path.join(os.path.dirname(os.path.dirname(b)), "friend")
        code, text = bundle(b, out)
        check(code == 1 and needle in text and "refused" in text, f"rpo_bundle, {what}: refused, naming {needle!r}: exit {code}\n{text}")
        check(staged_names(out) == [], f"rpo_bundle, {what}: nothing staged: {staged_names(out)}")
    b = make_test_build(os.path.join(root, "used"))
    out = os.path.join(root, "used", "friend")
    write(os.path.join(out, "old.txt"), b"left from an earlier run")
    code, text = bundle(b, out)
    check(code == 1 and "not empty" in text, f"rpo_bundle into a non-empty folder: refused: exit {code}\n{text}")
    check(staged_names(out) == ["old.txt"], f"rpo_bundle into a non-empty folder: nothing added: {staged_names(out)}")
    inside = os.path.join(REPO, "out", f"rpo_bundle_test_{os.getpid()}")
    check(not os.path.exists(inside), f"rpo_bundle fixture: {inside} does not exist before the run")
    code, text = bundle(b, inside)
    check(code == 1 and "inside the worktree" in text, f"rpo_bundle --out inside the worktree: refused: exit {code}\n{text}")
    check(not os.path.exists(inside), f"rpo_bundle --out inside the worktree: nothing made: {inside}")
    if os.path.isdir(inside) and not os.listdir(inside):
        os.rmdir(inside)  # only what this test made, and only if empty


def test_bundle_final_check(root):
    # the last step's own rule, on folders the staging cannot make (it picks by name): each problem is named
    rb = load("rpo_bundle")
    marker = header_marker() or b"DOA4_RPO_TEST_BUILD (rpo_config.h holds no marker)"

    def fill(d, exe=b"MZ" + marker + b"MZ"):  # the staged exe holds the marker unless told otherwise
        for name in BUNDLE_SET:
            write(os.path.join(d, name), exe if name == EXE else b"x")

    good = os.path.join(root, "good")
    fill(good)
    check(rb.staged_problems(good) == [], f"rpo_bundle.staged_problems: the exact set has none: {rb.staged_problems(good)}")
    # review M4: the staged copy itself must be the test build (the check before the copy read --build's exe)
    for i, exe in enumerate((b"MZ" + marker[:-1] + b"MZ", b"")):
        d = os.path.join(root, f"nomark{i}")
        fill(d, exe)
        got = rb.staged_problems(d)
        check(any(EXE in p and "DOA4_RPO_TEST_BUILD" in p for p in got),
              f"rpo_bundle.staged_problems: a staged exe without the marker is named ({len(exe)} bytes): {got}")
    for i, rel in enumerate(("stg.afs", "DEAD_OR_ALIVE_4.toml", os.path.join("movie", "a.txt"), "notes.txt")):
        d = os.path.join(root, f"bad{i}")
        fill(d)
        write(os.path.join(d, rel), b"x")
        got = rb.staged_problems(d)
        first = rel.split(os.sep)[0]
        check(any(first in p for p in got), f"rpo_bundle.staged_problems: {rel} is named: {got}")
    d = os.path.join(root, "short")
    for name in BUNDLE_SET[1:]:
        write(os.path.join(d, name), b"x")
    got = rb.staged_problems(d)
    check(any(BUNDLE_SET[0] in p for p in got), f"rpo_bundle.staged_problems: a missing {BUNDLE_SET[0]} is named: {got}")


# ---- the test build's own folder (R282): CMakePresets.json, CMakeLists.txt's guard, np_build.bat's verbs -----------

RPO_PRESET = "win-amd64-rpo-test"
VS_CMAKE = r"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"


def test_rpo_test_preset(root):
    import json
    presets = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    conf = {p["name"]: p for p in presets["configurePresets"]}
    p = conf.get(RPO_PRESET, {})
    check(p.get("inherits") == "win-amd64-release" and p.get("binaryDir") == "${sourceDir}/out/build/" + RPO_PRESET
          and p.get("cacheVariables") == {"DOA4_RPO_TEST_BUILD": "ON"},
          f"CMakePresets.json: {RPO_PRESET} inherits win-amd64-release, has its own folder and the define only: {p}")

    def chain(name):  # the preset and everything it inherits
        out, todo = [], [name]
        while todo:
            n = todo.pop()
            out.append(n)
            inh = conf.get(n, {}).get("inherits", [])
            todo += [inh] if isinstance(inh, str) else list(inh)
        return out

    holders = sorted(n for n in conf if any("DOA4_RPO_TEST_BUILD" in conf[c].get("cacheVariables", {}) for c in chain(n)))
    check(holders == [RPO_PRESET], f"CMakePresets.json: only {RPO_PRESET} sets DOA4_RPO_TEST_BUILD, itself or inherited: {holders}")
    folders = [n for n in conf if conf[n].get("binaryDir", "${sourceDir}/out/build/${presetName}").replace("${presetName}", n)
               == "${sourceDir}/out/build/win-amd64-release" and n != "win-amd64-release"]
    check(folders == [], f"CMakePresets.json: no other preset builds in the shared win-amd64-release folder: {folders}")
    builds = {b["name"]: b["configurePreset"] for b in presets["buildPresets"]}
    check(builds.get(RPO_PRESET) == RPO_PRESET, f"CMakePresets.json: build preset {RPO_PRESET}: {builds.get(RPO_PRESET)}")


REL_PRESET = "win-amd64-rpo-release"


def test_rpo_release_preset(root):
    """Release plan Task 2 (c): only win-amd64-rpo-release sets DOA4_RPO_RELEASE, itself or through what it inherits;
    its build preset exists."""
    presets = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    conf = {p["name"]: p for p in presets["configurePresets"]}
    p = conf.get(REL_PRESET, {})
    check(p.get("inherits") == "win-amd64-release" and p.get("binaryDir") == "${sourceDir}/out/build/" + REL_PRESET
          and p.get("cacheVariables") == {"DOA4_RPO_RELEASE": "ON"},
          f"CMakePresets.json: {REL_PRESET} inherits win-amd64-release, has its own folder and the option only: {p}")

    def chain(name):  # the preset and everything it inherits
        out, todo = [], [name]
        while todo:
            n = todo.pop()
            out.append(n)
            inh = conf.get(n, {}).get("inherits", [])
            todo += [inh] if isinstance(inh, str) else list(inh)
        return out

    holders = sorted(n for n in conf if any("DOA4_RPO_RELEASE" in conf[c].get("cacheVariables", {}) for c in chain(n)))
    check(holders == [REL_PRESET], f"CMakePresets.json: only {REL_PRESET} sets DOA4_RPO_RELEASE, itself or inherited: {holders}")
    builds = {b["name"]: b["configurePreset"] for b in presets["buildPresets"]}
    check(builds.get(REL_PRESET) == REL_PRESET, f"CMakePresets.json: build preset {REL_PRESET}: {builds.get(REL_PRESET)}")


def netplay_version():
    """CMakeLists.txt's DOA4_NETPLAY_VERSION (set once, by hand); None unless exactly one such line."""
    text = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8")
    found = re.findall(r'set\(DOA4_NETPLAY_VERSION "([0-9.]+)"', text)
    return found[0] if len(found) == 1 else None


GUARD_BLOCKS = {"test": "rpo test build", "release": "rpo release build", "doa2u": "doa2u fix 4 test-build options",
                "rollback": "rollback target guard"}


def cmake_guard_run(root, n, block, folder, *defs):
    """A CMakeLists.txt build block (`block`: a GUARD_BLOCKS key: rpo "test" or "release", or "doa2u") in CMake's script
    mode, with target_compile_definitions recorded. For "release" the script also sets DOA4_NETPLAY_VERSION to
    CMakeLists.txt's value, as the lines above the block do (release plan Task 1, audit S2)."""
    text = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8").replace("\r\n", "\n")
    name = GUARD_BLOCKS[block]
    m = re.search(rf"# ---- {re.escape(name)} \(begin\) ----\n(.*?)# ---- {re.escape(name)} \(end\) ----", text, re.S)
    check(m is not None, f"CMakeLists.txt: the {name} block is there")
    version = netplay_version() if block == "release" else None
    check(block != "release" or version is not None, "CMakeLists.txt: one set(DOA4_NETPLAY_VERSION \"x.y.z\" ...) line")
    script = os.path.join(root, f"guard_{n}.cmake")
    with open(script, "w", encoding="utf-8", newline="\n") as f:
        f.write('set(CMAKE_BINARY_DIR "${TEST_BINARY_DIR}")\n'
                'set(DOA4_RELEASE_TAG "dev" CACHE STRING "")\n'  # CMakeLists.txt's default, as above the block
                + (f'set(DOA4_NETPLAY_VERSION "{version}" CACHE STRING "")\n' if version else "")
                + 'function(target_compile_definitions)\n  message(STATUS "RECORDED tcd(${ARGN})")\nendfunction()\n'
                + (m.group(1) if m else ""))
    cmake = shutil.which("cmake") or (VS_CMAKE if os.path.isfile(VS_CMAKE) else None)
    check(cmake is not None, "cmake found (PATH, or Visual Studio's): never skipped")
    if cmake is None:
        return None, ""
    args = [cmake, f"-DTEST_BINARY_DIR={folder}", *[f"-D{d}" for d in defs], "-P", script]
    p = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
    return p.returncode, p.stdout + p.stderr


def test_rpo_test_cmake_guard(root):
    ok_dir = "C:/w/out/build/" + RPO_PRESET
    code, out = cmake_guard_run(root, 1, "test", ok_dir, "DOA4_RPO_TEST_BUILD=ON")
    check(code == 0 and "RECORDED tcd(dead_or_alive_4;PRIVATE;DOA4_RPO_TEST_BUILD)" in out,
          f"CMake guard: ON in {RPO_PRESET}: the define reaches dead_or_alive_4: exit {code}\n{out}")
    for i, (folder, defs, needle) in enumerate((
            ("C:/w/out/build/win-amd64-release", ["DOA4_RPO_TEST_BUILD=ON"], "only in a build folder named"),
            ("C:/w/out/build/win-amd64-rpo-test-old", ["DOA4_RPO_TEST_BUILD=ON"], "only in a build folder named"),
            (ok_dir, ["DOA4_RPO_TEST_BUILD=ON", "DOA4_RELEASE_TAG=alpha-v0.3.9"], "a release never"))):
        code, out = cmake_guard_run(root, 10 + i, "test", folder, *defs)
        check(code not in (0, None) and needle in out and "RECORDED" not in out,
              f"CMake guard: {folder} {defs}: refused ({needle!r}), no define: exit {code}\n{out}")
    for i, defs in enumerate(([], ["DOA4_RPO_TEST_BUILD=OFF"])):
        code, out = cmake_guard_run(root, 20 + i, "test", "C:/w/out/build/win-amd64-release", *defs)
        check(code == 0 and "RECORDED" not in out, f"CMake guard: {defs or 'unset'}: no define: exit {code}\n{out}")


def test_rpo_release_cmake_guard(root):
    """Release plan Task 1 (audit S2): ON in the win-amd64-rpo-release folder gives dead_or_alive_4 the define and the
    build id DOA4_NETPLAY_VERSION, quotes kept (a string literal in C++). Task 2 adds the refusal cases (each matched
    by its message, not only by a non-zero exit: Task 1 review Minor 3)."""
    version = netplay_version()
    ok_dir = "C:/w/out/build/" + REL_PRESET
    code, out = cmake_guard_run(root, 30, "release", ok_dir, "DOA4_RPO_RELEASE=ON")
    want = f'RECORDED tcd(dead_or_alive_4;PRIVATE;DOA4_RPO_RELEASE;DOA4_RPO_BUILD_ID="{version}")'
    check(version is not None and code == 0 and want in out,
          f"CMake guard: DOA4_RPO_RELEASE=ON in win-amd64-rpo-release: {want}: exit {code}\n{out}")
    # the CI case: a release tag allows the option in the shared folder (the workflow configures win-amd64-release)
    code, out = cmake_guard_run(root, 31, "release", "C:/w/out/build/win-amd64-release", "DOA4_RPO_RELEASE=ON",
                                "DOA4_RELEASE_TAG=alpha-v0.3.9")
    check(version is not None and code == 0 and want in out,
          f"CMake guard: DOA4_RPO_RELEASE=ON with tag alpha-v0.3.9 in win-amd64-release: {want}: exit {code}\n{out}")
    folder_msg = "only in a build folder named win-amd64-rpo-release"
    for i, (folder, defs, needle) in enumerate((
            ("C:/w/out/build/win-amd64-release", ["DOA4_RPO_RELEASE=ON"], folder_msg),
            ("C:/w/out/build/win-amd64-rpo-release-old", ["DOA4_RPO_RELEASE=ON"], folder_msg),
            (ok_dir, ["DOA4_RPO_RELEASE=ON", "DOA4_RPO_TEST_BUILD=ON"], "two different builds, never both"))):
        code, out = cmake_guard_run(root, 32 + i, "release", folder, *defs)
        flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message at word boundaries
        check(code not in (0, None) and needle in flat and "RECORDED" not in out,
              f"CMake guard: {folder} {defs}: refused ({needle!r}), no define: exit {code}\n{out}")
    for i, defs in enumerate(([], ["DOA4_RPO_RELEASE=OFF"], ["DOA4_RPO_RELEASE=OFF", "DOA4_RPO_TEST_BUILD=ON"])):
        code, out = cmake_guard_run(root, 40 + i, "release", ok_dir, *defs)
        check(code == 0 and "RECORDED" not in out and "DOA4_RPO_RELEASE:" not in out,
              f"CMake guard: release block, {defs or 'unset'}: no define, no release line: exit {code}\n{out}")


# ---- DOA2U fix 4 (plan P8, Task 6b): the test-build option DOA4_DOA2U_TEST_NP, off by default, never in a preset -----

def test_doa2u_test_np_option(root):
    import json
    text = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8").replace("\r\n", "\n")
    opts = re.findall(r'^\s*option\(\s*DOA4_DOA2U_TEST_NP\s+"[^"]*"\s+(\w+)\s*\)', text, re.M)
    check(opts == ["OFF"], f"CMakeLists.txt: one option DOA4_DOA2U_TEST_NP, default OFF: {opts}")
    presets = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    conf = {p["name"]: p for p in presets["configurePresets"]}
    check(RPO_PRESET in conf and "win-amd64-release" in conf, f"CMakePresets.json: the presets are read: {sorted(conf)}")
    # a preset that inherits a holder holds it too, so the direct holders are the whole answer
    holders = sorted(n for n in conf if "DOA4_DOA2U_TEST_NP" in conf[n].get("cacheVariables", {}))
    check(holders == [], f"CMakePresets.json: no configure preset sets DOA4_DOA2U_TEST_NP: {holders}")


def test_doa2u_test_np_cmake_guard(root):
    folder = "C:/w/out/build/win-amd64-release"  # the normal release folder: this option has no folder guard
    code, out = cmake_guard_run(root, 30, "doa2u", folder, "DOA4_DOA2U_TEST_NP=ON")
    check(code == 0 and "RECORDED tcd(dead_or_alive_4;PRIVATE;DOA4_DOA2U_TEST_NP)" in out,
          f"CMake guard: DOA4_DOA2U_TEST_NP=ON with the dev tag: the define reaches dead_or_alive_4: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 31, "doa2u", folder, "DOA4_DOA2U_TEST_NP=ON", "DOA4_RELEASE_TAG=alpha-v0.3.9")
    check(code not in (0, None) and "DOA4_DOA2U_TEST_NP" in out and "a release never" in out and "RECORDED" not in out,
          f"CMake guard: DOA4_DOA2U_TEST_NP=ON with a release tag: refused, no define: exit {code}\n{out}")
    for i, defs in enumerate(([], ["DOA4_DOA2U_TEST_NP=OFF"])):
        code, out = cmake_guard_run(root, 32 + i, "doa2u", folder, *defs)
        check(code == 0 and "RECORDED" not in out, f"CMake guard: DOA4_DOA2U_TEST_NP {defs or 'unset'}: no define: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 34, "doa2u", folder, "DOA4_DOA2U_TEST_NP=ON", "DOA4_RPO_RELEASE=ON")
    flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message at word boundaries
    check(code not in (0, None) and "DOA4_DOA2U_TEST_NP=ON with DOA4_RPO_RELEASE=ON: a release build never" in flat
          and "RECORDED" not in out,
          f"CMake guard: DOA4_DOA2U_TEST_NP=ON with DOA4_RPO_RELEASE=ON: refused, no define: exit {code}\n{out}")


# ---- DOA2U fix 4 (plan P7, Task 5): the test-build option DOA4_DOA2U_EYE_COUNTERS, off by default, never in a preset ---

def test_doa2u_eye_counters_option(root):
    import json
    text = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8").replace("\r\n", "\n")
    opts = re.findall(r'^\s*option\(\s*DOA4_DOA2U_EYE_COUNTERS\s+"[^"]*"\s+(\w+)\s*\)', text, re.M)
    check(opts == ["OFF"], f"CMakeLists.txt: one option DOA4_DOA2U_EYE_COUNTERS, default OFF: {opts}")
    presets = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    conf = {p["name"]: p for p in presets["configurePresets"]}
    check(RPO_PRESET in conf and "win-amd64-release" in conf, f"CMakePresets.json: the presets are read: {sorted(conf)}")
    # a preset that inherits a holder holds it too, so the direct holders are the whole answer
    holders = sorted(n for n in conf if "DOA4_DOA2U_EYE_COUNTERS" in conf[n].get("cacheVariables", {}))
    check(holders == [], f"CMakePresets.json: no configure preset sets DOA4_DOA2U_EYE_COUNTERS: {holders}")


def test_doa2u_eye_counters_cmake_guard(root):
    folder = "C:/w/out/build/win-amd64-release"  # the normal release folder: this option has no folder guard
    code, out = cmake_guard_run(root, 40, "doa2u", folder, "DOA4_DOA2U_EYE_COUNTERS=ON")
    check(code == 0 and "RECORDED tcd(dead_or_alive_4;PRIVATE;DOA4_DOA2U_EYE_COUNTERS)" in out,
          f"CMake guard: DOA4_DOA2U_EYE_COUNTERS=ON with the dev tag: the define reaches dead_or_alive_4: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 41, "doa2u", folder, "DOA4_DOA2U_EYE_COUNTERS=ON", "DOA4_RELEASE_TAG=alpha-v0.3.9")
    flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message; this one breaks between "release" and "never"
    check(code not in (0, None) and "DOA4_DOA2U_EYE_COUNTERS" in flat and "a release never" in flat and "RECORDED" not in out,
          f"CMake guard: DOA4_DOA2U_EYE_COUNTERS=ON with a release tag: refused, no define: exit {code}\n{out}")
    for i, defs in enumerate(([], ["DOA4_DOA2U_EYE_COUNTERS=OFF"])):
        code, out = cmake_guard_run(root, 42 + i, "doa2u", folder, *defs)
        check(code == 0 and "RECORDED" not in out,
              f"CMake guard: DOA4_DOA2U_EYE_COUNTERS {defs or 'unset'}: no define: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 44, "doa2u", folder, "DOA4_DOA2U_EYE_COUNTERS=ON", "DOA4_RPO_RELEASE=ON")
    flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message at word boundaries
    check(code not in (0, None) and "DOA4_DOA2U_EYE_COUNTERS=ON with DOA4_RPO_RELEASE=ON: a release build never" in flat
          and "RECORDED" not in out,
          f"CMake guard: DOA4_DOA2U_EYE_COUNTERS=ON with DOA4_RPO_RELEASE=ON: refused, no define: exit {code}\n{out}")


# ---- DOA2U fix 5 (plan Task 2; merge review m1): the test-build option DOA4_DOA2U_PORTRAIT_TEST, off by default, never in
# a preset, refused with a release tag or a release build (the same pins as DOA4_DOA2U_EYE_COUNTERS above) ------------

def test_doa2u_portrait_test_option(root):
    import json
    text = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8").replace("\r\n", "\n")
    opts = re.findall(r'^\s*option\(\s*DOA4_DOA2U_PORTRAIT_TEST\s+"[^"]*"\s+(\w+)\s*\)', text, re.M)
    check(opts == ["OFF"], f"CMakeLists.txt: one option DOA4_DOA2U_PORTRAIT_TEST, default OFF: {opts}")
    presets = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    conf = {p["name"]: p for p in presets["configurePresets"]}
    check(RPO_PRESET in conf and "win-amd64-release" in conf, f"CMakePresets.json: the presets are read: {sorted(conf)}")
    # a preset that inherits a holder holds it too, so the direct holders are the whole answer
    holders = sorted(n for n in conf if "DOA4_DOA2U_PORTRAIT_TEST" in conf[n].get("cacheVariables", {}))
    check(holders == [], f"CMakePresets.json: no configure preset sets DOA4_DOA2U_PORTRAIT_TEST: {holders}")


def test_doa2u_portrait_test_cmake_guard(root):
    folder = "C:/w/out/build/win-amd64-release"  # the normal release folder: this option has no folder guard
    code, out = cmake_guard_run(root, 50, "doa2u", folder, "DOA4_DOA2U_PORTRAIT_TEST=ON")
    check(code == 0 and "RECORDED tcd(dead_or_alive_4;PRIVATE;DOA4_DOA2U_PORTRAIT_TEST)" in out,
          f"CMake guard: DOA4_DOA2U_PORTRAIT_TEST=ON with the dev tag: the define reaches dead_or_alive_4: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 51, "doa2u", folder, "DOA4_DOA2U_PORTRAIT_TEST=ON", "DOA4_RELEASE_TAG=alpha-v0.3.9")
    flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message at word boundaries
    check(code not in (0, None) and "DOA4_DOA2U_PORTRAIT_TEST=ON with DOA4_RELEASE_TAG=alpha-v0.3.9" in flat
          and "a release never" in flat and "RECORDED" not in out,
          f"CMake guard: DOA4_DOA2U_PORTRAIT_TEST=ON with a release tag: refused, no define: exit {code}\n{out}")
    for i, defs in enumerate(([], ["DOA4_DOA2U_PORTRAIT_TEST=OFF"])):
        code, out = cmake_guard_run(root, 52 + i, "doa2u", folder, *defs)
        check(code == 0 and "RECORDED" not in out,
              f"CMake guard: DOA4_DOA2U_PORTRAIT_TEST {defs or 'unset'}: no define: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 54, "doa2u", folder, "DOA4_DOA2U_PORTRAIT_TEST=ON", "DOA4_RPO_RELEASE=ON")
    flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message at word boundaries
    check(code not in (0, None) and "DOA4_DOA2U_PORTRAIT_TEST=ON with DOA4_RPO_RELEASE=ON: a release build never" in flat
          and "RECORDED" not in out,
          f"CMake guard: DOA4_DOA2U_PORTRAIT_TEST=ON with DOA4_RPO_RELEASE=ON: refused, no define: exit {code}\n{out}")


# ---- the DOA2U stages' test-build option DOA4_STAGES_TEST_NP, off by default, never in a preset, refused with a release tag
# or a release build: a player's build never lets a recording use the stages --------------------------------------------

def test_stages_test_np_option(root):
    import json
    text = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8").replace("\r\n", "\n")
    opts = re.findall(r'^\s*option\(\s*DOA4_STAGES_TEST_NP\s+"[^"]*"\s+(\w+)\s*\)', text, re.M)
    check(opts == ["OFF"], f"CMakeLists.txt: one option DOA4_STAGES_TEST_NP, default OFF: {opts}")
    presets = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    conf = {p["name"]: p for p in presets["configurePresets"]}
    check(RPO_PRESET in conf and "win-amd64-release" in conf, f"CMakePresets.json: the presets are read: {sorted(conf)}")
    # a preset that inherits a holder holds it too, so the direct holders are the whole answer
    holders = sorted(n for n in conf if "DOA4_STAGES_TEST_NP" in conf[n].get("cacheVariables", {}))
    check(holders == [], f"CMakePresets.json: no configure preset sets DOA4_STAGES_TEST_NP: {holders}")


def test_stages_test_np_cmake_guard(root):
    folder = root.replace(os.sep, "/") + "/out/build/win-amd64-release"  # this option has no folder guard
    code, out = cmake_guard_run(root, 70, "doa2u", folder, "DOA4_STAGES_TEST_NP=ON")
    check(code == 0 and "RECORDED tcd(dead_or_alive_4;PRIVATE;DOA4_STAGES_TEST_NP)" in out,
          f"CMake guard: DOA4_STAGES_TEST_NP=ON with the dev tag: the define reaches dead_or_alive_4: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 71, "doa2u", folder, "DOA4_STAGES_TEST_NP=ON", "DOA4_RELEASE_TAG=alpha-v0.3.9")
    flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message at word boundaries
    check(code not in (0, None) and "DOA4_STAGES_TEST_NP=ON with DOA4_RELEASE_TAG=alpha-v0.3.9" in flat
          and "a release never" in flat and "RECORDED" not in out,
          f"CMake guard: DOA4_STAGES_TEST_NP=ON with a release tag: refused, no define: exit {code}\n{out}")
    for i, defs in enumerate(([], ["DOA4_STAGES_TEST_NP=OFF"])):
        code, out = cmake_guard_run(root, 72 + i, "doa2u", folder, *defs)
        check(code == 0 and "RECORDED" not in out,
              f"CMake guard: DOA4_STAGES_TEST_NP {defs or 'unset'}: no define: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 74, "doa2u", folder, "DOA4_STAGES_TEST_NP=ON", "DOA4_RPO_RELEASE=ON")
    flat = " ".join(out.split())  # CMake wraps a FATAL_ERROR message at word boundaries
    check(code not in (0, None) and "DOA4_STAGES_TEST_NP=ON with DOA4_RPO_RELEASE=ON: a release build never" in flat
          and "RECORDED" not in out,
          f"CMake guard: DOA4_STAGES_TEST_NP=ON with DOA4_RPO_RELEASE=ON: refused, no define: exit {code}\n{out}")


def test_rollback_target_cmake_guard(root):
    import json
    text = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8").replace("\r\n", "\n")
    opts = re.findall(r'^\s*option\(\s*DOA4_ROLLBACK_TARGET\s+"[^"]*"\s+(\w+)\s*\)', text, re.M)
    check(opts == ["OFF"], f"CMakeLists.txt: one option DOA4_ROLLBACK_TARGET, default OFF: {opts}")
    presets = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    conf = {p["name"]: p for p in presets["configurePresets"]}
    check(RPO_PRESET in conf and "win-amd64-release" in conf, f"CMakePresets.json: the presets are read: {sorted(conf)}")
    holders = sorted(n for n in conf if "DOA4_ROLLBACK_TARGET" in conf[n].get("cacheVariables", {}))
    check(holders == [], f"CMakePresets.json: no configure preset sets DOA4_ROLLBACK_TARGET: {holders}")
    folder = "C:/w/out/build/win-amd64-release"
    for i, defs in enumerate(([], ["DOA4_ROLLBACK_TARGET=OFF"], ["DOA4_ROLLBACK_TARGET=ON"])):
        code, out = cmake_guard_run(root, 60 + i, "rollback", folder, *defs)
        check(code == 0, f"CMake guard: DOA4_ROLLBACK_TARGET {defs or 'unset'} on dev tag: ok: exit {code}\n{out}")
    code, out = cmake_guard_run(root, 63, "rollback", folder, "DOA4_ROLLBACK_TARGET=ON", "DOA4_RPO_RELEASE=ON")
    check(code == 0,
          f"CMake guard: DOA4_ROLLBACK_TARGET=ON with DOA4_RPO_RELEASE=ON: allowed (Option A): exit {code}\n{out}")
    code, out = cmake_guard_run(root, 64, "rollback", folder, "DOA4_ROLLBACK_TARGET=ON", "DOA4_RELEASE_TAG=alpha-v0.3.9")
    check(code == 0,
          f"CMake guard: DOA4_ROLLBACK_TARGET=ON with release tag: allowed (Option A): exit {code}\n{out}")


def test_np_build_rpo_test_verbs(root):
    check(os.name == "nt", "np_build.bat verbs: needs Windows cmd (CI is Windows); never skipped")
    if os.name != "nt":
        return
    root = os.path.realpath(root)
    stubs, vsdev = make_stubs(root)
    bat = read(NP_BUILD)
    check(bat.count(BAT_VSDEVCMD.encode("ascii")) == 1, "np_build.bat verbs fixture: one VsDevCmd line")
    repo = os.path.join(root, "ws", "doa4-recomp")
    write(os.path.join(repo, "tools", "np_build.bat"), bat.replace(BAT_VSDEVCMD.encode("ascii"), f'"{vsdev}"'.encode("utf-8")))
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("PGO_", "NP_"))}
    env.update(PATH=stubs + os.pathsep + os.path.dirname(sys.executable) + os.pathsep + os.environ.get("PATH", ""),
               DOA4_PGO="off", DOA4_SDK=os.path.join(root, "sdk").replace(os.sep, "/"))

    def calls_of(n, verb, extra=None):
        rec = os.path.join(root, f"vrec_{n}.txt")
        line = f'cmd /D /E:ON /V:OFF /S /C "CALL "{os.path.join(repo, "tools", "np_build.bat")}" {verb}"'
        p = subprocess.run(line, cwd=root, env=dict(env, DOA4_TEST_CMAKE_REC=rec, **(extra or {})), capture_output=True,
                           text=True, encoding="utf-8", errors="replace", timeout=120)
        return recorded_calls(rec), p.stdout + p.stderr + f"\nnp_build_rc={p.returncode}"

    plain, out1 = calls_of(1, "configure")
    test, out2 = calls_of(2, "configure-rpo-test")
    check(bool(plain) and plain[0][:2] == ["--preset", "win-amd64-release"] and "--fresh" not in plain[0],
          f"np_build.bat configure: the shared preset, no --fresh: {plain}\n{out1}")
    check(bool(test) and test[0][:3] == ["--preset", RPO_PRESET, "--fresh"],
          f"np_build.bat configure-rpo-test: --preset {RPO_PRESET} --fresh: {test}\n{out2}")
    # review M3: a configure the CMake guard refused leaves the option ON in the shared cache; the shared configure clears
    # it every time, and the test configure never passes it (its preset sets ON, and a -D would override the preset)
    check(bool(plain) and plain[0][2:3] == ["-DDOA4_RPO_TEST_BUILD=OFF"],
          f"np_build.bat configure: passes -DDOA4_RPO_TEST_BUILD=OFF right after the preset: {plain}")
    check(bool(test) and not any("DOA4_RPO_TEST_BUILD" in a for a in test[0]),
          f"np_build.bat configure-rpo-test: passes no DOA4_RPO_TEST_BUILD value: {test}")
    check(bool(plain) and bool(test) and test[0][3:] == plain[0][3:],
          f"np_build.bat configure-rpo-test: the same other -D values as configure: {test} vs {plain}")
    inh, out3 = calls_of(3, "configure", {"NP_PRESET": RPO_PRESET, "NP_FRESH": " --fresh", "NP_VERB": "configure-rpo-test"})
    check(bool(inh) and inh[0][:2] == ["--preset", "win-amd64-release"] and "--fresh" not in inh[0],
          f"np_build.bat configure with NP_* inherited from the caller: still the shared preset: {inh}\n{out3}")
    b_plain, out4 = calls_of(4, "build x1")
    b_test, out5 = calls_of(5, "build-rpo-test x1")
    check(bool(b_plain) and b_plain[0] == ["--build", "--preset", "win-amd64-release"], f"np_build.bat build: {b_plain}\n{out4}")
    check(bool(b_test) and b_test[0] == ["--build", "--preset", RPO_PRESET], f"np_build.bat build-rpo-test: {b_test}\n{out5}")
    b_bare, out6 = calls_of(6, "build")  # the bare form (docs/BUILDING.md: no snapshot tag)
    check(b_bare == [["--build", "--preset", "win-amd64-release"]], f"np_build.bat build (no tag): {b_bare}\n{out6}")
    # release plan Task 2 (f): the shared configure also clears DOA4_RPO_RELEASE (a refused ON configure leaves it in the
    # cache), right after the test option; the test configure passes it OFF too; the release configure is the test one's
    # mirror: its own preset, --fresh (DOA4_NETPLAY_VERSION is a cached value: a reused folder keeps an old version),
    # the test option OFF and no DOA4_RPO_RELEASE value (its preset sets ON; a -D would override it)
    check(bool(plain) and plain[0][3:4] == ["-DDOA4_RPO_RELEASE=OFF"],
          f"np_build.bat configure: passes -DDOA4_RPO_RELEASE=OFF after -DDOA4_RPO_TEST_BUILD=OFF: {plain}")
    check(bool(test) and test[0][3:4] == ["-DDOA4_RPO_RELEASE=OFF"],
          f"np_build.bat configure-rpo-test: passes -DDOA4_RPO_RELEASE=OFF right after --fresh: {test}")
    rel, out_r = calls_of(20, "configure-rpo-release")
    check(bool(rel) and rel[0][:4] == ["--preset", REL_PRESET, "--fresh", "-DDOA4_RPO_TEST_BUILD=OFF"],
          f"np_build.bat configure-rpo-release: --preset {REL_PRESET} --fresh -DDOA4_RPO_TEST_BUILD=OFF: {rel}\n{out_r}")
    check(bool(rel) and not any("DOA4_RPO_RELEASE" in a for a in rel[0]),
          f"np_build.bat configure-rpo-release: passes no DOA4_RPO_RELEASE value: {rel}")
    check(bool(plain) and bool(rel) and rel[0][4:] == plain[0][4:],
          f"np_build.bat configure-rpo-release: the same other -D values as configure: {rel} vs {plain}")
    # the DOA2U test-build options (fix 4 review I1; fix 5's DOA4_DOA2U_PORTRAIT_TEST): no preset sets them, so every
    # configure verb clears a cached ON
    check(all(bool(c) and all(w in c[0] for w in ("-DDOA4_DOA2U_TEST_NP=OFF", "-DDOA4_DOA2U_EYE_COUNTERS=OFF",
                                                  "-DDOA4_DOA2U_PORTRAIT_TEST=OFF", "-DDOA4_STAGES_TEST_NP=OFF"))
              for c in (plain, test, rel)),
          f"np_build.bat configure, configure-rpo-test, configure-rpo-release: all four DOA2U test options OFF: {plain} {test} {rel}")
    inh_r, out_ir = calls_of(21, "configure", {"NP_PRESET": REL_PRESET, "NP_FRESH": " --fresh", "NP_RPO_OFF": "",
                                                "NP_VERB": "configure-rpo-release"})
    check(bool(inh_r) and inh_r[0][:4] == ["--preset", "win-amd64-release", "-DDOA4_RPO_TEST_BUILD=OFF", "-DDOA4_RPO_RELEASE=OFF"]
          and "--fresh" not in inh_r[0],
          f"np_build.bat configure with the release verb's NP_* inherited from the caller: still the shared set: {inh_r}\n{out_ir}")
    b_rel, out_br = calls_of(22, "build-rpo-release x1")
    check(bool(b_rel) and b_rel[0] == ["--build", "--preset", REL_PRESET], f"np_build.bat build-rpo-release: {b_rel}\n{out_br}")
    # rollback target guard: DOA4_ROLLBACK_TARGET=1 is refused with configure-rpo-release and build-rpo-release
    for n, verb in ((23, "configure-rpo-release"), (24, "build-rpo-release")):
        got, out = calls_of(n, verb, {"DOA4_ROLLBACK_TARGET": "1"})
        rc = re.search(r"np_build_rc=(-?\d+)", out)
        check(got is None and "DOA4_ROLLBACK_TARGET=1 is not allowed" in out and rc is not None and rc.group(1) != "0",
              f"np_build.bat {verb} with DOA4_ROLLBACK_TARGET=1: refused before cmake: calls {got}, rc {rc and rc.group(1)}\n{out}")
    # review M6: any other verb (a typo of a known one, another case, none at all) is refused before cmake, never built
    for n, verb in enumerate(("configure-rpo", "biuld", "Configure", "build-rpo", "configure-rpo-test-x", "",
                              "configure-rpo-release-x", "build-rpo-releas"), 7):
        got, out = calls_of(n, verb)
        rc = re.search(r"np_build_rc=(-?\d+)", out)
        check(got is None and "np_build: refused: unknown verb" in out and rc is not None and rc.group(1) != "0",
              f"np_build.bat {verb!r}: refused before cmake, exit non-zero: calls {got}, rc {rc and rc.group(1)}\n{out}")
    # the snapshot (after cmake, which the stub ends) is read from the line: the preset's own folder
    lines = bat.decode("ascii").replace("\r\n", "\n").split("\n")
    check('set "BIN=%CD%\\out\\build\\%NP_PRESET%"' in lines, "np_build.bat: snapshots go to the preset's own folder")


def test_stage_refuses_a_used_folder_and_a_bad_tag(root):
    build = make_build(root, decoys=False)
    out = os.path.join(root, "staging")
    write(os.path.join(out, "old.txt"), b"left from an earlier run")
    code, text, out = stage(root, build)
    check(code == 1 and "not empty" in text, f"stage into a non-empty folder: refused: exit {code}\n{text}")
    check(staged_names(out) == ["old.txt"], f"stage into a non-empty folder: nothing added: {staged_names(out)}")
    for i, tag in enumerate(("netplay-v1.0", "netplay-v1.0.7/../x", "")):
        o = os.path.join(root, f"out_t{i}")
        code, text = run(STAGE, "--build", build, "--out", o, "--tag", tag, "--port-commit", PORT, "--sdk-commit", SDK)
        check(code == 1 and "--tag" in text, f"stage --tag {tag!r}: refused by the tag rule: exit {code}\n{text}")
        check(staged_names(o) == [], f"stage --tag {tag!r}: nothing staged: {staged_names(o)}")


def test_stage_changelog_refusals(root):
    # Task 13: no section for the tag's version, or no CHANGELOG file: refused with the clean message, nothing staged
    build = make_build(root, decoys=False)
    no_030 = CHANGELOG.replace("## 0.3.0 (2026-11-08)", "## 0.3.00 (2026-11-08)")  # a near miss, not 0.3.0's heading
    code, text, out = stage(root, build, changelog=no_030, out_name="out_nosec")
    check(code == 1 and "0.3.0" in text and "no section" in text and "Traceback" not in text,
          f"stage, no 0.3.0 section: refused with the message: exit {code}\n{text}")
    check(staged_names(out) == [], f"stage, no 0.3.0 section: nothing staged: {staged_names(out)}")
    missing = os.path.join(root, "no such CHANGELOG.md")
    code, text, out = stage(root, build, "--changelog", missing, changelog=None, out_name="out_nofile")
    check(code == 1 and "not found" in text and "Traceback" not in text,
          f"stage, no CHANGELOG file: refused with the message: exit {code}\n{text}")
    check(staged_names(out) == [], f"stage, no CHANGELOG file: nothing staged: {staged_names(out)}")


def test_stage_default_changelog(root):
    # called as the workflow calls it (no --changelog): the repository's CHANGELOG.md, here its 0.3.1 section
    build = make_build(root, decoys=False)
    code, text, out = stage(root, build, launcher=False, tag="alpha-v0.3.1", changelog=None)
    check(code == 0, f"stage alpha-v0.3.1 with the repository's CHANGELOG.md: exit {code}\n{text}")
    zp = os.path.join(out, "DOA4-alpha-v0.3.1-Windows-x64.zip")
    raw = b""
    if os.path.isfile(zp):
        with zipfile.ZipFile(zp) as z:
            raw = z.read("README-netplay.txt") if "README-netplay.txt" in z.namelist() else b""
    for needle in (b"What's new in 0.3.1:\r\n\r\n### New\r\n- Language and subtitles are saved",
                   b"### Notes\r\n- The first start after updating rebuilds the shader cache, so it is slower once.\r\n"):
        check(needle in raw, f"stage alpha-v0.3.1: README-netplay.txt carries {needle!r}\n{raw!r}")


# ---- the doa2u/ tree (DOA2U one-pick Task 6): tools/doa2u_stage.py, tools/game_bytes_check.py (its gate, once
# release_stage --doa2u, is tools/doa2u_asset.py's since the importer download plan: tests further below)

DSTAGE = os.path.join(TOOLS, "doa2u_stage.py")
GBC = os.path.join(TOOLS, "game_bytes_check.py")
IMPORTER = os.path.join(TOOLS, "doa2u_importer")
DOA3_IMPORTER = os.path.join(TOOLS, "doa3_importer")
# the nine derived templates (tools/doa2u_importer/data/templates.json), written out here so a misread table shows
TEMPLATES = ("model-template.tpr", "native-8216f2a4.bin", "native-822a9fbc.bin", "native-822aab6c.bin",
             "native-82c2b2b0.bin", "native-82c434b0.bin", "native-82c44a30.bin", "native-82c47650.bin",
             "native-82c4d000.bin")
# OP-SDD12: the allow-list, exact paths relative to doa2u/
ALLOW = ("engine/_internal/native/doa4_costume_probe.exe", "engine/_internal/native/doa4_costume_probe_rev1.exe",
         "engine/_internal/native/doa4_resource_binding_probe.exe",
         "engine/_internal/native/doa4_resource_binding_probe_rev1.exe", "engine/_internal/native/rexruntime.dll",
         "engine/_internal/native/rexgpu-xenos.dll", "engine/_internal/data/rig.json",
         "engine/_internal/data/source-inventory.json")


def rnd(seed, n):
    """n synthetic bytes fixed by seed (SHA-256 in counter mode): never game data."""
    out = bytearray()
    i = 0
    while len(out) < n:
        out += hashlib.sha256(f"{seed}/{i}".encode()).digest()
        i += 1
    return bytes(out[:n])


def tree_files(top):
    """{relative posix path: bytes} of every file under top ({} when top is missing)."""
    got = {}
    for dirpath, _dirs, files in os.walk(top):
        for name in files:
            p = os.path.join(dirpath, name)
            got[os.path.relpath(p, top).replace(os.sep, "/")] = read(p)
    return got


def put_tree(top, files):
    os.makedirs(top, exist_ok=True)
    for rel, data in files.items():
        write(os.path.join(top, *rel.split("/")), data)


def junction(link, target):
    """A directory junction (Windows; a symlink elsewhere). True when the link exists."""
    if os.name == "nt":
        subprocess.run(["cmd", "/d", "/c", "mklink", "/J", link, target], capture_output=True)
    else:
        os.symlink(target, link)
    return os.path.isdir(link)


def editor_files():
    f = {
        "DOA4CharacterEditor.exe": rnd("exe", 3000),
        "README.txt": b"Synthetic editor readme: the authors' credits stand-in\r\n",
        "notes-top.txt": b"a top-level file the stage never takes",
        "_internal/python/python.exe": rnd("python", 700),
        "_internal/python/Lib/os.py": b"# stand-in\n",
        "_internal/python/Lib/__pycache__/os.cpython-312.pyc": b"pyc stand-in",
        "_internal/python/Lib/site-packages/pkg/__pycache__/m.cpython-312.pyc": b"pyc stand-in 2",
        "_internal/native/rexruntime.dll": rnd("rex", 900),
        "_internal/data/rig.json": b"{\"rig\": 1}\n",
        "_internal/data/costumes.json": b"{}\n",
        "_internal/audio/LICENSE.txt": b"audio stand-in",
        "_internal/engine.zip": rnd("engine", 400),
        "_internal/worker.py": b"print('worker')\n",
    }
    for name in TEMPLATES:
        f["_internal/data/" + name] = rnd(name, 100)
    return f


def importer_files():
    return {
        "doa2u_importer/__init__.py": b"# importer stand-in\n",
        "doa2u_importer/cli.py": b"# cli\n",
        "doa2u_importer/data/version.json": b"{\"conversion_version\": 7, \"library_version\": 9}",
        "doa2u_importer/__pycache__/cli.cpython-314.pyc": b"pyc",
        "doa2u_importer/data/__pycache__/x.pyc": b"pyc",
        "doa3_importer/__init__.py": b"# doa3 importer stand-in\n",
        "doa3_importer/__main__.py": b"# doa3 main\n",
        "doa3_importer/data/version.json": b"{\"conversion_version\": 1, \"library_version\": 1}",
        "doa3_importer/__pycache__/main.cpython-314.pyc": b"pyc",
    }


def want_stage(ed, imp):
    """The tree the stage must build from an editor and an importer folder (lean layout: strips unused
    DOA4CharacterEditor.exe, _internal/native/, _internal/audio/, and unicorn.lib)."""
    want = {}
    for rel, data in ed.items():
        if rel == "README.txt" or (
                rel.startswith("_internal/")
                and not rel.lower().startswith("_internal/audio/")
                and not rel.lower().startswith("_internal/native/")
                and rel.rsplit("/", 1)[-1].lower() != "unicorn.lib"
                and "__pycache__" not in rel
                and not (rel.startswith("_internal/data/") and rel.rsplit("/", 1)[1] in TEMPLATES)):
            want["engine/" + rel] = data
    for rel, data in imp.items():
        if "__pycache__" not in rel:
            want["importer/" + rel] = data
    return want


def git_track(folder):
    """git init folder (when it is not one yet) and add every file under it to the index (git ls-files lists them)."""
    if not os.path.isdir(os.path.join(folder, ".git")):
        subprocess.run(["git", "init", "-q", folder], capture_output=True, check=True)
    subprocess.run(["git", "-C", folder, "add", "-A"], capture_output=True, check=True)


def dstage(root, ed=None, imp=None, out_name="doa2u", importer=True):
    ed_dir, imp_dir = os.path.join(root, "editor"), os.path.join(root, "importer_src")
    put_tree(ed_dir, editor_files() if ed is None else ed)
    put_tree(imp_dir, importer_files() if imp is None else imp)
    if importer:  # OP-SDD39 (B m3): the stage copies the files git tracks, so the fixture's folder is a repository
        git_track(imp_dir)
    out = os.path.join(root, out_name)
    # --importer and --doa3-importer name the package folders themselves, as their defaults tools/doa*_importer do
    args = ["--editor", ed_dir, "--out", out] + (
        ["--importer", os.path.join(imp_dir, "doa2u_importer"),
         "--doa3-importer", os.path.join(imp_dir, "doa3_importer")] if importer else [])
    code, text = run(DSTAGE, *args)
    return code, text, out


def test_doa2u_stage_layout(root):
    code, text, out = dstage(root)
    check(code == 0, f"doa2u_stage: exit {code}\n{text}")
    got, want = tree_files(out), want_stage(editor_files(), importer_files())
    check(sorted(got) == sorted(want), f"doa2u_stage: the tree is exactly {sorted(want)}:\n{sorted(got)}")
    for rel in want:
        check(got.get(rel) == want[rel], f"doa2u_stage: {rel} is a byte copy of its source")
    # where the game reads them (src/doa4_doa2u_import_flow.cpp: PythonExe, the cwd, BundledVersionFile)
    for rel in ("engine/README.txt", "engine/_internal/python/python.exe",
                "importer/doa2u_importer/__init__.py", "importer/doa2u_importer/data/version.json"):
        check(rel in got, f"doa2u_stage: {rel} is in the tree")
    check("engine/DOA4CharacterEditor.exe" not in got, "doa2u_stage: lean layout strips unused DOA4CharacterEditor.exe")
    check(not any(r.startswith("engine/_internal/native/") for r in got),
          f"doa2u_stage: lean layout strips _internal/native/: {sorted(got)}")
    check(not any(r.startswith("engine/_internal/audio/") for r in got), f"doa2u_stage: no _internal/audio/: {sorted(got)}")
    check(not any(r.endswith("notes-top.txt") for r in got), "doa2u_stage: a top-level file beside the exe is not taken")
    top = sorted(os.listdir(out)) if os.path.isdir(out) else []
    check(top == ["engine", "importer"], f"doa2u_stage: doa2u/ holds engine/ and importer/: {top}")


def test_doa2u_stage_no_templates(root):
    table = json.loads(read(os.path.join(IMPORTER, "data", "templates.json")).decode("utf-8"))
    names = tuple(sorted(e.get("name") for e in table.get("files", [])))
    check(names == tuple(sorted(TEMPLATES)), f"templates.json names the nine templates this suite names: {names}")
    code, text, out = dstage(root)
    got = tree_files(out)
    check(code == 0 and len(got) > 10, f"doa2u_stage: staged ({code}, {len(got)} files)\n{text}")
    hits = [r for r in got if r.rsplit("/", 1)[-1].lower() in TEMPLATES]
    check(hits == [], f"doa2u_stage: none of the nine template names is copied: {hits}")
    check("engine/_internal/data/rig.json" in got and "engine/_internal/data/costumes.json" in got,
          "doa2u_stage: the other data files beside the templates are copied")
    # a template name anywhere else in the tree refuses (it is not where the importer writes it, so it is game data)
    for i, rel in enumerate(("_internal/native/model-template.tpr", "_internal/data/sub/native-82c4d000.bin")):
        sub = os.path.join(root, f"elsewhere{i}")
        ed = editor_files()
        ed[rel] = b"a template stand-in in the wrong place"
        code, text, out = dstage(sub, ed=ed)
        check(code == 1 and rel.rsplit("/", 1)[1] in text and "template" in text,
              f"doa2u_stage, a template at {rel}: refused, naming it: exit {code}\n{text}")
        check(tree_files(out) == {}, f"doa2u_stage, a template at {rel}: nothing staged")


def test_doa2u_stage_no_pycache(root):
    code, text, out = dstage(root)
    got = tree_files(out)
    check(code == 0 and len(got) > 10, f"doa2u_stage: staged ({code}, {len(got)} files)\n{text}")
    check(not any("__pycache__" in r for r in got), f"doa2u_stage: no __pycache__ copied: {[r for r in got if '__pycache__' in r]}")
    dirs = [d for d, _sub, _f in os.walk(out) if os.path.basename(d) == "__pycache__"]
    check(dirs == [], f"doa2u_stage: no __pycache__ folder made: {dirs}")
    check("engine/_internal/python/Lib/os.py" in got and "importer/doa2u_importer/cli.py" in got,
          "doa2u_stage: the files beside each __pycache__ are copied")


def test_doa2u_stage_refusals(root):
    for i, (missing, needle) in enumerate((("_internal/python/python.exe", "python.exe"),
                                           ("README.txt", "README.txt"))):
        sub = os.path.join(root, f"miss{i}")
        ed = editor_files()
        del ed[missing]
        code, text, out = dstage(sub, ed=ed)
        check(code == 1 and needle in text and "missing" in text, f"doa2u_stage, no {missing}: refused naming it: exit {code}\n{text}")
        check(not os.path.exists(out) or os.listdir(out) == [], f"doa2u_stage, no {missing}: nothing staged")
    sub = os.path.join(root, "used")
    write(os.path.join(sub, "doa2u", "old.txt"), b"left from an earlier run")
    code, text, out = dstage(sub)
    check(code == 1 and "not empty" in text, f"doa2u_stage into a used folder: refused: exit {code}\n{text}")
    check(sorted(tree_files(out)) == ["old.txt"], "doa2u_stage into a used folder: nothing added")
    sub = os.path.join(root, "link")
    ed_dir = os.path.join(sub, "editor")
    put_tree(ed_dir, editor_files())
    write(os.path.join(sub, "elsewhere", "x.bin"), b"behind a link")
    if junction(os.path.join(ed_dir, "_internal", "linked"), os.path.join(sub, "elsewhere")):
        code, text, out = dstage(sub)
        check(code == 1 and "link" in text, f"doa2u_stage, a link in the editor folder: refused: exit {code}\n{text}")
        check(tree_files(out) == {}, "doa2u_stage, a link in the editor folder: nothing staged")
        os.rmdir(os.path.join(ed_dir, "_internal", "linked"))
    else:
        check(False, "doa2u_stage: could not make a junction for the link row")


def test_doa2u_stage_audio_case(root):
    # the audio/ rule compares case-folded: an _internal/Audio/ folder is skipped too (fix round 1, Minor 11)
    ed = {r: d for r, d in editor_files().items() if not r.startswith("_internal/audio/")}
    ed["_internal/Audio/LICENSE.txt"] = b"audio stand-in"
    ed["_internal/Audio/sub/codec.dll"] = rnd("codec", 90)
    code, text, out = dstage(root, ed=ed)
    got = tree_files(out)
    check(code == 0 and len(got) > 10, f"doa2u_stage with _internal/Audio/: staged ({code}, {len(got)} files)\n{text}")
    check(not any(r.lower().startswith("engine/_internal/audio/") for r in got),
          f"doa2u_stage: _internal/Audio/ is skipped like _internal/audio/: {[r for r in got if 'udio' in r]}")


def test_doa2u_stage_default_importer(root):
    code, text, out = dstage(root, importer=False)
    check(code == 0, f"doa2u_stage with the repository's importer: exit {code}\n{text}")
    vp = os.path.join(out, "importer", "doa2u_importer", "data", "version.json")
    src = read(os.path.join(IMPORTER, "data", "version.json"))
    check(os.path.isfile(vp) and read(vp) == src, f"doa2u_stage: version.json is the repository's, byte for byte")
    vp3 = os.path.join(out, "importer", "doa3_importer", "data", "version.json")
    src3 = read(os.path.join(DOA3_IMPORTER, "data", "version.json"))
    check(os.path.isfile(vp3) and read(vp3) == src3, f"doa2u_stage: doa3 version.json is the repository's, byte for byte")
    # OP-SDD39 (B m3): the files git tracks under tools/doa2u_importer and tools/doa3_importer (listed here by git itself)
    tracked2 = subprocess.run(["git", "-C", IMPORTER, "ls-files", "-z", "--", "."], capture_output=True,
                              check=True).stdout.decode("utf-8").split("\0")
    tracked3 = subprocess.run(["git", "-C", DOA3_IMPORTER, "ls-files", "-z", "--", "."], capture_output=True,
                              check=True).stdout.decode("utf-8").split("\0")
    want = {"importer/doa2u_importer/" + r: read(os.path.join(IMPORTER, *r.split("/"))) for r in tracked2 if r}
    want.update({"importer/doa3_importer/" + r: read(os.path.join(DOA3_IMPORTER, *r.split("/"))) for r in tracked3 if r})
    got = {r: d for r, d in tree_files(out).items() if r.startswith("importer/")}
    check(len(want) > 20 and sorted(got) == sorted(want) and all(got[r] == want[r] for r in want),
          f"doa2u_stage: importer/ is what git tracks of tools/doa2u_importer and tools/doa3_importer: {sorted(set(got) ^ set(want))}")


def test_doa2u_stage_untracked_left_out(root):
    # OP-SDD39 (final review B m3): a file git does not track (untracked or ignored) under the importer is never
    # copied, and the stage names it; a folder git does not know at all is refused (fail closed)
    imp = importer_files()
    ed_dir, imp_dir = os.path.join(root, "editor"), os.path.join(root, "importer_src")
    put_tree(ed_dir, editor_files())
    put_tree(imp_dir, imp)
    write(os.path.join(imp_dir, ".gitignore"), b"*.log\n")
    git_track(imp_dir)
    write(os.path.join(imp_dir, "doa2u_importer", "stray.bin"), b"an untracked file (game bytes, say)")
    write(os.path.join(imp_dir, "doa2u_importer", "data", "run.log"), b"an ignored file")
    out = os.path.join(root, "doa2u")
    code, text = run(DSTAGE, "--editor", ed_dir, "--out", out, "--importer", os.path.join(imp_dir, "doa2u_importer"),
                     "--doa3-importer", os.path.join(imp_dir, "doa3_importer"))
    got = tree_files(out)
    want = want_stage(editor_files(), imp)
    check(code == 0 and sorted(got) == sorted(want),
          f"doa2u_stage: only tracked importer files are staged: exit {code} {sorted(set(got) ^ set(want))}\n{text}")
    check("2 files under the importer that git does not track were left out" in text and "stray.bin" in text
          and "data/run.log" in text, f"doa2u_stage: the files left out are named:\n{text}")
    bare = os.path.join(root, "bare")
    put_tree(bare, imp)
    code, text = run(DSTAGE, "--editor", ed_dir, "--out", os.path.join(root, "doa2u_bare"), "--importer",
                     os.path.join(bare, "doa2u_importer"))
    check(code == 1 and "git" in text and not os.path.exists(os.path.join(root, "doa2u_bare")),
          f"doa2u_stage: an importer folder git does not track is refused: exit {code}\n{text}")


# ---- tools/game_bytes_check.py ------------------------------------------------------------------------------------

def gbc(root, tree, games, *extra, bits=20, name="check.json", pins=None):
    """pins: None = the repository's third-party list (the default), or [(path, bytes pinned, source)] written to a
    list file beside the report and passed with --third-party (fix round 2, OP-SDD18 (b))."""
    out = os.path.join(root, name)
    args = ["--tree", tree, "--out", out, "--filter-bits-log2", str(bits)]
    if pins is not None:
        lp = os.path.join(root, name + ".pins.json")
        write(lp, json.dumps({"files": [{"path": p, "size": len(b), "sha256": hashlib.sha256(b).hexdigest(),
                                         "source": s} for p, b, s in pins]}).encode("utf-8"))
        args += ["--third-party", lp]
    for g in games:
        args += ["--game", g]
    code, text = run(GBC, *args, *extra)
    rep = {}
    if os.path.isfile(out):
        try:
            rep = json.loads(read(out).decode("utf-8"))
        except ValueError:
            rep = {}
    return code, text, rep


def by_path(rep, key):
    return {e.get("path"): e for e in rep.get(key, []) if isinstance(e, dict)}


def runs_of(entry):
    return [(r.get("offset"), r.get("length"), r.get("game"), r.get("game_offset")) for r in (entry or {}).get("runs", [])]


def base_tree():
    return {"engine/_internal/python/python.exe": rnd("py", 300), "engine/README.txt": b"readme\n"}


def afs_bytes(entries):
    """A synthetic AFS: 'AFS\\0', count, (offset, size) per entry, the entries 16-byte aligned after the table."""
    pos = (8 + 8 * len(entries) + 15) // 16 * 16
    table, body = b"", b""
    for e in entries:
        table += struct.pack("<II", pos + len(body), len(e))
        body += e + b"\xa5" * ((16 - len(e) % 16) % 16)
    head = b"AFS\0" + struct.pack("<I", len(entries)) + table
    return head + b"\x5a" * (pos - len(head)) + body


def test_gbc_rolling_hash(root):
    m = load("game_bytes_check")
    check((m.PRIME, m.CHUNK, m.FILTER_BITS_LOG2, m.PROBES, m.RUN_CAP) == ((1 << 61) - 1, 64, 33, 3, 50),
          f"check: the pinned constants (P = 2^61-1, 64-byte chunks, 2^33 filter bits, 3 probes, 50 runs): "
          f"{(m.PRIME, m.CHUNK, m.FILTER_BITS_LOG2, m.PROBES, m.RUN_CAP)}")
    check(tuple(sorted(m.ALLOW_LIST)) == tuple(sorted(ALLOW)), f"check: the allow-list is OP-SDD12's eight paths: {m.ALLOW_LIST}")
    data = b"\xff" * 70 + rnd("roll", 1000) + b"\x00" * 70
    for prime in (m.PRIME, 251):
        seen = []
        m.slide(data, bytearray(b"\xff"), 0, 1, prime, lambda pos, h: seen.append((pos, h)))
        want = [(p, int.from_bytes(data[p:p + 64], "big") % prime) for p in range(len(data) - 63)]
        diff = next((i for i, (a, b) in enumerate(zip(seen, want)) if a != b), None)
        check(seen == want, f"check: the rolling hash equals int.from_bytes(window) % {prime} at every position, 0 and "
                            f"the last included: {len(seen)} of {len(want)}, first difference at {diff}")
    seen = []
    m.slide(data[:63], bytearray(b"\xff"), 0, 1, m.PRIME, lambda pos, h: seen.append(pos))
    check(seen == [], "check: a 63-byte file has no window")
    check(m.chunk_hash(data[5:69]) == int.from_bytes(data[5:69], "big") % m.PRIME, "check: chunk_hash is int.from_bytes % P")


def test_gbc_whole_file(root):
    gdir = os.path.join(root, "game")
    g1, e0, e2 = rnd("g1", 40), rnd("e0", 300), rnd("e2", 50)
    write(os.path.join(gdir, "g1.bin"), g1)
    write(os.path.join(gdir, "arch.afs"), afs_bytes([e0, b"", e2]))
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), "engine/_internal/small.bin": g1, "engine/_internal/ent.bin": e2,
                    "engine/_internal/empty.txt": b"", "engine/_internal/data/rig.json": e0})
    code, text, rep = gbc(root, tree, [gdir])
    check(code == 1 and rep.get("verdict") == "refused", f"check, whole-file copies: refused (exit 1): exit {code}\n{text}")
    ref = by_path(rep, "refused")
    check(sorted(ref) == ["engine/_internal/ent.bin", "engine/_internal/small.bin"],
          f"check, whole-file copies: exactly the two copies refuse (the empty file does not): {sorted(ref)}")
    check(ref.get("engine/_internal/small.bin", {}).get("whole_file") == [os.path.normpath(os.path.join(gdir, "g1.bin"))],
          f"check: a 40-byte copy of a game file is a whole-file hit naming it: {ref.get('engine/_internal/small.bin')}")
    check(ref.get("engine/_internal/ent.bin", {}).get("whole_file") == [os.path.normpath(os.path.join(gdir, "arch.afs")) + "#2"],
          f"check: a copy of AFS entry 2 is a whole-file hit naming the entry: {ref.get('engine/_internal/ent.bin')}")
    al = by_path(rep, "allow_listed")
    check(al.get("engine/_internal/data/rig.json", {}).get("whole_file") == [os.path.normpath(os.path.join(gdir, "arch.afs")) + "#0"],
          f"check: an allow-listed copy of entry 0 is reported, not refused: {al.get('engine/_internal/data/rig.json')}")


def test_gbc_aligned_chunk(root):
    G = rnd("G", 4096)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), "engine/_internal/a.bin": rnd("a0", 64) + G[128:192] + rnd("a1", 64)})
    code, text, rep = gbc(root, tree, [g])
    check(code == 1 and rep.get("verdict") == "refused", f"check, a 64-byte aligned copy: refused: exit {code}\n{text}")
    ref = by_path(rep, "refused")
    a = ref.get("engine/_internal/a.bin")
    check(sorted(ref) == ["engine/_internal/a.bin"] and runs_of(a) == [(64, 64, os.path.normpath(g), 128)]
          and (a or {}).get("run_count") == 1 and (a or {}).get("matched_bytes") == 64,
          f"check, a 64-byte aligned copy: one run (64, 64, g.bin, 128): {ref}")


def test_gbc_unaligned(root):
    G, G2 = rnd("G", 4096), rnd("G2", 660)
    g, g2 = os.path.join(root, "game", "g.bin"), os.path.join(root, "game", "g2.bin")
    write(g, G)
    write(g2, G2)
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(),
                    "engine/_internal/u.bin": rnd("u0", 3) + G[320:450] + rnd("u1", 200),    # offset 3, 130 bytes
                    "engine/_internal/v.bin": rnd("v0", 5) + G[100:227] + rnd("v1", 100),    # 127 bytes, unaligned in G
                    "engine/_internal/w.bin": rnd("w0", 9) + G[1025:1151] + rnd("w1", 100),  # 126 bytes: below the minimum
                    "engine/_internal/t.bin": rnd("t0", 7) + G2[590:660] + rnd("t1", 50),    # the last 70 bytes of g2
                    "engine/_internal/x.bin": G[192:256]})                                   # a 64-byte file
    code, text, rep = gbc(root, tree, [os.path.join(root, "game")])
    ref = by_path(rep, "refused")
    check(code == 1 and sorted(ref) == ["engine/_internal/t.bin", "engine/_internal/u.bin", "engine/_internal/v.bin",
                                        "engine/_internal/x.bin"], f"check, unaligned copies: refused u, v, t, x: exit {code} {sorted(ref)}\n{text}")
    ng, ng2 = os.path.normpath(g), os.path.normpath(g2)
    check(runs_of(ref.get("engine/_internal/u.bin")) == [(3, 128, ng, 320)], f"check: the copy at offset 3 is found: {ref.get('engine/_internal/u.bin')}")
    check(runs_of(ref.get("engine/_internal/v.bin")) == [(33, 64, ng, 128)], f"check: a 127-byte copy from an unaligned game offset is found: {ref.get('engine/_internal/v.bin')}")
    check(runs_of(ref.get("engine/_internal/t.bin")) == [(13, 64, ng2, 596)], f"check: a copy of a game file's last bytes is found (the tail chunk): {ref.get('engine/_internal/t.bin')}")
    check(runs_of(ref.get("engine/_internal/x.bin")) == [(0, 64, ng, 192)], f"check: a 64-byte packaged file is slid: {ref.get('engine/_internal/x.bin')}")


def test_gbc_allow_list(root):
    G = rnd("GA", 8192)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    files = base_tree()
    for i, rel in enumerate(ALLOW):
        files[rel] = rnd(f"pre{i}", 10) + G[i * 512:i * 512 + 200] + rnd(f"post{i}", 30)
    tree = os.path.join(root, "tree")
    put_tree(tree, files)
    code, text, rep = gbc(root, tree, [g])
    check(code == 0 and rep.get("verdict") == "pass" and rep.get("refused") == [],
          f"check, hits only in the eight allow-listed files: pass (exit 0): exit {code}\n{text}")
    al = by_path(rep, "allow_listed")
    for i, rel in enumerate(ALLOW):
        e = al.get(rel) or {}
        check(runs_of(e) == [(10, 192, os.path.normpath(g), i * 512)] and e.get("run_count") == 1 and e.get("matched_bytes") == 192,
              f"check: {rel} is reported with one run and 192 matched bytes: {e}")
    # the same names elsewhere are not on the list: they refuse, and the allow-listed hits are still only reported
    decoys = ("engine/_internal/rexruntime.dll", "engine/_internal/native/sub/rig.json",
              "engine/_internal/native/rexruntime.dll.bak", "importer/engine/_internal/data/rig.json")
    for rel in decoys:
        files[rel] = rnd("d" + rel, 20) + G[5000:5200]
    tree2 = os.path.join(root, "tree2")
    put_tree(tree2, files)
    code, text, rep = gbc(root, tree2, [g], name="check2.json")
    check(code == 1 and sorted(by_path(rep, "refused")) == sorted(decoys),
          f"check: allow-listed names in other places refuse: exit {code} {sorted(by_path(rep, 'refused'))}\n{text}")
    check(sorted(by_path(rep, "allow_listed")) == sorted(ALLOW), f"check: the eight are still reported: {sorted(by_path(rep, 'allow_listed'))}")


def test_gbc_filter_false_hit(root):
    G = rnd("GF", 8192)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    files = {**base_tree(), "engine/_internal/r.bin": rnd("r", 4096)}
    tree = os.path.join(root, "tree")
    put_tree(tree, files)
    positions = sum(len(d) - 63 for d in files.values() if len(d) >= 64)
    for i, extra in enumerate(((), ("--prime", "251"))):
        # a 1-bit filter: every window is a candidate; with P = 251 most candidates also share a game chunk's hash
        code, text, rep = gbc(root, tree, [g], *extra, bits=0, name=f"check{i}.json")
        st = rep.get("stats", {})
        check(code == 0 and rep.get("verdict") == "pass", f"check, a filter that always hits {extra}: no real match, pass: exit {code}\n{text}")
        check(st.get("candidates") == positions and st.get("confirmed_windows") == 0,
              f"check, filter always hits {extra}: {positions} candidates, 0 confirmed: {st}")
    files["engine/_internal/s.bin"] = rnd("s0", 17) + G[640:840]
    put_tree(tree, files)
    code, text, rep = gbc(root, tree, [g], "--prime", "251", bits=0, name="check9.json")
    check(code == 1 and sorted(by_path(rep, "refused")) == ["engine/_internal/s.bin"],
          f"check, the same tiny filter and prime still find a real copy: exit {code}\n{text}")


def test_gbc_low_info(root):
    p16 = rnd("p16", 16) * 8     # 128 bytes repeating every 16 bytes: content, never skipped
    G = rnd("L0", 640) + b"\0" * 4096 + b"ABCDEFGH" * 512 + b"AB" * 2048 + rnd("L1", 640) + p16 + rnd("L4", 64)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(),
                    "engine/_internal/pad.dll": b"\0" * 4096 + b"ABCDEFGH" * 100 + b"\xcc" * 500 + b"AB" * 300 + rnd("L2", 50),
                    "engine/_internal/p16.dll": rnd("L3", 11) + p16 + rnd("L5", 40)})
    for bits in (20, 0):
        code, text, rep = gbc(root, tree, [g], bits=bits, name=f"check{bits}.json")
        st = rep.get("stats", {})
        check(code == 1 and sorted(by_path(rep, "refused")) == ["engine/_internal/p16.dll"],
              f"check (filter 2^{bits}): padding and period-8 runs do not refuse, a period-16 copy does: exit {code} "
              f"{sorted(by_path(rep, 'refused'))}\n{text}")
        check(st.get("game_low_info_period", 0) >= 192, f"check: the game side's period chunks are counted: {st}")
    check(st.get("packaged_low_info_period", 0) >= 4096 - 63, f"check (filter 2^0): the packaged side's period windows are skipped and counted: {st}")


def sparse(n_fill, others, fill=0):
    """A 64-byte chunk: n_fill bytes of `fill`, and `others` (distinct, not fill) spread over every 4th position, then
    position 2, 6, ... (fix round 1, OP-SDD17)."""
    c = bytearray([fill]) * 64
    spots = list(range(0, 64, 4)) + list(range(2, 64, 4))
    assert len(others) == 64 - n_fill and len(set(others)) == len(others) and fill not in others
    for pos, v in zip(spots, others):
        c[pos] = v
    return bytes(c)


X63 = sparse(63, [7])
X48 = sparse(48, list(range(1, 17)))
# OP-SDD19: X47's 17 other bytes are not arithmetic (1..17 at stride 4 read as a u32 ramp at phase 3, "progression"),
# so no low-information reason catches it and the 47/48 majority edge stays a separating row
X47 = sparse(47, [1, 2, 4, 7, 11, 16, 22, 29, 37, 46, 56, 67, 79, 92, 106, 121, 137])


def test_gbc_low_info_helper(root):
    m = load("game_bytes_check")
    check(getattr(m, "LOW_INFO_MAJORITY", None) == 48, f"check: LOW_INFO_MAJORITY is 48 (OP-SDD17): {getattr(m, 'LOW_INFO_MAJORITY', None)}")
    want = [(b"\0" * 64, "period"), (b"AB" * 32, "period"), (rnd("p8", 8) * 8, "period"), (X63, "majority"),
            (X48, "majority"), (sparse(48, list(range(101, 117)), fill=0xCC), "majority"), (X47, None),
            (rnd("p16", 16) * 4, None), (rnd("plain", 64), None)]
    got = [(c, m.low_info(c)) for c, _w in want]
    check(got == want, f"check: low_info gives the reason per chunk: {[r for _c, r in got]} want {[r for _c, r in want]}")
    h = m.chunk_hash(rnd("ph", 64))
    check(m.probe_bits(h, (1 << 33) - 1, 3) == [(h + i * ((h >> 29) | 1)) & ((1 << 33) - 1) for i in range(3)],
          "check: probe_bits is the double-hashing formula the slide probes with")


def test_gbc_low_info_majority(root):
    # 63 equal bytes + 1 and exactly 48 equal bytes + 16 others are skipped on both sides; 47 + 17 is content
    G = rnd("M0", 640) + X63 + rnd("M1", 64) + X48 + rnd("M2", 64) + X47 + rnd("M3", 640)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), "engine/_internal/m63.dll": rnd("a", 5) + X63 + rnd("b", 30),
                    "engine/_internal/m48.dll": rnd("c", 9) + X48 + rnd("d", 30),
                    "engine/_internal/m47.dll": rnd("e", 13) + X47 + rnd("f", 30)})
    for bits in (20, 0):
        code, text, rep = gbc(root, tree, [g], bits=bits, name=f"check{bits}.json")
        ref = by_path(rep, "refused")
        st = rep.get("stats", {})
        check(code == 1 and sorted(ref) == ["engine/_internal/m47.dll"],
              f"check (filter 2^{bits}): the 63+1 and 48+16 chunks do not refuse, the 47+17 chunk does: exit {code} {sorted(ref)}\n{text}")
        check(runs_of(ref.get("engine/_internal/m47.dll")) == [(13, 64, os.path.normpath(g), 896)],
              f"check (filter 2^{bits}): the 47+17 chunk is found where it was copied: {ref.get('engine/_internal/m47.dll')}")
        check(st.get("game_low_info_majority") == 2 and st.get("game_low_info_period") == 0,
              f"check (filter 2^{bits}): the game side counts 2 majority chunks, 0 period: {st}")
    check(st.get("packaged_low_info_majority", 0) >= 2, f"check (filter 2^0): the packaged side counts its majority windows: {st}")


def test_gbc_run_cap(root):
    G = rnd("C", 64 * 130)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    body = b"".join(rnd(f"gap{k}", 64) + G[k * 128:k * 128 + 64] for k in range(60))
    tree = os.path.join(root, "tree")
    pinned = "engine/_internal/python/DLLs/cap.pyd"
    put_tree(tree, {**base_tree(), "engine/_internal/c.bin": body, "engine/_internal/data/rig.json": body,
                    pinned: body})
    code, text, rep = gbc(root, tree, [g], pins=[(pinned, body, "test source")])
    # fix round 2, OP-SDD18 (d): a refused file lists every run; allow-listed and pinned files keep RUN_CAP = 50
    e = by_path(rep, "refused").get("engine/_internal/c.bin") or {}
    check(code == 1 and e.get("run_count") == 60 and len(e.get("runs", [])) == 60 and e.get("matched_bytes") == 3840,
          f"check: a refused file: 60 runs counted, all 60 listed, 3840 bytes matched: exit {code} {e.get('run_count')} {len(e.get('runs', []))} {e.get('matched_bytes')}")
    check(runs_of(e)[:2] == [(64, 64, os.path.normpath(g), 0), (192, 64, os.path.normpath(g), 128)]
          and runs_of(e)[-1] == (64 + 59 * 128, 64, os.path.normpath(g), 59 * 128),
          f"check: runs are listed in packaged order, the last one included: {runs_of(e)[:2]} {runs_of(e)[-1:]}")
    for key, rel in (("allow_listed", "engine/_internal/data/rig.json"), ("third_party", pinned)):
        a = by_path(rep, key).get(rel) or {}
        check(a.get("run_count") == 60 and len(a.get("runs", [])) == 50 and a.get("matched_bytes") == 3840,
              f"check: {key} {rel}: 60 runs counted, 50 listed: {a.get('run_count')} {len(a.get('runs', []))} {a.get('matched_bytes')}")


def test_gbc_links_and_usage(root):
    G = rnd("J", 1000)
    target = os.path.join(root, "target")
    write(os.path.join(target, "g.bin"), G)
    gdir = os.path.join(root, "game")
    write(os.path.join(gdir, "other.bin"), rnd("other", 500))
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), "engine/_internal/j.bin": G[0:300], "engine/_internal/k.bin": G})
    link = os.path.join(gdir, "link")
    if not junction(link, target):
        check(False, "check: could not make a junction for the link rows")
        return
    code, text, rep = gbc(root, tree, [gdir], name="c1.json")
    check(code == 0 and rep.get("verdict") == "pass", f"check: a junction under a game root is not followed: exit {code}\n{text}")
    check([os.path.normpath(p) for p in rep.get("game_links_skipped", [])] == [os.path.normpath(link)] and "link" in text,
          f"check: the skipped junction is named: {rep.get('game_links_skipped')}\n{text}")
    check([e.get("path") for e in rep.get("game", [])] == [os.path.normpath(os.path.join(gdir, "other.bin"))],
          f"check: the game side read is other.bin only: {rep.get('game')}")
    code, text, rep = gbc(root, tree, [target], name="c2.json")
    check(code == 1 and sorted(by_path(rep, "refused")) == ["engine/_internal/j.bin", "engine/_internal/k.bin"],
          f"check (control): the same bytes given directly refuse: exit {code}\n{text}")
    code, text, rep = gbc(root, tree, [link], name="c3.json")
    check(code == 2 and rep == {}, f"check: a junction given as a game root is a usage error (exit 2), no report: exit {code}\n{text}")
    os.rmdir(link)
    tlink = os.path.join(tree, "engine", "linked")
    if junction(tlink, target):
        code, text, rep = gbc(root, tree, [gdir], name="c4.json")
        check(code == 2 and rep == {} and "link" in text, f"check: a link in the packaged tree is an error (exit 2): exit {code}\n{text}")
        os.rmdir(tlink)
    code, text, rep = gbc(root, tree, [os.path.join(root, "no such game")], name="c5.json")
    check(code == 2 and rep == {}, f"check: a missing game path is exit 2: exit {code}\n{text}")
    code, text, rep = gbc(root, tree, [], name="c6.json")
    check(code == 2 and rep == {}, f"check: no game side is exit 2: exit {code}\n{text}")
    write(os.path.join(root, "c7.json"), b"an earlier report")
    code, text, rep = gbc(root, tree, [gdir], name="c7.json")
    check(code == 2 and read(os.path.join(root, "c7.json")) == b"an earlier report",
          f"check: an existing --out is refused and kept (exit 2): exit {code}\n{text}")


def test_gbc_report_files(root):
    files = {**base_tree(), "engine/_internal/données.txt": b"x" * 10, "engine/_internal/Zed.bin": rnd("z", 99),
             "engine/_internal/a.bin": rnd("a", 1), "importer/doa2u_importer/data/version.json": b"{}"}
    tree = os.path.join(root, "tree")
    put_tree(tree, files)
    g = os.path.join(root, "game", "g.bin")
    write(g, rnd("gg", 2000))
    code, text, rep = gbc(root, tree, [g])
    want = [{"path": r, "size": len(files[r]), "sha256": hashlib.sha256(files[r]).hexdigest()}
            for r in sorted(files, key=lambda r: r.encode("utf-8"))]
    check(code == 0 and rep.get("verdict") == "pass" and rep.get("files") == want,
          f"check: the report lists every tree file (path, size, sha256) in bytewise order: exit {code}\n{rep.get('files')}\n{want}\n{text}")
    check(rep.get("game") == [{"path": os.path.normpath(g), "size": 2000, "sha256": hashlib.sha256(read(g)).hexdigest()}],
          f"check: the report lists the game side read: {rep.get('game')}")
    check("peak" in text and "packaged" in text and "game" in text, f"check: progress lines name the side and the peak:\n{text}")
    check("lower bound" in str(rep.get("notes", "")), f"check: the report says run_count and matched_bytes are lower bounds: {rep.get('notes')}")


def test_gbc_internal_error_exit2(root):
    # any exception is exit 2 with its traceback, never 1 (the refused code), and no report (fix round 1, Minor 4)
    m = load("game_bytes_check")
    tree = os.path.join(root, "tree")
    put_tree(tree, base_tree())
    g = os.path.join(root, "game", "g.bin")
    write(g, rnd("ie", 500))
    out = os.path.join(root, "check.json")

    def boom(self):
        raise RuntimeError("forced for the test")

    m.Check.run = boom
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
        try:
            code = m.main(["--tree", tree, "--game", g, "--out", out, "--filter-bits-log2", "10"])
        except Exception as e:  # the defect this row exists for: the check below still runs and fails
            code = f"raised {e!r}"
    text = buf.getvalue()
    check(code == 2 and "Traceback" in text and "forced for the test" in text and not os.path.exists(out),
          f"check: an unexpected exception exits 2 with its traceback and no report: exit {code}\n{text}")


# ---- fix round 2 (OP-SDD18): progression and runs, accepted windows, the third-party pins -------------------------

def prog_model(c):
    """{(width, order, phase)} at which the 64-byte chunk c is a constant-step word sequence, read from the ruling's
    text (OP-SDD18 (a)): words of 1, 2 or 4 bytes read from c[p:], whole words only, at least 3, every neighbour
    difference equal mod 2^(8w)."""
    out = set()
    for w in (1, 2, 4):
        for order in ("little", "big"):
            if w == 1 and order == "big":
                continue
            for p in range(w):
                ws = [int.from_bytes(c[i:i + w], order) for i in range(p, len(c) - w + 1, w)]
                if len(ws) >= 3 and len({(b - a) % (1 << (8 * w)) for a, b in zip(ws, ws[1:])}) == 1:
                    out.add((w, order, p))
    return out


def words(values, width, order):
    return b"".join((v % (1 << (8 * width))).to_bytes(width, order) for v in values)


# row 3: each chunk with the properties its model set must have ("phase>0": no phase-0 reading; "big only": no
# little-endian reading). The free bytes 5a/a5 and 11 22 33/44 break phase 0, and the carries break the other byte
# order, so the rows that only a phase-1/3 reading or only the BE order skips exist (the mutants' separating inputs)
PROG = {
    "u8 step 3": (bytes((7 + 3 * i) & 255 for i in range(64)), ()),
    "u16 LE step 1 at phase 0": (words(range(0x01F8, 0x01F8 + 32), 2, "little"), ()),
    "u16 BE step 1 at phase 1 (the editor's 01 03 01 04 shape)":
        (b"\x5a" + words(range(0x0103, 0x0103 + 31), 2, "big") + b"\xa5", ("phase>0",)),
    "u16 BE step 1 at phase 1 across a carry":
        (b"\x5a" + words(range(0x01F8, 0x01F8 + 31), 2, "big") + b"\xa5", ("phase>0", "big only")),
    "u16 wrapping through 0xFFFF to 0x0000": (words(range(0xFFF0, 0xFFF0 + 32), 2, "little"), ()),
    "u16 step 0xFFFF (negative)": (words(range(0x0110, 0x0110 - 32, -1), 2, "little"), ()),
    "u32 BE at phase 3": (b"\x11\x22\x33" + words(range(0xFFF8, 0xFFF8 + 15), 4, "big") + b"\x44",
                          ("phase>0", "big only")),
    "u32 LE step 0x01010101": (words(range(0x04030201, 0x04030201 + 16 * 0x01010101, 0x01010101), 4, "little"), ()),
    # every byte of these words moves, so the pre-check sees it only through its low bytes (class 2, after the free
    # byte at 2): the separating row for a pre-check that keeps the first element of a class (mutant F2PRES)
    "u32 BE at phase 3, step 0x0F1E2D3B": (b"\x11\x22\x33" + words(range(0x12345678, 0x12345678 + 15 * 0x0F1E2D3B,
                                                                          0x0F1E2D3B), 4, "big") + b"\x44",
                                          ("phase>0", "big only", "low bytes only")),
}
P4X = bytearray(PROG["u16 LE step 1 at phase 0"][0])
P4X[31] ^= 0x40          # row 4: one byte changed in the middle
P4X = bytes(P4X)
R3 = b"\xff" * 24 + b"\0" * 32 + b"\xff" * 8   # row 5: 3 runs (the editor's 0x6199a8 shape)
R2 = b"\xff" * 32 + b"\0" * 32                 # 2 runs (the editor's 0x6199a0 shape)
R4 = (b"\xff" * 16 + b"\0" * 16) * 2           # 4 runs: content
STUB = bytes.fromhex("0e1fba0e00b409cd21b8014ccd21") + b"This program cannot be run in DOS mode.\r\r\n$" + bytes(7)
STUB_NAME = "MS-DOS stub (linker standard)"
TIGHT = bytes(1 + (p - 1) // 2 if p % 2 and p < 32 else 0xCC for p in range(64))  # 48 x CC, 16 others at 1, 3, .. 31


def test_gbc_low_info_reasons(root):
    m = load("game_bytes_check")
    for name, (c, want) in PROG.items():
        got = prog_model(c)
        ok = bool(got) and ("phase>0" not in want or all(p > 0 for _w, _o, p in got))
        ok = ok and ("big only" not in want or all(o == "big" for _w, o, _p in got))
        ok = ok and ("low bytes only" not in want or [m._u8_constant_step(c[r::4][1:-1]) for r in range(4)]
                     == [False, False, True, False] and not m._u8_constant_step(c[2::4]))
        check(len(c) == 64 and ok, f"check: row 3 fixture {name}: the model's (width, order, phase) set {sorted(got)} "
                                   f"is non-empty and {want}")
        check(m.low_info(c) == "progression", f"check: {name} is skipped as progression: {m.low_info(c)!r}")
    check(prog_model(P4X) == set() and m.low_info(P4X) is None,
          f"check: a progression with one byte changed is content: model {prog_model(P4X)}, low_info {m.low_info(P4X)!r}")
    want = [(R3, "runs"), (R2, "runs"), (R4, None), (TIGHT, "majority"), (STUB, None),
            # the fixed order: period before progression (step 0), majority before progression (X48 is a u32 ramp)
            (b"\x05" * 64, "period"), (X48, "majority")]
    got = [m.low_info(c) for c, _w in want]
    check(got == [w for _c, w in want], f"check: runs, the tight majority chunk, the stub and the order: {got}")
    check(prog_model(b"\x05" * 64) and prog_model(X48) and not prog_model(R3) and not prog_model(R4),
          f"check: the order rows are progressions to the model, the runs rows are not")
    a = int.from_bytes(TIGHT, "big")
    check(TIGHT.count(0xCC) == 48 and (a ^ (a >> 8)).to_bytes(64, "big").count(0) == m._EQUAL_PAIRS_MIN,
          "check: the tight majority chunk sits exactly at the neighbour-pair bound")
    for c in [c for c, _w in PROG.values()] + [P4X, R3, R2, R4, TIGHT, STUB, X48, X47, X63, rnd("lr", 64)]:
        full = m._progression(c)
        check(full == bool(prog_model(c)) and (m._maybe_progression(c) or not full),
              f"check: _progression equals the model and the pre-check never drops one: {c.hex()}")
    check((m.LOW_INFO_RUNS, m.PROGRESSION_WIDTHS) == (3, (1, 2, 4)), f"check: OP-SDD18 constants: {m.LOW_INFO_RUNS}")


def test_gbc_progression_runs(root):
    # rows 3-5 through the whole check: the skipped chunks on both sides, the near-misses indexed and found
    skipped = [c for c, _w in PROG.values()] + [R3, R2]
    G = rnd("PR", 640)
    at = {}
    for k, c in enumerate(skipped + [P4X, R4]):
        at[c] = len(G)
        G += c + rnd(f"sp{k}", 64)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    files = {**base_tree()}
    for k, c in enumerate(skipped):
        files[f"engine/_internal/low{k}.dll"] = rnd(f"pre{k}", 5 + k) + c + rnd(f"post{k}", 30)
    files["engine/_internal/p4x.dll"] = rnd("p4x", 9) + G[at[P4X] - 30:at[P4X] + 97]   # a 127-byte copy around it
    files["engine/_internal/r4.dll"] = rnd("r4", 11) + R4 + rnd("r4b", 30)
    tree = os.path.join(root, "tree")
    put_tree(tree, files)
    for bits in (20, 0):
        code, text, rep = gbc(root, tree, [g], bits=bits, name=f"check{bits}.json")
        ref = by_path(rep, "refused")
        st = rep.get("stats", {})
        check(code == 1 and sorted(ref) == ["engine/_internal/p4x.dll", "engine/_internal/r4.dll"],
              f"check (filter 2^{bits}): progressions and 2-3 runs do not refuse; the changed ramp and 4 runs do: "
              f"exit {code} {sorted(ref)}\n{text}")
        check(runs_of(ref.get("engine/_internal/p4x.dll")) == [(39, 64, os.path.normpath(g), at[P4X])]
              and runs_of(ref.get("engine/_internal/r4.dll")) == [(11, 64, os.path.normpath(g), at[R4])],
              f"check (filter 2^{bits}): found where copied: {ref}")
        check((st.get("game_low_info_progression"), st.get("game_low_info_runs"), st.get("game_low_info_period"),
               st.get("game_low_info_majority")) == (len(PROG), 2, 0, 0),
              f"check (filter 2^{bits}): the game side counts {len(PROG)} progression, 2 runs, 0 period, 0 majority: {st}")
    check(st.get("packaged_low_info_progression", 0) >= len(PROG) and st.get("packaged_low_info_runs", 0) >= 2,
          f"check (filter 2^0): the packaged side drops its progression and runs candidates: {st}")


def test_gbc_accepted_windows(root):
    m = load("game_bytes_check")
    check(getattr(m, "ACCEPTED_WINDOWS", None) == {hashlib.sha256(STUB).hexdigest(): STUB_NAME},
          f"check: ACCEPTED_WINDOWS holds the stub's hash only: {getattr(m, 'ACCEPTED_WINDOWS', None)}")
    STUBX = STUB[:20] + bytes([STUB[20] ^ 1]) + STUB[21:]
    G = rnd("S0", 640) + STUB + rnd("S1", 64) + STUBX + rnd("S2", 64)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), "engine/_internal/python/DLLs/a.pyd": rnd("sa", 13) + STUB + rnd("sb", 40),
                    "engine/_internal/b.dll": rnd("sc", 7) + STUBX + rnd("sd", 40)})
    code, text, rep = gbc(root, tree, [g])
    ref = by_path(rep, "refused")
    check(code == 1 and sorted(ref) == ["engine/_internal/b.dll"]
          and runs_of(ref.get("engine/_internal/b.dll")) == [(7, 64, os.path.normpath(g), 640 + 128)],
          f"check: the stub is accepted, the stub with one byte changed refuses: exit {code} {ref}\n{text}")
    # every accepted name has a counter; only the stub's is non-zero (fix round 3 added three zero-count names)
    acc = rep.get("stats", {}).get("accepted_windows") or {}
    check({k: v for k, v in acc.items() if v} == {STUB_NAME: 1} and {STUB_NAME, CRC_NAME} <= set(acc),
          f"check: accepted windows are counted per name: {rep.get('stats', {}).get('accepted_windows')}")


CRC_NAME = "CRC-32 table (poly 0xEDB88320)"


def test_gbc_accepted_crc_table(root):
    # OP-SDD20: every window of the computed CRC-32 table (both byte orders) is accepted; a changed entry is not.
    # The table comes from zlib itself: with value 0xFFFFFFFF, crc32 of one byte n is ~T[n]
    t = [zlib.crc32(bytes([n]), 0xFFFFFFFF) ^ 0xFFFFFFFF for n in range(256)]
    le, be = struct.pack("<256I", *t), struct.pack(">256I", *t)
    check(t[1] == 0x77073096 and t[255] == 0x2D02EF8D, f"check: the CRC-32 table oracle: {t[1]:08x} {t[255]:08x}")
    m = load("game_bytes_check")
    check(getattr(m, "crc32_tables", lambda: None)() == [le, be], "check: the check computes the same two tables")
    lex = bytearray(le)
    lex[400:404] = struct.pack("<I", t[100] ^ 0x00010000)   # entry 100 changed: in the aligned chunk at 384
    lex = bytes(lex)
    G = rnd("C0", 640) + le + rnd("C1", 64) + be + rnd("C2", 64) + lex + rnd("C3", 64)
    at_x = 640 + 1024 + 64 + 1024 + 64
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), "engine/_internal/crc_le.bin": rnd("cl", 13) + le + rnd("cl2", 40),
                    "engine/_internal/crc_be.bin": rnd("cb", 5) + be + rnd("cb2", 40),
                    "engine/_internal/crc_x.bin": rnd("cx", 7) + lex + rnd("cx2", 40)})
    code, text, rep = gbc(root, tree, [g])
    ref = by_path(rep, "refused")
    check(code == 1 and sorted(ref) == ["engine/_internal/crc_x.bin"]
          and runs_of(ref.get("engine/_internal/crc_x.bin")) == [(7 + 384, 64, os.path.normpath(g), at_x + 384)],
          f"check: the CRC-32 table is accepted in both orders; one changed entry refuses on its window only: exit {code} "
          f"{ref}\n{text}")
    acc = rep.get("stats", {}).get("accepted_windows", {})
    check(acc.get(CRC_NAME) == 16 + 16 + 15 and acc.get(STUB_NAME) == 0,
          f"check: 47 CRC-32 windows accepted by name (16 + 16 + the changed table's other 15): {acc}")


TREES_NAME = "zlib static Huffman trees (RFC 1951)"
CODES_NAME = "zlib _dist_code / _length_code (RFC 1951)"
KANA_NAME = "half-width to full-width katakana (Unicode NFKC U+FF61-U+FF9F)"


def test_gbc_public_tables_oracles(root):
    # OP-SDD21: the generated tables against values from outside the generator (#0777): hand-typed from RFC 1951 and
    # zlib's trees.h, and from the Unicode NFKC mapping
    m = load("game_bytes_check")
    ltree, dtree = m.zlib_static_trees()
    check(len(ltree) == 288 and [ltree[i] for i in (0, 143, 144, 255, 256, 279, 280, 287)]
          == [(0x0C, 8), (0xFD, 8), (0x13, 9), (0x1FF, 9), (0x00, 7), (0x74, 7), (0x03, 8), (0xE3, 8)],
          f"check: static_ltree's known entries: {[ltree[i] for i in (0, 143, 144, 255, 256, 279, 280, 287)]}")
    check(len(dtree) == 30 and dtree[0] == (0, 5) and dtree[1] == (0x10, 5) and dtree[29] == (0x17, 5),
          f"check: static_dtree's known entries: {dtree[:2]} {dtree[29:]}")
    dist, length = m.zlib_code_tables()
    check(len(dist) == 512 and dist[:24] == bytes([0, 1, 2, 3, 4, 4, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7] + [8] * 8)
          and dist[256:259] == bytes([0, 0, 16]) and dist[511] == 29 and dist[255] == 15,
          f"check: _dist_code's known values (RFC 1951: distance 257 is code 16, 32768 is code 29): {dist[:24].hex()}")
    check(len(length) == 256 and length[:20] == bytes([0, 1, 2, 3, 4, 5, 6, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 12, 12])
          and length[254] == 27 and length[255] == 28,
          f"check: _length_code's known values (RFC 1951: length 257 is code 284, 258 is 285): {length[:20].hex()}")
    kana = m.kana_table()
    known = {0xFF61: 0x3002, 0xFF62: 0x300C, 0xFF65: 0x30FB, 0xFF66: 0x30F2, 0xFF71: 0x30A2, 0xFF76: 0x30AB,
             0xFF9D: 0x30F3, 0xFF9E: 0x3099, 0xFF9F: 0x309A}
    check(len(kana) == 63 and all(kana[c - 0xFF61] == v for c, v in known.items()),
          f"check: the katakana map's known values (U+FF71 -> U+30A2, U+FF9F -> U+309A, ...): {len(kana)}")
    names = sorted({n for n, _t in m.computed_tables()})
    check(names == sorted([CRC_NAME, TREES_NAME, CODES_NAME, KANA_NAME]) and len(m.computed_tables()) == 10,
          f"check: ten computed forms under four names: {names}")


def _public_forms(m):
    ltree, dtree = m.zlib_static_trees()
    dist, length = m.zlib_code_tables()
    u16 = lambda vals, order: b"".join(v.to_bytes(2, order) for v in vals)  # noqa: E731
    tree = lambda t, order: u16([x for e in t for x in e], order)  # noqa: E731
    return {"ltree_le": (TREES_NAME, tree(ltree, "little")), "ltree_be": (TREES_NAME, tree(ltree, "big")),
            "dtree_be": (TREES_NAME, tree(dtree, "big")), "dist": (CODES_NAME, dist), "length": (CODES_NAME, length),
            "kana_le": (KANA_NAME, u16(KANA, "little")), "kana_be": (KANA_NAME, u16(KANA, "big"))}


# the katakana map built here, not by the module under test (#0777): a generator one entry short still plants a
# table the check must accept
KANA = [ord(unicodedata.normalize("NFKC", chr(c))) for c in range(0xFF61, 0xFF9F + 1)]


def test_gbc_public_tables(root):
    # OP-SDD21 rows: each table planted in an unpinned file against a game side holding it is accepted by name; each
    # with one entry changed refuses on the window over the change. The game holds every form twice: aligned, and
    # placed so its last 64 bytes are an aligned chunk (the separating input for a table built one entry short)
    m = load("game_bytes_check")
    if not callable(getattr(m, "zlib_static_trees", None)):
        check(False, "check: game_bytes_check has the OP-SDD21 table builders")
        return
    forms = _public_forms(m)
    changed = {"ltree_be": 40, "dist": 1, "kana_be": 10}  # the byte changed (entry 10, entry 1, entry 5)
    G = bytearray(rnd("pt0", 640))
    at = {}

    def put(key, data):
        nonlocal G
        G += rnd("a" + key, (-len(G)) % 64)
        at.setdefault(key, len(G))
        G += data
        G += rnd("b" + key, (-(len(G) + len(data))) % 64)
        G += data + rnd("c" + key, 64)

    for key, (_name, t) in forms.items():
        put(key, t)
    bad = {}
    for key, pos in changed.items():
        t = bytearray(forms[key][1])
        t[pos] ^= 0x20
        bad[key] = bytes(t)
        put(key + "_x", bad[key])
        check(m.low_info(bad[key][:64]) is None, f"check: the changed {key} window is content: {bad[key][:64].hex()}")
    g = os.path.join(root, "game", "g.bin")
    write(g, bytes(G))
    files = {**base_tree()}
    for key, (_name, t) in forms.items():
        files[f"engine/_internal/{key}.bin"] = rnd("p" + key, 11) + t + rnd("q" + key, 40)
    for key, t in bad.items():
        files[f"engine/_internal/{key}_x.bin"] = rnd("px" + key, 7) + t + rnd("qx" + key, 40)
    tree = os.path.join(root, "tree")
    put_tree(tree, files)
    code, text, rep = gbc(root, tree, [g])
    ref = by_path(rep, "refused")
    ng = os.path.normpath(g)
    want = {f"engine/_internal/{k}_x.bin": [(7, 64, ng, at[k + "_x"])] for k in changed}
    check(code == 1 and {p: runs_of(e) for p, e in ref.items()} == want,
          f"check: the tables are accepted in every form; a changed entry refuses on its window only: exit {code} "
          f"{ {p: runs_of(e) for p, e in ref.items()} }\nwant {want}\n{text}")
    acc = rep.get("stats", {}).get("accepted_windows", {})
    check(all(acc.get(n, 0) > 0 for n in (TREES_NAME, CODES_NAME, KANA_NAME)),
          f"check: accepted windows are counted under each table's name: {acc}")


def test_gbc_write_any_error(root):
    # R2-5: any exception while the report is written is exit 2, and the temp file is removed
    m = load("game_bytes_check")
    tree = os.path.join(root, "tree")
    put_tree(tree, base_tree())
    g = os.path.join(root, "game", "g.bin")
    write(g, rnd("we", 500))
    out = os.path.join(root, "check.json")

    class Json:
        load = staticmethod(json.load)

        @staticmethod
        def dump(*_a, **_k):
            raise ValueError("forced at the write")

    m.json = Json
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
        try:
            code = m.main(["--tree", tree, "--game", g, "--out", out, "--filter-bits-log2", "10"])
        except Exception as e:
            code = f"raised {e!r}"
    text = buf.getvalue()
    check(code == 2 and "forced at the write" in text and not os.path.exists(out) and not os.path.exists(out + ".tmp"),
          f"check: a ValueError at the write exits 2 and leaves no report and no .tmp: exit {code}\n{text}")


def test_gbc_third_party(root):
    G = rnd("T", 8192)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    pinned, drift = "engine/_internal/python/DLLs/pinned.dll", "engine/_internal/python/DLLs/drift.dll"
    new, first = "engine/_internal/python/DLLs/new.dll", "engine/_internal/first.bin"
    body = {pinned: rnd("tp0", 17) + G[640:840] + rnd("tp1", 50),
            drift: rnd("td0", 17) + G[1640:1840] + rnd("td1", 50),
            new: rnd("tn0", 17) + G[2640:2840] + rnd("tn1", 50),
            first: rnd("tf0", 17) + G[3640:3840] + rnd("tf1", 50)}
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), **body})
    # drift.dll's pin is the same size, other bytes: the file changed after it was pinned
    gone = "engine/_internal/python/DLLs/gone.dll"  # R2-3: listed, absent from the tree
    pins = [(pinned, body[pinned], "Upstream 1.2"), (drift, rnd("td-was", len(body[drift])), "Upstream 1.2"),
            (gone, rnd("gone", 99), "Upstream 1.2")]
    code, text, rep = gbc(root, tree, [g], pins=pins)
    ref, tp = by_path(rep, "refused"), by_path(rep, "third_party")
    check(code == 1 and sorted(ref) == sorted([drift, new, first]),
          f"check: row 1, a copy in an unpinned file, a drifted pin and an unlisted new .dll each refuse: exit {code} "
          f"{sorted(ref)}\n{text}")
    ng = os.path.normpath(g)  # R2-1: each refuses on its planted copy, at its place (aligned chunks inside the copy)
    want_runs = {drift: [(41, 128, ng, 1664)], new: [(65, 128, ng, 2688)], first: [(25, 192, ng, 3648)]}
    check({p: runs_of(ref.get(p)) for p in want_runs} == want_runs,
          f"check: row 1, the refused runs are the planted copies: {[(p, runs_of(ref.get(p))) for p in want_runs]}")
    check(f"pin unused: {gone}" in rep.get("notes", [])
          and sum(n.startswith("pin unused: ") for n in rep.get("notes", [])) == 1,
          f"check: R2-3, a listed path absent from the tree is noted once as unused: {rep.get('notes')}")
    e = tp.get(pinned) or {}
    check(sorted(tp) == [pinned] and e.get("source") == "Upstream 1.2" and e.get("run_count") == 1
          and runs_of(e) == [(17, 192, os.path.normpath(g), 640)] and e.get("matched_bytes") == 192,
          f"check: row 2, a matching pin holding a copy is reported under third_party with its runs: {tp}")
    notes = rep.get("notes", [])
    check(f"pin mismatch: {drift}" in notes and not any(pinned in n for n in notes)
          and sum("does not prove" in n for n in notes) == 1,
          f"check: the notes name the drifted pin, and say once that a pin does not prove upstream origin: {notes}")
    put_tree(os.path.join(root, "tree2"), {**base_tree(), pinned: body[pinned]})
    code, text, rep = gbc(root, os.path.join(root, "tree2"), [g], pins=pins, name="check2.json")
    check(code == 0 and rep.get("verdict") == "pass" and sorted(by_path(rep, "third_party")) == [pinned]
          and "third-party" in text, f"check: a tree whose only hit is pinned passes: exit {code}\n{text}")
    write(os.path.join(root, "bad.json"), b'{"files": [{"path": "x", "size": 1}]}')
    code, text, rep = gbc(root, tree, [g], "--third-party", os.path.join(root, "bad.json"), name="check3.json")
    check(code == 2 and rep == {}, f"check: a malformed third-party list is exit 2, no report: exit {code}\n{text}")


def test_gbc_third_party_default(root):
    # without --third-party the check loads tools/doa2u_third_party.json; base_tree's python.exe is a listed path with
    # other bytes, so the default list's pin is named as a mismatch and the file is checked
    listed = json.loads(read(os.path.join(TOOLS, "doa2u_third_party.json")).decode("utf-8"))["files"]
    tree = os.path.join(root, "tree")
    put_tree(tree, base_tree())
    g = os.path.join(root, "game", "g.bin")
    write(g, rnd("td", 3000))
    code, text, rep = gbc(root, tree, [g])
    check(code == 0 and rep.get("stats", {}).get("third_party_pins") == len(listed) > 0
          and rep.get("third_party_list") == os.path.normpath(os.path.join(TOOLS, "doa2u_third_party.json")),
          f"check: the repository's list is the default: {len(listed)} pins, report {rep.get('stats', {}).get('third_party_pins')} "
          f"{rep.get('third_party_list')}\n{text}")
    check("pin mismatch: engine/_internal/python/python.exe" in rep.get("notes", []),
          f"check: a listed path with other bytes is a pin mismatch: {rep.get('notes')}")
    check(all(set(e) == {"path", "size", "sha256", "source"} and re.fullmatch("[0-9a-f]{64}", e["sha256"])
              for e in listed), "check: the committed list holds path, size, sha256 and source only")


def test_gbc_out_folder(root):
    # fix round 2, Minor A: a missing report folder is exit 2 before the check starts; a failed write is exit 2
    tree = os.path.join(root, "tree")
    put_tree(tree, base_tree())
    g = os.path.join(root, "game", "g.bin")
    write(g, rnd("of", 3000))
    code, text, rep = gbc(root, tree, [g], name=os.path.join("no such folder", "c.json"))
    check(code == 2 and "folder" in text and "indexed" not in text,
          f"check: a report in a missing folder is exit 2 before the check: exit {code}\n{text}")
    os.makedirs(os.path.join(root, "c8.json.tmp"))
    code, text, rep = gbc(root, tree, [g], name="c8.json")
    check(code == 2 and "cannot write the report" in text and not os.path.exists(os.path.join(root, "c8.json")),
          f"check: a report that cannot be written is exit 2: exit {code}\n{text}")


THIRD_PARTY_HELPER = os.path.join(TOOLS, "doa2u_third_party.py")


# OP-SDD39 (final review B, I1): the check inflates containers. The .NET single-file bundle signature, the 32 bytes the
# .NET host's bundler searches for in an apphost (the SHA-256 of ".net core bundle"; written out here from the format).
NET_SIG = bytes([0x8b, 0x12, 0x02, 0xb9, 0x6a, 0x61, 0x20, 0x38, 0x72, 0x7b, 0x93, 0x02, 0x14, 0xd7, 0xa0, 0x32,
                 0x13, 0xf5, 0xb9, 0xe6, 0xef, 0xae, 0x33, 0x18, 0xee, 0x3b, 0x2d, 0xce, 0x24, 0xb3, 0x6a, 0xae])


def s7(text):
    """A .NET BinaryWriter string: the UTF-8 length as a 7-bit varint, then the bytes."""
    b, n, out = text.encode("utf-8"), len(text.encode("utf-8")), bytearray()
    while True:
        out.append((n & 0x7F) | (0x80 if n > 0x7F else 0))
        n >>= 7
        if not n:
            return bytes(out) + b


def deflate_raw(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()


def net_bundle(entries, version=6, header_offset=None, stored_size_extra=0, packed_size_extra=0):
    """A synthetic .NET single-file bundle (format v6 by default): 'MZ' and an apphost stand-in holding the placeholder
    (the 8-byte header offset, then NET_SIG), each entry's bytes (raw deflate when compressed), then the manifest:
    major, minor, count, the bundle id, the 40 bytes of the v2+ header (deps.json and runtimeconfig.json locations,
    flags), and per entry offset, size, compressed size (v6+, 0 = stored), type, name. entries: [(name, bytes,
    compressed)]. header_offset: None = the manifest's offset; 0 = an apphost that is not bundled. stored_size_extra:
    added to each stored entry's recorded size (an entry that runs past the end of the file)."""
    head = b"MZ" + rnd("apphost", 300)
    body = bytearray(head + bytes(8) + NET_SIG + rnd("apphost2", 200))
    rows = []
    for name, data, comp in entries:
        raw = deflate_raw(data) if comp else data
        rows.append((len(body), len(data) + (packed_size_extra if comp else stored_size_extra), len(raw) if comp else 0,
                     name))
        body += raw
    manifest_at = len(body)
    man = struct.pack("<IIi", version, 0, len(rows)) + s7("synthetic-id") + (bytes(40) if version >= 2 else b"")
    for off, size, csize, name in rows:
        man += struct.pack("<qq", off, size) + (struct.pack("<q", csize) if version >= 6 else b"") + bytes([1]) + s7(name)
    body += man
    struct.pack_into("<q", body, len(head), manifest_at if header_offset is None else header_offset)
    return bytes(body)


def zip_bytes(members, method=zipfile.ZIP_DEFLATED):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", method) as z:
        for name, data in members:
            z.writestr(name, data)
    return buf.getvalue()


def gz_bytes(data):
    import gzip
    return gzip.compress(data, mtime=0)


def test_gbc_containers(root):
    # a game window planted inside a zip member, a .gz and .NET bundle entries (compressed and stored) is refused as
    # <container>!<member>; the same containers without it pass, every member listed under "members"
    G = rnd("CG", 8192)
    small = rnd("small-game", 40)
    # deflate stores incompressible bytes as they are, so each member that must not show through the container's raw
    # bytes is mostly compressible text (checked below as a precondition)
    e0 = b"entry text " * 30 + rnd("afs-entry", 15)  # 345 bytes, a size no tree file has (python.exe is 300)
    gdir = os.path.join(root, "game")
    write(os.path.join(gdir, "g.bin"), G)
    write(os.path.join(gdir, "s.bin"), small)
    write(os.path.join(gdir, "arch.afs"), afs_bytes([e0]))
    pad = b"padding text " * 100  # 1300 bytes
    hit = pad + rnd("h0", 33) + G[1024:1280] + rnd("h1", 40) + pad   # 256 game bytes at member offset 1333
    hit2 = pad + rnd("h2", 10) + G[4096:4352] + rnd("h3", 20) + pad  # at member offset 1310
    clean = rnd("clean", 3000)
    zp, gp, xp = "engine/_internal/engine.zip", "engine/_internal/notes.json.gz", "engine/DOA4CharacterEditor.exe"
    inner = zip_bytes([("deep/hit.bin", hit)])
    body = {zp: zip_bytes([("a/clean.py", clean), ("a/hit.bin", hit), ("a/small.bin", small), ("a/entry.bin", e0),
                           ("a/inner.zip", inner)]),
            gp: gz_bytes(hit2),
            xp: net_bundle([("Own.dll", hit, True), ("System.Clean.dll", clean, True), ("stored.json", hit2, False)])}
    check(all(G[a:a + 64] not in body[p] for a in (1024, 4096) for p in (zp, gp)) and G[1024:1088] not in body[xp]
          and G[4096:4160] in body[xp],
          "check, containers: precondition: the compressed members do not show as raw bytes (the stored entry does)")
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), **body})
    code, text, rep = gbc(root, tree, [gdir])
    ref = by_path(rep, "refused")
    ng, ns = os.path.normpath(os.path.join(gdir, "g.bin")), os.path.normpath(os.path.join(gdir, "s.bin"))
    want = {zp + "!a/hit.bin": [(1333, 256, ng, 1024)], zp + "!a/inner.zip!deep/hit.bin": [(1333, 256, ng, 1024)],
            zp + "!a/small.bin": [], zp + "!a/entry.bin": None, gp + "!notes.json": [(1310, 256, ng, 4096)],
            xp + "!Own.dll": [(1333, 256, ng, 1024)], xp + "!stored.json": [(1310, 256, ng, 4096)], xp: None}
    check(code == 1 and rep.get("verdict") == "refused" and sorted(ref) == sorted(want),
          f"check, containers: refused, exactly the members holding game bytes (and the bundle, whose stored entry is "
          f"raw bytes too): exit {code} {sorted(ref)}\n{text}")
    for p, runs in want.items():
        if runs is not None:
            check(runs_of(ref.get(p)) == runs, f"check, containers: {p} runs {runs}: {runs_of(ref.get(p))}")
    check(ref.get(zp + "!a/small.bin", {}).get("whole_file") == [ns],
          f"check, containers: a zip member equal to a 40-byte game file is a whole-file hit: {ref.get(zp + '!a/small.bin')}")
    check(ref.get(zp + "!a/entry.bin", {}).get("whole_file") == [os.path.normpath(os.path.join(gdir, "arch.afs")) + "#0"],
          f"check, containers: a member equal to an AFS entry of a size no tree file has is a whole-file hit: "
          f"{ref.get(zp + '!a/entry.bin')}")
    members = {e.get("path") for e in rep.get("members", [])}
    check({zp + "!a/clean.py", xp + "!System.Clean.dll", zp + "!a/inner.zip"} <= members
          and not any(p in members for p in body) and sorted(e.get("path") for e in rep.get("files", []))
          == sorted(list(base_tree()) + list(body)),
          f"check, containers: every member is listed under members, the tree's files (only) under files: {sorted(members)}")
    # the same containers without the window pass
    body2 = {zp: zip_bytes([("a/clean.py", clean), ("a/inner.zip", zip_bytes([("deep/c.bin", clean[:900])]))]),
             gp: gz_bytes(clean[:500]),
             xp: net_bundle([("Own.dll", clean[100:2000], True), ("stored.json", clean[5:600], False)])}
    put_tree(os.path.join(root, "tree2"), {**base_tree(), **body2})
    code, text, rep = gbc(root, os.path.join(root, "tree2"), [gdir], name="check2.json")
    members = {e.get("path") for e in rep.get("members", [])}
    check(code == 0 and rep.get("verdict") == "pass" and members == {
              zp + "!a/clean.py", zp + "!a/inner.zip", zp + "!a/inner.zip!deep/c.bin", gp + "!notes.json",
              xp + "!Own.dll", xp + "!stored.json"},
          f"check, clean containers: pass, every member scanned: exit {code} {sorted(members)}\n{text}")
    check(rep.get("stats", {}).get("containers") == 4 and rep.get("stats", {}).get("container_members") == 6,
          f"check, clean containers: 4 containers, 6 members counted: {rep.get('stats', {})}")


def test_gbc_containers_fail_closed(root):
    # a container of a known kind that cannot be read is refused by name, with the reason; a plain apphost (header
    # offset 0) is no container; a bundle version the check does not read is refused
    g = os.path.join(root, "game", "g.bin")
    write(g, rnd("FG", 4096))
    clean = rnd("fc", 2000)
    z, b = zip_bytes([("a.bin", clean)]), net_bundle([("Own.dll", clean, True)])
    rows = [("engine/_internal/engine.zip", z[:-30], "zip"),
            ("engine/_internal/x.gz", gz_bytes(clean)[:-12], "gzip"),
            ("engine/DOA4CharacterEditor.exe", b[:-20], ".NET bundle"),
            ("engine/other.exe", net_bundle([("Own.dll", clean, True)], version=7), ".NET bundle"),
            ("engine/_internal/named.zip", b"not a zip at all, by its name only" * 3, "zip"),
            ("engine/_internal/nested.zip!in.zip", zip_bytes([("in.zip", z[:-30])]), "zip"),
            # a stored entry whose recorded size runs past the end of the file (the manifest itself is whole)
            ("engine/past.exe", net_bundle([("big.bin", clean, False)], stored_size_extra=1 << 20), ".NET bundle"),
            # a compressed entry that inflates to one byte less than its recorded size
            ("engine/short.exe", net_bundle([("Own.dll", clean, True)], packed_size_extra=1), "inflates to 2000 bytes")]
    deep = zip_bytes([("x.bin", clean)])
    for level in (4, 3, 2, 1):  # five zips, one inside the next: the innermost is inside CONTAINER_DEPTH (4) others
        deep = zip_bytes([(f"l{level}.zip", deep)])
    rows.append(("engine/_internal/deep.zip!l1.zip!l2.zip!l3.zip!l4.zip", deep, "nested inside 4"))
    for i, (name, data, kind) in enumerate(rows):  # name: the refused container, <tree file>[!<member>...]
        rel = name.split("!", 1)[0]
        tree = os.path.join(root, f"t{i}")
        put_tree(tree, {**base_tree(), rel: data})
        code, text, rep = gbc(root, tree, [g], name=f"c{i}.json")
        ref = by_path(rep, "refused")
        err = (ref.get(name) or {}).get("container_error", "")
        check(code == 1 and sorted(ref) == [name] and kind in err and "REFUSED" in text,
              f"check, an unreadable {kind} ({rel}): refused by name with the reason: exit {code} {sorted(ref)} {err!r}\n{text}")
    tree = os.path.join(root, "plain")
    put_tree(tree, {**base_tree(), "engine/apphost.exe": net_bundle([], header_offset=0)})
    code, text, rep = gbc(root, tree, [g], name="plain.json")
    check(code == 0 and rep.get("members") == [] and rep.get("stats", {}).get("containers") == 0,
          f"check: an apphost that is not bundled (header offset 0) is no container: exit {code}\n{text}")


def test_gbc_containers_pinned(root):
    # members of a pinned container are the pinned bytes: their hits are reported under third_party with the pin's
    # source, never refused; a container whose pin mismatches is checked like any file, members included
    G = rnd("PG", 4096)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    zp = "engine/_internal/python/python312.zip"
    z = zip_bytes([("lib/hit.pyc", b"pyc padding " * 100 + rnd("p0", 20) + G[512:768] + rnd("p1", 20))])
    check(G[512:576] not in z, "check, pinned container: precondition: the window is not stored as raw bytes")
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), zp: z})
    code, text, rep = gbc(root, tree, [g], pins=[(zp, z, "CPython 3.12.x")])
    tp = by_path(rep, "third_party")
    e = tp.get(zp + "!lib/hit.pyc") or {}
    check(code == 0 and rep.get("refused") == [] and e.get("source") == "CPython 3.12.x"
          and runs_of(e) == [(1220, 256, os.path.normpath(g), 512)],
          f"check: a pinned zip's member holding game bytes is third-party, not refused: exit {code} {sorted(tp)}\n{text}")
    code, text, rep = gbc(root, tree, [g], pins=[(zp, z + b"x", "CPython 3.12.x")], name="check2.json")
    check(code == 1 and sorted(by_path(rep, "refused")) == [zp + "!lib/hit.pyc"],
          f"check: a container whose pin mismatches has its members checked: exit {code}\n{text}")


def pin_file(root, name, entries):
    """A third-party list at root/name holding entries [(path, size, sha256 hex, source)] as given (a size or hash
    that is not the bytes' own can be written); returns its path."""
    p = os.path.join(root, name)
    write(p, json.dumps({"files": [{"path": a, "size": s, "sha256": h, "source": src} for a, s, h, src in entries]})
          .encode("utf-8"))
    return p


def test_gbc_member_pins(root):
    # OP-SDD41: a list entry <tree path>!<member> pins that member by its own (inflated) size and SHA-256: a matching
    # member pin classes the member third-party with the entry's source whatever its tree file's class (the allow-list
    # still wins); a member pin whose size or hash differs is a "pin mismatch" and the member is checked; a member pin
    # naming no member present is "pin unused"; file pins keep their meaning
    G = rnd("MPG", 8192)
    g = os.path.join(root, "game", "g.bin")
    write(g, G)
    ng = os.path.normpath(g)
    rt = b"runtime text " * 100 + rnd("mr0", 21) + G[1024:1280] + rnd("mr1", 30)  # 256 game bytes at member 1321
    own = b"editor code " * 50 + rnd("mo", 40)
    xp = "engine/DOA4CharacterEditor.exe"
    mp, op = xp + "!System.Rt.dll", xp + "!Own.dll"
    exe = net_bundle([("System.Rt.dll", rt, True), ("Own.dll", own, True)])
    check(G[1024:1088] not in exe and G[1216:1280] not in exe,
          "check, member pins: precondition: the planted window is not stored as raw bytes in the bundle")
    tree = os.path.join(root, "tree")
    put_tree(tree, {**base_tree(), xp: exe})
    ms = "Microsoft .NET runtime pack runtimepack.Microsoft.NETCore.App.Runtime.win-x64/8.0.27 (MIT)"
    # row 1: no pin: the member holding game bytes refuses by name
    code, text, rep = gbc(root, tree, [g], pins=[], name="r1.json")
    check(code == 1 and sorted(by_path(rep, "refused")) == [mp] and runs_of(by_path(rep, "refused").get(mp))
          == [(1321, 256, ng, 1024)], f"check, member pins: row 1, no pin: the member refuses: exit {code} "
          f"{sorted(by_path(rep, 'refused'))}\n{text}")
    mem = {e.get("path"): e for e in rep.get("members", [])}
    check(mem.get(mp, {}).get("size") == len(rt) and mem.get(mp, {}).get("sha256") == hashlib.sha256(rt).hexdigest()
          and set(mem.get(mp, {})) == {"path", "size", "sha256"},
          f"check, member pins: the report's members carry each member's inflated size and SHA-256: {mem.get(mp)}")
    # row 2: a matching member pin: third-party with the entry's source, its runs reported; the tree passes
    code, text, rep = gbc(root, tree, [g], pins=[(mp, rt, ms)], name="r2.json")
    tp = by_path(rep, "third_party")
    e = tp.get(mp) or {}
    notes = rep.get("notes", [])
    check(code == 0 and rep.get("verdict") == "pass" and rep.get("refused") == [] and sorted(tp) == [mp]
          and e.get("source") == ms and runs_of(e) == [(1321, 256, ng, 1024)] and e.get("matched_bytes") == 256,
          f"check, member pins: row 2, a matching member pin: third-party with its source, pass: exit {code} {tp}\n{text}")
    check(not any(n.startswith(("pin mismatch: ", "pin unused: ")) for n in notes),
          f"check, member pins: row 2, a used matching member pin is neither a mismatch nor unused: {notes}")
    # row 2b: a matching member pin on a member with no hit is listed under third_party all the same, as a pinned
    # file is (an unpinned member is listed only when it holds a hit)
    code, text, rep = gbc(root, tree, [g], pins=[(mp, rt, ms), (op, own, "Editor 1.0")], name="r2b.json")
    tp = by_path(rep, "third_party")
    check(code == 0 and sorted(tp) == sorted([mp, op]) and tp.get(op, {}).get("run_count") == 0
          and tp.get(op, {}).get("source") == "Editor 1.0",
          f"check, member pins: row 2b, a member pin on a clean member is listed under third_party: exit {code} {tp}\n{text}")
    # row 3: a member pin of another hash (same size), and one of another size (same hash): pin mismatch, refused
    for i, (size, digest) in enumerate(((len(rt), hashlib.sha256(rt + b"x").hexdigest()),
                                        (len(rt) + 1, hashlib.sha256(rt).hexdigest()))):
        lp = pin_file(root, f"r3_{i}.pins.json", [(mp, size, digest, ms)])
        code, text, rep = gbc(root, tree, [g], "--third-party", lp, name=f"r3_{i}.json")
        notes = rep.get("notes", [])
        check(code == 1 and sorted(by_path(rep, "refused")) == [mp] and by_path(rep, "third_party") == {}
              and notes.count(f"pin mismatch: {mp}") == 1 and not any(n.startswith("pin unused: ") for n in notes)
              and f"pin mismatch: {mp}" in text,
              f"check, member pins: row 3.{i}, a member pin whose {('hash', 'size')[i]} differs: refused, noted as a "
              f"mismatch once (not unused): exit {code} {sorted(by_path(rep, 'refused'))} {notes}\n{text}")
    # row 4: member pins naming no member present (an absent member of a present file, a member of an absent file)
    gone, absent = xp + "!Gone.dll", "engine/absent.exe!A.dll"
    code, text, rep = gbc(root, tree, [g], pins=[(mp, rt, ms), (gone, b"g" * 9, ms), (absent, b"a" * 9, ms)],
                          name="r4.json")
    unused = sorted(n for n in rep.get("notes", []) if n.startswith("pin unused: "))
    check(code == 0 and unused == sorted([f"pin unused: {gone}", f"pin unused: {absent}"]),
          f"check, member pins: row 4, a member pin naming no member present is unused (and only those): exit {code} "
          f"{unused}\n{text}")
    # row 5: a file pin on the bundle keeps its meaning (its members take its class and source); a member pin beside
    # it takes precedence for its member
    code, text, rep = gbc(root, tree, [g], pins=[(xp, exe, "Editor 1.0")], name="r5a.json")
    tp = by_path(rep, "third_party")
    check(code == 0 and sorted(tp) == [xp, mp] and tp.get(mp, {}).get("source") == "Editor 1.0"
          and tp.get(xp, {}).get("source") == "Editor 1.0",
          f"check, member pins: row 5a, a file pin alone: the member is third-party through the file: exit {code} {tp}\n{text}")
    code, text, rep = gbc(root, tree, [g], pins=[(xp, exe, "Editor 1.0"), (mp, rt, ms)], name="r5b.json")
    tp = by_path(rep, "third_party")
    check(code == 0 and sorted(tp) == [xp, mp] and tp.get(mp, {}).get("source") == ms,
          f"check, member pins: row 5b, a member pin beside a file pin: the member's own source: exit {code} {tp}\n{text}")
    # row 6: under an allow-listed file the allow-list wins: the member is reported allow-listed, not third-party
    al = "engine/_internal/native/rexruntime.dll"
    put_tree(os.path.join(root, "tree6"), {**base_tree(), al: exe})
    code, text, rep = gbc(root, os.path.join(root, "tree6"), [g], pins=[(al + "!System.Rt.dll", rt, ms)], name="r6.json")
    check(code == 0 and sorted(by_path(rep, "allow_listed")) == [al, al + "!System.Rt.dll"]
          and by_path(rep, "third_party") == {} and not any(n.startswith("pin ") for n in rep.get("notes", [])),
          f"check, member pins: row 6, a member pin under an allow-listed file: the allow-list wins: exit {code} "
          f"{sorted(by_path(rep, 'allow_listed'))} {sorted(by_path(rep, 'third_party'))}\n{text}")
    # row 7: a member pin covers its member only: another member of the same bundle holding game bytes still refuses
    exe7 = net_bundle([("System.Rt.dll", rt, True), ("Own.dll", own + G[4096:4352] + b"end", True)])
    put_tree(os.path.join(root, "tree7"), {**base_tree(), xp: exe7})
    code, text, rep = gbc(root, os.path.join(root, "tree7"), [g], pins=[(mp, rt, ms)], name="r7.json")
    check(code == 1 and sorted(by_path(rep, "refused")) == [op] and sorted(by_path(rep, "third_party")) == [mp],
          f"check, member pins: row 7, a member pin does not cover its bundle's other members: exit {code} "
          f"{sorted(by_path(rep, 'refused'))}\n{text}")
    # row 8 (OP-SDD42, review 2b): a member pin does not cover members nested inside it: a pinned member that is
    # itself a zip holding game bytes has its own member refused
    inner = zip_bytes([("x.bin", b"inner text " * 100 + rnd("mi0", 9) + G[2048:2304] + rnd("mi1", 9))])
    exe8 = net_bundle([("Inner.zip", inner, True), ("Own.dll", own, True)])
    check(G[2048:2112] not in inner and G[2048:2112] not in exe8,
          "check, member pins: row 8 precondition: the nested window is not stored as raw bytes")
    put_tree(os.path.join(root, "tree8"), {**base_tree(), xp: exe8})
    code, text, rep = gbc(root, os.path.join(root, "tree8"), [g], pins=[(xp + "!Inner.zip", inner, ms)], name="r8.json")
    check(code == 1 and sorted(by_path(rep, "refused")) == [xp + "!Inner.zip!x.bin"]
          and sorted(by_path(rep, "third_party")) == [xp + "!Inner.zip"],
          f"check, member pins: row 8, a member nested inside a pinned member is still checked: exit {code} "
          f"refused {sorted(by_path(rep, 'refused'))} third_party {sorted(by_path(rep, 'third_party'))}\n{text}")
    # row 9 (OP-SDD42, minor 3): a member pin that mismatches under a file-pinned tree file: the member keeps the file
    # pin's class and source, and the mismatch is noted; under an allow-listed file it stays allow-listed, noted too
    other = rt[:-1] + bytes([rt[-1] ^ 1])  # the same size, another hash
    code, text, rep = gbc(root, tree, [g], pins=[(xp, exe, "Editor 1.0"), (mp, other, ms)], name="r9a.json")
    tp = by_path(rep, "third_party")
    check(code == 0 and sorted(tp) == [xp, mp] and tp.get(mp, {}).get("source") == "Editor 1.0"
          and rep.get("notes", []).count(f"pin mismatch: {mp}") == 1,
          f"check, member pins: row 9a, a mismatched member pin under a file pin: the file pin's class, noted: exit {code} "
          f"{tp} {rep.get('notes')}\n{text}")
    code, text, rep = gbc(root, os.path.join(root, "tree6"), [g], pins=[(al + "!System.Rt.dll", other, ms)],
                          name="r9b.json")
    check(code == 0 and sorted(by_path(rep, "allow_listed")) == [al, al + "!System.Rt.dll"]
          and by_path(rep, "third_party") == {}
          and rep.get("notes", []).count(f"pin mismatch: {al}!System.Rt.dll") == 1,
          f"check, member pins: row 9b, a mismatched member pin under an allow-listed file: allow-listed, noted: exit "
          f"{code} {sorted(by_path(rep, 'allow_listed'))} {rep.get('notes')}\n{text}")


def test_doa2u_third_party_helper(root):
    sp = "engine/_internal/python/Lib/site-packages/"
    files = {"engine/DOA4CharacterEditor.exe": rnd("ex", 90), "engine/_internal/python/python.exe": rnd("py", 80),
             "engine/_internal/python/DLLs/_ssl.pyd": rnd("x", 70), "engine/_internal/python/DLLs/libssl-3.dll": rnd("s", 60),
             # R2-4: a .pyd that is not one of the bundle's named modules is not proposed, in each of the three folders
             "engine/_internal/python/DLLs/_new.pyd": rnd("n1", 21), sp + "PIL/_newimg.cp312-win_amd64.pyd": rnd("n2", 22),
             sp + "numpy/core/_new.cp312-win_amd64.pyd": rnd("n3", 23),
             "engine/_internal/native/msvcp140_2.dll": rnd("m", 50), "engine/_internal/native/rexruntime.dll": rnd("r", 40),
             "engine/_internal/native/mystery.dll": rnd("q", 30), "engine/_internal/python/Lib/os.py": b"# os\n",
             sp + "PIL/_imaging.cp312-win_amd64.pyd": rnd("pil", 20),
             sp + "pillow-10.2.0.dist-info/METADATA": b"Metadata-Version: 2.1\nName: pillow\nVersion: 10.2.0\n",
             sp + "PIL/_version.py": b'__version__ = "9.9.9"\n',
             sp + "numpy/core/_multiarray_umath.cp312-win_amd64.pyd": rnd("np", 10),
             sp + "numpy/version.py": b'version = "1.26.3"\n',
             sp + "unicorn/lib/unicorn.dll": rnd("uc", 15)}
    tree = os.path.join(root, "doa2u")
    put_tree(tree, files)
    out = os.path.join(root, "list.json")
    code, text = run(THIRD_PARTY_HELPER, "--tree", tree, "--out", out)
    got = json.loads(read(out).decode("utf-8")).get("files", []) if os.path.isfile(out) else []
    want = {"engine/_internal/python/python.exe": "CPython 3.12.x", "engine/_internal/python/DLLs/_ssl.pyd": "CPython 3.12.x",
            "engine/_internal/python/DLLs/libssl-3.dll": "OpenSSL 3.x (the CPython Windows build)",
            "engine/_internal/native/msvcp140_2.dll": "Microsoft Visual C++ Redistributable 14.x",
            sp + "PIL/_imaging.cp312-win_amd64.pyd": "Pillow 10.2.0",       # METADATA before the version file
            sp + "numpy/core/_multiarray_umath.cp312-win_amd64.pyd": "numpy 1.26.3",  # no dist-info: the version file
            sp + "unicorn/lib/unicorn.dll": "unicorn 2.x"}                  # neither: the rule's fixed text
    check(code == 0 and {e.get("path"): e.get("source") for e in got} == want,
          f"third-party helper: proposes the native binaries of python/ and native/ by source rule: exit {code} "
          f"{[(e.get('path'), e.get('source')) for e in got]}\n{text}")
    check(all(e.get("size") == len(files[e["path"]]) and e.get("sha256") == hashlib.sha256(files[e["path"]]).hexdigest()
              and set(e) == {"path", "size", "sha256", "source"} for e in got),
          "third-party helper: each entry is path, size, sha256 and source, of the file's bytes")
    for rel, why in (("engine/DOA4CharacterEditor.exe", "outside"), ("engine/_internal/native/rexruntime.dll", "allow-listed"),
                     ("engine/_internal/native/mystery.dll", "no source rule matches"),
                     ("engine/_internal/python/DLLs/_new.pyd", "no source rule matches"),
                     (sp + "PIL/_newimg.cp312-win_amd64.pyd", "no source rule matches"),
                     (sp + "numpy/core/_new.cp312-win_amd64.pyd", "no source rule matches")):
        check(f"not proposed {rel}: {why}" in text, f"third-party helper: {rel} is printed as not proposed ({why}):\n{text}")
    # R2-4: every path of the committed list is matched by exactly one source rule, so the helper still proposes them
    h = load("doa2u_third_party")
    listed = json.loads(read(os.path.join(TOOLS, "doa2u_third_party.json")).decode("utf-8"))["files"]
    file_pins = [e for e in listed if "!" not in e["path"]]
    unmatched = [e["path"] for e in file_pins if len([r for r in h.SOURCES if re.fullmatch(r[1], e["path"])]) != 1]
    check(len(file_pins) == 80 and unmatched == [], f"third-party helper: each of the 80 committed paths matches one rule: {unmatched}")
    # OP-SDD41: the committed member pins are the editor bundle's 224 runtime-pack assets (165 NETCore, 59
    # WindowsDesktop), each sourced by its pack
    member_pins = [e for e in listed if "!" in e["path"]]
    packs = {}
    for e in member_pins:
        packs[e["source"]] = packs.get(e["source"], 0) + 1
    want_packs = {f"Microsoft .NET runtime pack runtimepack.Microsoft.{p}.App.Runtime.win-x64/8.0.27 (MIT)": n
                  for p, n in (("NETCore", 165), ("WindowsDesktop", 59))}
    check(len(member_pins) == 224 and packs == want_packs
          and all(e["path"].startswith("engine/DOA4CharacterEditor.exe!") for e in member_pins),
          f"third-party helper: the committed list's member pins are the editor's 224 runtime-pack assets: "
          f"{len(member_pins)} {packs}")
    # OP-SDD42 (minor 5): the SET of member paths too, so a same-count swap fails: the SHA-256 of the sorted paths
    # joined by LF, computed from the real bundle's deps.json by a reading independent of the helper
    # (np_runs/d2u2op/member_pin/name_set_digest.py, name_set_digest.log)
    names_digest = hashlib.sha256("\n".join(sorted(e["path"] for e in member_pins)).encode("utf-8")).hexdigest()
    check(names_digest == "1e287940d1a7e39eaffe4b2325f5ed86b7e0dded198d1057e9fe90fc8a85af7f",
          f"third-party helper: the committed member pins are the deps.json's runtime-pack asset names: {names_digest}")
    code, text = run(THIRD_PARTY_HELPER, "--tree", tree, "--out", out)
    check(code == 2, f"third-party helper: an existing --out is exit 2: exit {code}\n{text}")


def deps_json(targets):
    return json.dumps({"runtimeTarget": {"name": ".NETCoreApp,Version=v8.0/win-x64", "signature": ""},
                       "targets": targets, "libraries": {}}).encode("utf-8")


def test_doa2u_third_party_member_pins(root):
    # OP-SDD41: for a .NET single-file bundle (found by the gate's reader, never by name) the helper proposes exactly
    # the runtime and native assets its own deps.json lists, in its RID-specific target, under the NETCore and
    # WindowsDesktop runtime packs and present in the bundle: <file>!<member> with the member's own size and SHA-256
    nc, wd = ("runtimepack.Microsoft.NETCore.App.Runtime.win-x64/8.0.27",
              "runtimepack.Microsoft.WindowsDesktop.App.Runtime.win-x64/8.0.27")
    rt, nat = b"netcore runtime " * 40 + rnd("prt", 30), rnd("pnat", 700)
    rid = {"App/1.0.0": {"dependencies": {"Ref.Core": "1.0.0"}, "runtime": {"App.dll": {}}},
           nc: {"runtime": {"System.Rt.dll": {"assemblyVersion": "8.0.0.0"}, "System.Absent.dll": {}}},
           wd: {"runtime": {}, "native": {"D3DNative_cor3.dll": {"fileVersion": "10.0"}},
                "resources": {"cs/Win.resources.dll": {"locale": "cs"}}},
           "runtimepack.Microsoft.AspNetCore.App.Runtime.win-x64/8.0.27": {"runtime": {"Asp.dll": {}}},
           "Microsoft.Extensions.Thing/8.0.0": {"runtime": {"Microsoft.Extensions.Thing.dll": {}}},
           "Ref.Core/1.0.0": {"runtime": {"Ref.Core.dll": {}}}}
    deps = deps_json({".NETCoreApp,Version=v8.0": {nc: {"runtime": {"NonRid.dll": {}}}},
                      ".NETCoreApp,Version=v8.0/win-x64": rid})
    entries = [("App.deps.json", deps, True), ("App.runtimeconfig.json", b'{"runtimeOptions": {}}', False),
               ("App.dll", rnd("papp", 300), True), ("System.Rt.dll", rt, True), ("D3DNative_cor3.dll", nat, False),
               ("cs/Win.resources.dll", rnd("psat", 90), True), ("Ref.Core.dll", rnd("pref", 80), True),
               ("Unlisted.dll", rnd("punl", 70), True), ("NonRid.dll", rnd("pnr", 60), True),
               ("Microsoft.Extensions.Thing.dll", rnd("pmx", 50), True), ("Asp.dll", rnd("pasp", 40), True)]
    xp, hp, bp = "engine/DOA4CharacterEditor.exe", "engine/tools/helper.dat", "engine/tools/bad.bin"
    tp2 = "engine/tools/two.exe"  # two deps.json members: which one is the bundle's own is not decided, so none
    dp, da, db = "engine/tools/dual.exe", "engine/tools/dupA.exe", "engine/tools/dupB.exe"
    dup_deps = deps_json({".NETCoreApp,Version=v8.0/win-x64": {nc: {"runtime": {"System.Rt.dll": {}}}}})
    files = {xp: net_bundle(entries), "engine/_internal/python/python.exe": rnd("pp", 80),
             hp: net_bundle([("System.Rt.dll", rt, True)]),  # a bundle with no deps.json, named like no exe
             bp: net_bundle([("Bad.deps.json", b"{not json", False), ("System.Rt.dll", rt, True)]),
             tp2: net_bundle([("A.deps.json", deps, True), ("B.deps.json", deps, True), ("System.Rt.dll", rt, True)]),
             # OP-SDD42 (review 1): a name a runtime pack lists that another package also lists (as runtime, or as
             # resources) has another owner: one bundle entry, perhaps the authors' bytes: not proposed
             dp: net_bundle([("Dual.deps.json", deps_json({".NETCoreApp,Version=v8.0/win-x64": {
                 "App/1.0.0": {"runtime": {"System.Rt.dll": {}}}, nc: {"runtime": {"System.Rt.dll": {}}},
                 wd: {"native": {"D3DNative_cor3.dll": {}}},
                 "Ref.Core/1.0.0": {"resources": {"D3DNative_cor3.dll": {"locale": "xx"}}}}}), True),
                 ("System.Rt.dll", rt, True), ("D3DNative_cor3.dll", nat, False)]),
             # OP-SDD42 (review 2a): two bundle entries of one listed name, the twin of other bytes first or last
             da: net_bundle([("Dup.deps.json", dup_deps, True), ("System.Rt.dll", rt, True),
                             ("System.Rt.dll", rnd("twin", len(rt)), True)]),
             db: net_bundle([("Dup.deps.json", dup_deps, True), ("System.Rt.dll", rnd("twin", len(rt)), True),
                             ("System.Rt.dll", rt, True)]),
             "engine/plain.exe": b"MZ" + rnd("plain", 400)}
    tree = os.path.join(root, "doa2u")
    put_tree(tree, files)
    out = os.path.join(root, "list.json")
    code, text = run(THIRD_PARTY_HELPER, "--tree", tree, "--out", out)
    got = json.loads(read(out).decode("utf-8")).get("files", []) if os.path.isfile(out) else []
    members = {e.get("path"): e for e in got if "!" in e.get("path", "")}
    want = {xp + "!System.Rt.dll": (rt, f"Microsoft .NET runtime pack {nc} (MIT)"),
            xp + "!D3DNative_cor3.dll": (nat, f"Microsoft .NET runtime pack {wd} (MIT)")}
    check(code == 0 and sorted(members) == sorted(want),
          f"third-party helper, member pins: exactly the two runtime-pack assets are proposed: exit {code} "
          f"{sorted(members)}\n{text}")
    check(all(members.get(p, {}).get("source") == s and members.get(p, {}).get("size") == len(b)
              and members.get(p, {}).get("sha256") == hashlib.sha256(b).hexdigest()
              and set(members.get(p, {})) == {"path", "size", "sha256", "source"} for p, (b, s) in want.items()),
          f"third-party helper, member pins: each is the member's own (inflated) size and SHA-256 with its pack: {members}")
    check(sorted(e.get("path") for e in got if "!" not in e.get("path", "")) == ["engine/_internal/python/python.exe"],
          f"third-party helper, member pins: the file pins are unchanged beside them: {[e.get('path') for e in got]}")
    for line in (f"not proposed {xp}!System.Absent.dll: listed by {nc} but not in the bundle",
                 f"no member pins for {hp}: no deps.json member",
                 f"no member pins for {bp}: its deps.json member Bad.deps.json does not parse",
                 f"no member pins for {tp2}: 2 deps.json members",
                 f"not proposed {dp}!System.Rt.dll: listed by 2 packages ['App/1.0.0', '{nc}']",
                 f"not proposed {dp}!D3DNative_cor3.dll: listed by 2 packages ['Ref.Core/1.0.0', '{wd}']",
                 f"not proposed {da}!System.Rt.dll: 2 bundle entries of that name",
                 f"not proposed {db}!System.Rt.dll: 2 bundle entries of that name"):
        check(line in text, f"third-party helper, member pins: printed: {line!r}\n{text}")
    check("doa2u_third_party: 1 proposed, 2 member pins proposed" in text,
          f"third-party helper, member pins: the summary counts the member pins:\n{text}")


# ---- tools/doa2u_asset.py: the DOA2U importer asset and the game-bytes gate it runs (importer download plan, Task 5) --

ASSET = os.path.join(TOOLS, "doa2u_asset.py")
FIXTURES = os.path.join(HOST, "fixtures")
PIN_FILE = "doa2u_importer_pin.txt"
PIN_KEYS = ("name", "sha256", "zip_bytes", "unpacked_bytes", "files", "content_id", "library_version")
ZIP_TIME = (1980, 1, 1, 0, 0, 0)
# The entries' external attributes: MS-DOS "archive". zipfile turns 0 into 0o600 << 16, so 0 cannot be written.
ZIP_ATTR = 0x20
# The Python and zlib the committed fixture zip was made with (tests/host/fixtures/doa2u_asset_small.zip). Another zlib
# build (Python 3.14's Windows builds ship zlib-ng; older ones zlib) may deflate the same bytes differently, and another
# Python's zipfile may write its headers differently, so elsewhere the fixture is compared entry by entry and the zip's
# own bytes are not (test_asset_fixture_current prints which ran).
FIXTURE_MAKER = ("3.14", "1.3.1.zlib-ng")


def doa2u_tree(root, extra=None, drop=()):
    t = os.path.join(root, "tree")
    files = {"engine/DOA4CharacterEditor.exe": rnd("e", 500), "engine/README.txt": b"credits\r\n",
             "engine/_internal/python/python.exe": rnd("p", 300), "engine/_internal/zeta.bin": rnd("z", 70),
             "engine/_internal/Alpha.txt": b"A", "importer/doa2u_importer/__init__.py": b"#\n",
             "importer/doa2u_importer/data/version.json": b"{\"conversion_version\": 1, \"library_version\": 1}"}
    files.update(extra or {})
    for rel in drop:
        del files[rel]
    put_tree(t, files)
    return t, files


def game_side(root, names=("default.xex", "chrtwo.afs", "datadvd.afs"), folder="gameside"):
    """Synthetic game files named like the real game side (OP-SDD39 B m2: the stage requires these names): the first
    holds rnd("gameside", 5000), the others are empty, so the side's size stays 5000 bytes."""
    paths = []
    for i, n in enumerate(names):
        p = os.path.join(root, folder, n)
        if not os.path.isfile(p):
            write(p, rnd("gameside", 5000) if i == 0 else b"")
        paths.append(p)
    return paths


def check_tree(root, tree, name="check.json", pins=None, games=None):
    code, text, _rep = gbc(root, tree, game_side(root) if games is None else games, name=name, pins=pins)
    return code, text, os.path.join(root, name)


def asset_doa2u(root, tree, report, *extra, out_name="out", previous=None, min_game="1"):
    """tools/doa2u_asset.py over tree and report into root/out_name. min_game: --min-game-bytes (the synthetic game
    sides are a few KB), or None to leave it at its 1 GiB default. previous: --previous, or None."""
    out = os.path.join(root, out_name)
    args = (["--doa2u", tree] if tree is not None else []) + (["--doa2u-check", report] if report is not None else [])
    args += ["--out", out]
    args += ["--min-game-bytes", min_game] if min_game is not None else []
    args += ["--previous", previous] if previous is not None else []
    code, text = run(ASSET, *args, *extra)
    return code, text, out


def test_asset_gate_game_side_bound(root):
    # a passing report is bound to a real-sized game side (fix round 1, Minor 3): 1 GiB by default
    tree, _files = doa2u_tree(root)
    ccode, _t, rp = check_tree(root, tree)
    code, text, out = asset_doa2u(root, tree, rp, min_game=None)
    check(ccode == 0 and code == 1 and "1073741824" in text and "5000" in text,
          f"asset, a report over a 5000-byte game side, default bound: refused naming both sizes: exit {code}\n{text}")
    check(staged_names(out) == [], "asset, a small game side: nothing written")
    code, text, out = asset_doa2u(root, tree, rp, min_game="5001", out_name="out_5001")
    check(code == 1 and "5001" in text, f"asset --min-game-bytes 5001 over 5000 bytes: refused: exit {code}\n{text}")
    code, text, out = asset_doa2u(root, tree, rp, min_game="5000", out_name="out_5000")
    check(code == 0, f"asset --min-game-bytes 5000 over 5000 bytes: written (the bound is inclusive): exit {code}\n{text}")
    check("game side: 3 files, 5000 bytes" in text and "low-information" in text,
          f"asset: the report's game side and skip counts are printed:\n{text}")
    check("packaged candidates dropped: period 0, majority 0, progression 0, runs 0" in text
          and "game period 0, majority 0, progression 0, runs 0" in text,
          f"asset: the skip counts name every reason, the packaged ones as candidates dropped:\n{text}")
    rep = json.loads(read(rp).decode("utf-8"))
    rep["game"] = []
    empty = os.path.join(root, "empty_game.json")
    write(empty, json.dumps(rep).encode("utf-8"))
    code, text, out = asset_doa2u(root, tree, empty, min_game="0", out_name="out_empty")
    check(code == 1 and "no game file" in text, f"asset, a report with no game file: refused: exit {code}\n{text}")
    check(staged_names(out) == [], "asset, a report with no game file: nothing written")


def repo_copy(root, pins):
    """A copy of tools/ (doa2u_asset.py and doa2u_stage.py, which it imports, with the importer's templates.json) under
    root/repo whose doa2u_third_party.json holds pins [(path, bytes, source)]; returns (its doa2u_asset.py, its list)."""
    repo = os.path.join(root, "repo")
    shutil.copytree(TOOLS, os.path.join(repo, "tools"), ignore=shutil.ignore_patterns("__pycache__"))
    lp = os.path.join(repo, "tools", "doa2u_third_party.json")
    with open(lp, "w", encoding="utf-8") as f:
        json.dump({"files": [{"path": p, "size": len(b), "sha256": hashlib.sha256(b).hexdigest(), "source": s}
                             for p, b, s in pins]}, f)
    return os.path.join(repo, "tools", "doa2u_asset.py"), lp


def test_asset_gate_third_party_bound(root):
    # R2-2: a report made with another third-party list, or one whose third_party file is not pinned in the
    # repository's list as checked, refuses
    tree, _files = doa2u_tree(root)
    ccode, _t, rp = check_tree(root, tree)
    code, text, _out = asset_doa2u(root, tree, rp, out_name="out_ok")
    check(ccode == 0 and code == 0, f"asset: a report made with the repository's list is accepted: exit {code}\n{text}")
    ccode, _t, rp2 = check_tree(root, tree, name="check_test_list.json", pins=[("engine/_internal/zeta.bin", b"z", "x")])
    code, text, out = asset_doa2u(root, tree, rp2, out_name="out_list")
    check(ccode == 0 and code == 1 and "third-party list" in text and staged_names(out) == [],
          f"asset: a report made with a test --third-party list refuses: exit {code}\n{text}")
    rep = json.loads(read(rp).decode("utf-8"))
    rep["third_party"] = [{"path": "engine/_internal/zeta.bin", "source": "x", "whole_file": [], "run_count": 0,
                           "matched_bytes": 0, "runs": []}]
    rp3 = os.path.join(root, "check_unpinned.json")
    write(rp3, json.dumps(rep).encode("utf-8"))
    code, text, out = asset_doa2u(root, tree, rp3, out_name="out_unpinned")
    check(code == 1 and "not pinned" in text and "engine/_internal/zeta.bin" in text and staged_names(out) == [],
          f"asset: a report whose third_party file is not in the committed list refuses: exit {code}\n{text}")


def test_asset_gate_third_party_print(root):
    # fix round 2, OP-SDD18 (b): the gate prints the allow-listed and third-party counts and matched byte totals
    gs = rnd("gameside", 5000)  # check_tree's game side (game_side(): its default.xex)
    games = game_side(root)
    pinned = "engine/_internal/python/DLLs/libz.dll"
    lib = rnd("lz0", 9) + gs[1000:1200] + rnd("lz1", 20)          # covers the aligned chunks at 1024 and 1088
    rig = rnd("rg0", 3) + gs[2000:2300] + rnd("rg1", 20)          # the chunks at 2048, 2112, 2176: 192 bytes
    tree, _files = doa2u_tree(root, extra={pinned: lib, "engine/_internal/data/rig.json": rig})
    # R2-2: the gate accepts only reports made with the repository's list, so this row runs a copy of the tools whose
    # list pins libz.dll, and checks with that list
    asset_copy, lp = repo_copy(root, [(pinned, lib, "zlib 1.x")])
    ccode, ctext, _rep = gbc(root, tree, games, "--third-party", lp)
    rp = os.path.join(root, "check.json")
    global ASSET
    saved, ASSET = ASSET, asset_copy
    try:
        code, text, out = asset_doa2u(root, tree, rp)
    finally:
        ASSET = saved
    # OP-SDD42 (minor 6): files and container members are counted apart
    check(ccode == 0 and code == 0
          and "doa2u check: third-party (pinned): 1 files, 0 members, 128 bytes matched, 1 runs" in text
          and "doa2u check: allow-listed: 1 files, 0 members, 192 bytes matched, 1 runs" in text,
          f"asset: the allow-listed and third-party totals are printed: check {ccode}, asset {code}\n{ctext}\n{text}")
    # OP-SDD39: a pinned container's member that holds game bytes is listed under third_party as <zip>!<member>; the
    # gate accepts it through the zip's pin, and refuses it when the report names a member of an unpinned file
    sub = os.path.join(root, "member")
    zp = "engine/_internal/python/python312.zip"
    z = zip_bytes([("lib/m.pyc", b"pyc padding " * 100 + gs[1000:1200] + b"tail")])
    tree, _files = doa2u_tree(sub, extra={zp: z})
    asset_copy, lp = repo_copy(sub, [(zp, z, "CPython 3.12.x")])
    ccode, ctext, rep = gbc(sub, tree, game_side(sub), "--third-party", lp)
    rp = os.path.join(sub, "check.json")
    rp2 = os.path.join(sub, "check_bad.json")
    bad = dict(rep, third_party=[dict(e, path="engine/_internal/zeta.bin!x") for e in rep.get("third_party", [])])
    write(rp2, json.dumps(bad).encode("utf-8"))
    saved, ASSET = ASSET, asset_copy
    try:
        code, text, _out = asset_doa2u(sub, tree, rp)
        code2, text2, out2 = asset_doa2u(sub, tree, rp2, out_name="out_bad")
    finally:
        ASSET = saved
    check(ccode == 0 and sorted(by_path(rep, "third_party")) == [zp, zp + "!lib/m.pyc"] and code == 0,
          f"asset: a pinned zip's member with game bytes passes through the zip's pin: check {ccode} "
          f"{sorted(by_path(rep, 'third_party'))}, asset {code}\n{ctext}\n{text}")
    check(code2 == 1 and "not pinned" in text2 and "zeta.bin!x" in text2 and staged_names(out2) == [],
          f"asset: a member of an unpinned file listed as third-party refuses: exit {code2}\n{text2}")


def test_asset_gate_member_pin(root):
    # OP-SDD41: a third_party member <file>!<member> passes through its own member pin, matched on the report's
    # members list (path, size, sha256), when its tree file is not pinned; without that pin, or with a pin of other
    # bytes, it refuses naming the member
    gs = rnd("gameside", 5000)  # check_tree's game side (game_side(): its default.xex)
    xp = "engine/DOA4CharacterEditor.exe"
    mp = xp + "!System.Rt.dll"
    rt = b"runtime text " * 100 + gs[1000:1200] + b"tail"
    exe = net_bundle([("System.Rt.dll", rt, True), ("Own.dll", b"editor code " * 40, True)])
    tree, _files = doa2u_tree(root, extra={xp: exe})
    ms = "Microsoft .NET runtime pack runtimepack.Microsoft.NETCore.App.Runtime.win-x64/8.0.27 (MIT)"
    asset_copy, lp = repo_copy(root, [(mp, rt, ms)])
    ccode, ctext, rep = gbc(root, tree, game_side(root), "--third-party", lp)
    rp = os.path.join(root, "check.json")
    global ASSET
    saved, ASSET = ASSET, asset_copy
    try:
        code, text, out = asset_doa2u(root, tree, rp)
        # the same report, the repository's list without the member pin (path unchanged, so the report's list binds)
        write(lp, json.dumps({"files": []}).encode("utf-8"))
        code2, text2, out2 = asset_doa2u(root, tree, rp, out_name="out_nopin")
        # the member pin's path listed with other bytes: not the member as checked
        write(lp, json.dumps({"files": [{"path": mp, "size": len(rt), "sha256": hashlib.sha256(rt + b"x").hexdigest(),
                                         "source": ms}]}).encode("utf-8"))
        code3, text3, out3 = asset_doa2u(root, tree, rp, out_name="out_otherpin")
    finally:
        ASSET = saved
    check(ccode == 0 and sorted(by_path(rep, "third_party")) == [mp] and code == 0 and staged_names(out) != [],
          f"asset: a member third-party through its own member pin is accepted: check {ccode} "
          f"{sorted(by_path(rep, 'third_party'))}, asset {code}\n{ctext}\n{text}")
    # OP-SDD42 (minor 6): the member is counted as a member, not as a file (game bytes 1000-1199 cover the aligned
    # chunks at 1024 and 1088: 128 bytes, one run)
    check("doa2u check: third-party (pinned): 0 files, 1 members, 128 bytes matched, 1 runs" in text,
          f"asset: the third-party print counts the pinned member as a member:\n{text}")
    for c, t, o, what in ((code2, text2, out2, "removed"), (code3, text3, out3, "of other bytes")):
        check(c == 1 and "not pinned" in t and mp in t and staged_names(o) == [],
              f"asset: the member pin {what}: refused naming the member: exit {c}\n{t}")


def test_asset_report_inside_tree_helper(root):
    # a report on another drive is not inside the tree, and never a traceback (fix round 1, Minor 5)
    rs = load("doa2u_asset")
    f = getattr(rs, "report_inside_tree", None)
    check(callable(f), "doa2u_asset.report_inside_tree exists")
    if not callable(f):
        return
    cases = [(os.path.join(root, "tree"), os.path.join(root, "tree", "x", "r.json"), True),
             (os.path.join(root, "tree"), os.path.join(root, "tree2", "r.json"), False),
             (os.path.join(root, "tree"), os.path.join(root, "r.json"), False)]
    if os.name == "nt":
        cases += [("C:\\a\\tree", "D:\\a\\tree\\r.json", False), ("C:\\a\\tree", "c:\\A\\TREE\\r.json", True)]
    for tree, report, want in cases:
        try:
            got = f(tree, report)
        except Exception as e:
            got = f"raised {e!r}"
        check(got is want, f"report_inside_tree({tree!r}, {report!r}) is {want}: {got}")


def content_id_of(files):
    """Spec 4.1's content_id, from {path: bytes}: SHA-256 over '<path>\\t<size>\\t<sha256>\\n' in bytewise path order."""
    order = sorted(files, key=lambda r: r.encode("utf-8"))
    text = "".join(f"{r}\t{len(files[r])}\t{hashlib.sha256(files[r]).hexdigest()}\n" for r in order)
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def marker_of(cid, lv):
    return ('{"content_id": "' + cid + '", "library_version": ' + str(lv) + '}\n').encode("utf-8")


def asset_name(files):
    return f"DOA2U-importer-{content_id_of(files)[:12]}.zip"


def want_pin(zip_path, files, lv):
    """The seven pin lines (LF) recomputed from the tree's files and the zip file's own bytes."""
    cid = content_id_of(files)
    z = read(zip_path) if os.path.isfile(zip_path) else b""
    values = (asset_name(files), hashlib.sha256(z).hexdigest(), len(z),
              sum(len(d) for d in files.values()) + len(marker_of(cid, lv)), len(files) + 1, cid, lv)
    return "".join(f"{k}={v}\n" for k, v in zip(PIN_KEYS, values))


def zip_entries(zp):
    """([ZipInfo] in the file's order, {name: bytes}); ([], {}) when the zip is missing."""
    if not os.path.isfile(zp):
        return [], {}
    with zipfile.ZipFile(zp) as z:
        infos = z.infolist()
        return infos, {i.filename: z.read(i) for i in infos}


def test_asset_accepted(root):
    # spec 4.2: entries doa2u/<path> in bytewise order then the marker; fixed dates, no extra fields, attributes 0;
    # the pin's seven values recomputed here from the tree and the zip file
    tree, files = doa2u_tree(root, extra={"engine/_internal/data/notes.txt": b"compressible text, line after line\n" * 300})
    ccode, ctext, rp = check_tree(root, tree)
    check(ccode == 0, f"asset: the tree's check passes: exit {ccode}\n{ctext}")
    os.makedirs(os.path.join(tree, "engine", "emptydir"))  # an empty folder holds no file: the file list is unchanged
    code, text, out = asset_doa2u(root, tree, rp)
    check(code == 0, f"asset: exit {code}\n{text}")
    name = asset_name(files)
    check(staged_names(out) == sorted([name, PIN_FILE]), f"asset: <out> holds exactly the zip and the pin: {staged_names(out)}")
    zp = os.path.join(out, name)
    infos, data = zip_entries(zp)
    order = sorted(files, key=lambda r: r.encode("utf-8"))
    check(order != sorted(files, key=str.casefold), "asset: the tree's bytewise order is not its case-folded order")
    want_names = ["doa2u/" + r for r in order] + ["doa2u/importer.json"]
    check([i.filename for i in infos] == want_names, f"asset: zip entries in order: {[i.filename for i in infos]}")
    check(all(data.get("doa2u/" + r) == d for r, d in files.items()), "asset: each doa2u/ entry equals the tree file")
    cid = content_id_of(files)
    check(data.get("doa2u/importer.json") == marker_of(cid, 1),
          f"asset: the marker's bytes: {data.get('doa2u/importer.json')!r}")
    # one check over every entry (a fixed check count whatever the zip holds)
    bad = [f"{i.filename}: date {i.date_time}, extra {i.extra!r}, attributes {i.external_attr:#x}, system "
           f"{i.create_system}, method {i.compress_type}" for i in infos
           if not (i.date_time == ZIP_TIME and i.extra == b"" and i.external_attr == ZIP_ATTR and i.create_system == 0
                   and i.compress_type == zipfile.ZIP_DEFLATED and not i.is_dir())]
    check(infos != [] and bad == [], f"asset: every entry dated {ZIP_TIME}, no extra field, attributes {ZIP_ATTR:#x}, "
                                     f"system 0, DEFLATE: {len(infos)} entries, wrong: {bad}")
    pin = read(os.path.join(out, PIN_FILE)) if os.path.isfile(os.path.join(out, PIN_FILE)) else b""
    want = want_pin(zp, files, 1)
    check(pin == want.encode("ascii"), f"asset: the pin file's seven lines\n{pin!r}\nwant\n{want!r}")
    check(want in text.replace("\r\n", "\n"), f"asset: the pin lines are printed:\n{text}")
    longest = max(want_names, key=len)
    check(f"longest entry path: {len(longest)} chars ({longest})" in text, f"asset: the longest entry is printed:\n{text}")
    rname = os.path.basename(rp)
    check(not any(n.endswith(rname) for n in data), "asset: the check report is not zipped")


def test_asset_same_bytes_twice(root):
    # two runs over one tree, two seconds apart (a zip date taken from the clock would differ): the same zip and pin
    tree, _files = doa2u_tree(root, extra={"engine/_internal/data/notes.txt": b"compressible text\n" * 300})
    _c, _t, rp = check_tree(root, tree)
    code1, text1, out1 = asset_doa2u(root, tree, rp, out_name="out1")
    time.sleep(2.1)
    code2, text2, out2 = asset_doa2u(root, tree, rp, out_name="out2")
    a, b = tree_files(out1), tree_files(out2)
    check(code1 == 0 and code2 == 0 and len(a) == 2 and a == b,
          f"asset twice: the same two files, byte for byte: exit {code1}/{code2}, {sorted(a)} {sorted(b)}\n{text1}\n{text2}")


def test_asset_previous(root):
    tree, files = doa2u_tree(root, extra={"engine/_internal/data/notes.txt": b"compressible text, again and again\n" * 300})
    _c, _t, rp = check_tree(root, tree)
    code, text, first = asset_doa2u(root, tree, rp, out_name="first")
    zp = os.path.join(first, asset_name(files))
    check(code == 0 and os.path.isfile(zp), f"asset (previous): the first run: exit {code}\n{text}")
    # the same entries deflated at level 1: the same content_id, other bytes
    prev = os.path.join(root, "previous_level1.zip")
    infos, data = zip_entries(zp)
    with zipfile.ZipFile(prev, "w") as z:
        for i in infos:
            z.writestr(i, data[i.filename], compress_type=zipfile.ZIP_DEFLATED, compresslevel=1)
    check(infos != [] and read(prev) != read(zp), "asset (previous): the level-1 copy's bytes differ from the asset's")
    code, text, out = asset_doa2u(root, tree, rp, out_name="second", previous=prev)
    check(code == 1 and f"same importer content as {prev}: upload that file again and keep its pin" in text,
          f"asset --previous, same content_id, other bytes: refused: exit {code}\n{text}")
    check(staged_names(out) == [], f"asset --previous refused: nothing written: {staged_names(out)}")
    code, text, out = asset_doa2u(root, tree, rp, out_name="third", previous=zp)
    check(code == 0 and tree_files(out) == tree_files(first),
          f"asset --previous, the same bytes: accepted, the same zip and pin: exit {code}\n{text}")
    # T5-m3: a previous zip whose marker names this tree's content_id but whose files are not that content (one byte
    # changed; one file left out) is refused: the marker alone is not trusted
    tampered = [("a byte changed", lambda n, d: d[:-1] + bytes([d[-1] ^ 1]) if n == "doa2u/engine/README.txt" else d),
                ("a file left out", lambda n, d: None if n == "doa2u/engine/_internal/Alpha.txt" else d)]
    for i, (what, change) in enumerate(tampered):
        bad = os.path.join(root, f"previous_tampered{i}.zip")
        with zipfile.ZipFile(bad, "w") as z:
            for info in infos:
                d = change(info.filename, data[info.filename])
                if d is not None:
                    z.writestr(info, d, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
        _bi, bdata = zip_entries(bad)
        check(bdata.get("doa2u/importer.json") == marker_of(content_id_of(files), 1) and bdata != data,
              f"asset --previous, {what}: the copy keeps this tree's marker and differs from the asset")
        code, text, out = asset_doa2u(root, tree, rp, out_name=f"tampered{i}", previous=bad)
        check(code == 1 and "doa2u_asset: previous zip refused: its marker does not match its files" in text
              and staged_names(out) == [], f"asset --previous, {what}: refused, nothing written: exit {code}\n{text}")
    # a previous asset of other content: accepted
    sub = os.path.join(root, "other")
    tree2, files2 = doa2u_tree(sub, extra={"engine/_internal/data/other.txt": b"another importer"})
    _c, _t, rp2 = check_tree(sub, tree2)
    code, text, other = asset_doa2u(sub, tree2, rp2)
    zp2 = os.path.join(other, asset_name(files2))
    check(code == 0 and content_id_of(files2) != content_id_of(files), f"asset (previous): another tree's asset: exit {code}")
    code, text, out = asset_doa2u(root, tree, rp, out_name="fourth", previous=zp2)
    check(code == 0 and tree_files(out) == tree_files(first),
          f"asset --previous of another content_id: accepted, this tree's zip and pin: exit {code}\n{text}")
    # a previous file that is no importer zip: refused naming it
    bogus = os.path.join(root, "bogus.zip")
    write(bogus, b"not a zip")
    code, text, out = asset_doa2u(root, tree, rp, out_name="fifth", previous=bogus)
    check(code == 1 and f"--previous {bogus}: not a DOA2U importer zip" in text and staged_names(out) == [],
          f"asset --previous <not a zip>: refused naming it: exit {code}\n{text}")
    # Task 6a review n1: a previous zip whose marker reads but another entry cannot be read (encrypted: flag bit 0, so
    # zipfile raises RuntimeError; an unknown compression method 99: NotImplementedError) is refused, not a traceback
    entry = b"doa2u/engine/README.txt"
    for i, (what, error, field) in enumerate([("encrypted", "RuntimeError", "flags"),
                                              ("compression 99", "NotImplementedError", "method")]):
        b = bytearray(read(zp))
        local = [m.start() for m in re.finditer(re.escape(b"PK" + bytes([3, 4])), b)
                 if b[m.start() + 30:m.start() + 30 + len(entry)] == entry]
        central = [m.start() for m in re.finditer(re.escape(b"PK" + bytes([1, 2])), b)
                   if b[m.start() + 46:m.start() + 46 + len(entry)] == entry]
        offsets = [local[0] + 6, central[0] + 8] if field == "flags" else [local[0] + 8, central[0] + 10]
        for off in offsets if len(local) == 1 and len(central) == 1 else []:
            (v,) = struct.unpack_from("<H", b, off)
            struct.pack_into("<H", b, off, v | 1 if field == "flags" else 99)
        bad = os.path.join(root, f"previous_unreadable{i}.zip")
        write(bad, bytes(b))
        with zipfile.ZipFile(bad) as z:
            got = z.getinfo(entry.decode("ascii"))
            marker_ok = z.read("doa2u/importer.json") == marker_of(content_id_of(files), 1)
        check(len(local) == 1 and len(central) == 1 and marker_ok
              and (got.flag_bits & 1 if field == "flags" else got.compress_type == 99),
              f"asset --previous, {what} entry: the copy has it ({got.flag_bits:#x}, method {got.compress_type})")
        code, text, out = asset_doa2u(root, tree, rp, out_name=f"unreadable{i}", previous=bad)
        check(code == 1 and f"doa2u_asset: refused: --previous {bad}: not a DOA2U importer zip" in text
              and f"({error}: " in text and "Traceback" not in text and staged_names(out) == [],
              f"asset --previous, {what} entry: refused naming it, no traceback: exit {code}\n{text}")


def test_asset_no_version(root):
    vj = "importer/doa2u_importer/data/version.json"
    rows = [("missing", None, "no readable library_version"),
            ("string", b'{"library_version": "1"}', "library_version '1' is not an integer of at least 1"),
            ("bool", b'{"library_version": true}', "library_version True is not an integer of at least 1"),
            ("zero", b'{"library_version": 0}', "library_version 0 is not an integer of at least 1"),
            ("no key", b'{"conversion_version": 1}', "no readable library_version")]
    for label, body, needle in rows:
        sub = os.path.join(root, label.replace(" ", "_"))
        tree, _files = doa2u_tree(sub, drop=(vj,))
        if body is not None:
            write(os.path.join(tree, *vj.split("/")), body)
        _c, _t, rp = check_tree(sub, tree)
        code, text, out = asset_doa2u(sub, tree, rp)
        check(code == 1 and "doa2u/" + vj in text and needle in text,
              f"asset, version.json {label}: refused ({needle}): exit {code}\n{text}")
        check(staged_names(out) == [], f"asset, version.json {label}: nothing written")


def test_asset_content_id(root):
    # files created out of order, nested folders, names whose bytewise order is not their case-folded order (B.txt,
    # a.txt) nor their folder-walk order (d-e.txt sorts before d/f.txt bytewise, after it folder by folder)
    files = {"z/last.txt": b"last", "d/f.txt": b"in d", "B.txt": b"upper", "d-e.txt": b"beside d", "a.txt": b"lower",
             "engine/_internal/python/python.exe": b"python stand-in",
             "importer/doa2u_importer/data/version.json": b'{"library_version": 3}'}
    tree = os.path.join(root, "tree")
    put_tree(tree, files)
    _c, _t, rp = check_tree(root, tree)
    code, text, out = asset_doa2u(root, tree, rp)
    want = content_id_of(files)
    pin = read(os.path.join(out, PIN_FILE)).decode("ascii") if os.path.isfile(os.path.join(out, PIN_FILE)) else ""
    _i, data = zip_entries(os.path.join(out, f"DOA2U-importer-{want[:12]}.zip"))
    check(code == 0 and f"content_id={want}\n" in pin and data.get("doa2u/importer.json") == marker_of(want, 3),
          f"asset: content_id is the formula's value {want}: exit {code}\n{pin}\n{text}")

    def digest(lines):
        return hashlib.sha256("".join(lines).encode("utf-8")).hexdigest()

    sha = {r: hashlib.sha256(d).hexdigest() for r, d in files.items()}
    byte_order = sorted(files, key=lambda r: r.encode("utf-8"))
    wrong = {"size and sha swapped": digest(f"{r}\t{sha[r]}\t{len(files[r])}\n" for r in byte_order),
             "case-folded order": digest(f"{r}\t{len(files[r])}\t{sha[r]}\n" for r in sorted(files, key=str.casefold)),
             "folder-walk order": digest(f"{r}\t{len(files[r])}\t{sha[r]}\n" for r in sorted(files, key=lambda r: r.split("/"))),
             "names only": digest(f"{r}\n" for r in byte_order),
             "marker included": content_id_of(dict(files, **{"importer.json": marker_of(want, 3)}))}
    for what, value in wrong.items():
        check(value != want, f"asset content_id fixture: {what} gives another value")


ENTRY_NAMES = os.path.join(FIXTURES, "doa2u_entry_names.txt")
# every verdict EntryProblem's name rules give ("" = accepted), in its order
ENTRY_VERDICTS = ("", "a control character", "a backslash", "a colon", "an absolute path", "outside doa2u/",
                  "an empty name", "a folder entry", "an empty part", "a . part", "a .. part",
                  "a part ending in a dot or space", "a reserved name", "a duplicate name")
HEX_ESCAPE = re.compile(re.escape(chr(92)) + "x([0-9a-f]{2})")


def entry_names_table():
    """[(line number, verdict, [names])] of tests/host/fixtures/doa2u_entry_names.txt, which the unpack host test reads
    too (row entry_names_table); verdict "" = accepted. \\xNN in a name is the byte NN of the name's UTF-8."""
    rows = []
    text = read(ENTRY_NAMES).decode("ascii") if os.path.isfile(ENTRY_NAMES) else ""
    for n, line in enumerate(text.split("\n"), 1):
        if not line or line.startswith("#"):
            continue
        verdict, *names = line.split("\t")
        names = [HEX_ESCAPE.sub(lambda m: chr(int(m.group(1), 16)), x).encode("latin-1").decode("utf-8") for x in names]
        rows.append((n, "" if verdict == "ok" else verdict, names))
    return rows


def test_asset_entry_names_table(root):
    # T5-m2: the tool's copy of the game's entry-name rules (EntryProblem, P5) gives the game's verdict on every line
    # of the table the unpack host test holds EntryProblem to; the names of a line share one seen set (duplicates)
    rs = load("doa2u_asset")
    problem = getattr(rs, "entry_name_problem", None)
    check(callable(problem), "doa2u_asset.entry_name_problem exists")
    rows = entry_names_table()
    for n, verdict, names in rows:
        seen = set()
        got = "(no name)"
        for i, name in enumerate(names):
            try:  # one check per line whatever the rules do
                got = problem(name, seen) if callable(problem) else "(no entry_name_problem)"
            except Exception as e:
                got = f"raised {type(e).__name__}: {e}"
            if i + 1 < len(names) and got:
                got = "an earlier name refused: " + got
                break
        check(got == verdict, f"entry names table line {n}: {names!a}: {got!a}, want {verdict!a}")  # !a: cp1252 pipes
    check(len(rows) >= 60 and {v for _n, v, _x in rows} == set(ENTRY_VERDICTS),
          f"entry names table: at least 60 lines and a line for every verdict: {len(rows)} lines, "
          f"{sorted({v for _n, v, _x in rows})}")


def long_path(top, rel=""):
    """top (absolute) joined with the '/' path rel, in Windows' \\\\?\\ form (names ending in a dot or space, device
    names); plain elsewhere. Only top goes through abspath: GetFullPathName strips a trailing dot or space from rel."""
    path = os.path.join(os.path.abspath(top), *[p for p in rel.split("/") if p])
    return chr(92) * 2 + "?" + chr(92) + path if os.name == "nt" else path


def test_asset_entry_names_refused(root):
    # T5-m2 through the tool: a tree whose file or folder name the game's reader refuses is refused naming the entry
    # and the rule, before anything is read or zipped; nothing is written. The marker's own name counts (a tree file
    # importer.json, in any case, would be a second doa2u/importer.json). Rows a file system cannot hold are skipped.
    rows = [("marker name", "importer.json", True, "doa2u/importer.json: a duplicate name"),
            ("marker name, other case", "IMPORTER.JSON", True, "doa2u/importer.json: a duplicate name"),
            ("trailing dot", "engine/notes.", False, "doa2u/engine/notes.: a part ending in a dot or space"),
            ("trailing space", "engine/notes ", False, "doa2u/engine/notes : a part ending in a dot or space"),
            ("folder with a trailing dot", "engine/dir./x.txt", False, "doa2u/engine/dir.: a part ending in a dot or space"),
            ("device name", "engine/CON.txt", False, "doa2u/engine/CON.txt: a reserved name"),
            ("device folder", "engine/aux/x.txt", False, "doa2u/engine/aux: a reserved name")]
    if os.name != "nt":  # names Windows cannot hold at all
        rows += [("control byte", "engine/a" + chr(1) + "b", False, "a control character"),
                 ("backslash", "engine/a" + chr(92) + "b", False, "a backslash"),
                 ("colon", "engine/a:b", False, "a colon"),
                 ("case twins", "engine/Twin.txt", False, "doa2u/engine/twin.txt: a duplicate name")]
    else:
        print("asset entry names: control byte, backslash, colon and case-twin rows skipped (Windows cannot hold them; "
              "the table test covers their rules)")
    subs = []
    try:
        for i, (label, rel, before_check, needle) in enumerate(rows):
            sub = os.path.join(root, f"n{i}")
            subs.append(sub)
            tree, _files = doa2u_tree(sub, extra={"engine/twin.txt": b"twin"} if label == "case twins" else None)
            if before_check:  # a name every file system holds: the check report covers it, so only the name rule refuses
                write(os.path.join(tree, *rel.split("/")), b"a tree file")
            ccode, ctext, rp = check_tree(sub, tree)
            if not before_check:
                p = long_path(tree, rel)
                os.makedirs(os.path.dirname(p), exist_ok=True)
                with open(p, "wb") as f:
                    f.write(b"a tree file")
            out = os.path.join(sub, "out")
            try:
                p = subprocess.run([sys.executable, "-I", ASSET, "--doa2u", tree, "--doa2u-check", rp, "--out", out,
                                    "--min-game-bytes", "1"], capture_output=True, text=True, encoding="utf-8",
                                   errors="replace", timeout=120, stdin=subprocess.DEVNULL)
                code, text = p.returncode, p.stdout + p.stderr
            except subprocess.TimeoutExpired:
                code, text = None, "(timed out)"
            # precondition: the odd name is in the tree as written (no path layer stripped or rewrote it)
            folder, name = rel.split("/")[:2] if "/" in rel else ("", rel)
            try:
                have = os.listdir(long_path(tree, folder))
            except OSError as e:
                have = [f"(cannot list: {e})"]
            check(name in have and ccode == 0 and code == 1 and "doa2u_asset: entry refused: " in text
                  and needle in text and "Traceback" not in text,
                  f"asset, a tree with {label} ({rel!r}): refused ({needle}): check {ccode}, exit {code}, "
                  f"tree/{folder} holds {have!a}\n{text}")
            check(staged_names(out) == [], f"asset, a tree with {label}: nothing written")
    finally:
        for sub in subs:  # the main loop's rmtree cannot remove names ending in a dot or space on Windows
            shutil.rmtree(long_path(sub), ignore_errors=True)
    check(not any(os.path.exists(sub) for sub in subs), f"asset entry names: every row's folder removed: {subs}")


def fixture_tree(root):
    """The synthetic tree of tests/host/fixtures/doa2u_asset_small.{zip,pin}: fixed texts (no game bytes), a fake
    python.exe, library_version 7, a non-ASCII name, an empty file and a nested compressible file."""
    files = {"engine/_internal/python/python.exe": b"fake python.exe: the unpack host test's round trip\n",
             "engine/README.txt": b"synthetic DOA2U importer tree for the unpack round trip\r\n",
             "engine/_internal/data/empty.bin": b"",
             "engine/_internal/data/deep/er/still/text.txt": b"a line the deflate stream can shorten\n" * 200,
             # "caf<e acute> notes.txt", built from a code point so this file stays ASCII. Not a CJK name:
             # game_bytes_check.py prints each name and stops on one its console code page cannot encode (cp1252 here)
             "engine/_internal/data/caf" + chr(0xE9) + " notes.txt": b"non-ASCII name: the UTF-8 flag\n",
             "importer/doa2u_importer/__init__.py": b"# synthetic\n",
             "importer/doa2u_importer/data/version.json": b'{"conversion_version": 1, "library_version": 7}\n'}
    tree = os.path.join(root, "fixture_tree")
    put_tree(tree, files)
    return tree, files


def test_asset_fixture_current(root):
    # the unpack host test reads these two files back with the game's reader (unpack_asset_tool_zip): they must be what
    # the tool makes today from fixture_tree(). RELEASE_TOOLS_WRITE_FIXTURE=1 writes them instead (the generation run).
    tree, files = fixture_tree(root)
    _c, _t, rp = check_tree(root, tree)
    code, text, out = asset_doa2u(root, tree, rp)
    name = asset_name(files)
    made_zip, made_pin = os.path.join(out, name), os.path.join(out, PIN_FILE)
    check(code == 0 and os.path.isfile(made_zip) and os.path.isfile(made_pin), f"asset (fixture): exit {code}\n{text}")
    fz, fp = os.path.join(FIXTURES, "doa2u_asset_small.zip"), os.path.join(FIXTURES, "doa2u_asset_small.pin")
    if os.environ.get("RELEASE_TOOLS_WRITE_FIXTURE") == "1" and code == 0:
        os.makedirs(FIXTURES, exist_ok=True)
        shutil.copyfile(made_zip, fz)
        shutil.copyfile(made_pin, fp)
        print(f"wrote {fz} and {fp} (zlib {zlib.ZLIB_RUNTIME_VERSION})")
    have_zip = read(fz) if os.path.isfile(fz) else b""
    have_pin = read(fp) if os.path.isfile(fp) else b""
    got_pin = read(made_pin) if os.path.isfile(made_pin) else b""
    check(have_zip != b"" and have_pin != b"", f"asset (fixture): the committed fixture files exist in {FIXTURES}")
    maker = (f"{sys.version_info[0]}.{sys.version_info[1]}", zlib.ZLIB_RUNTIME_VERSION)
    if maker == FIXTURE_MAKER:
        print(f"asset (fixture): Python {maker[0]}, zlib {maker[1]}: the fixture's maker, compared byte for byte")
        check(have_zip == (read(made_zip) if os.path.isfile(made_zip) else None),
              "asset (fixture): the committed zip is the tool's zip, byte for byte")
        check(have_pin == got_pin, f"asset (fixture): the committed pin is the tool's pin\n{have_pin!r}\n{got_pin!r}")
    else:
        print(f"asset (fixture): Python {maker[0]}, zlib {maker[1]} is not the fixture's maker {FIXTURE_MAKER}: the "
              f"fixture is compared entry by entry and the pin without sha256 and zip_bytes")
        fi, fd = zip_entries(fz)
        mi, md = zip_entries(made_zip)
        key = lambda i: (i.filename, i.date_time, i.extra, i.external_attr, i.create_system, i.compress_type, i.file_size,
                         i.flag_bits)
        check(fi != [] and [key(i) for i in fi] == [key(i) for i in mi] and fd == md,
              "asset (fixture): the committed zip's entries are the tool's entries")
        strip = lambda p: [l for l in p.decode("ascii", "replace").split("\n") if not l.startswith(("sha256=", "zip_bytes="))]
        check(have_pin != b"" and strip(have_pin) == strip(got_pin),
              f"asset (fixture): the committed pin's content lines are the tool's\n{have_pin!r}\n{got_pin!r}")
    # the committed pin is the one the C++ row reads: the tool's own pin of the committed zip
    check(want_pin(fz, files, 7).encode("ascii") == have_pin, "asset (fixture): the committed pin names the committed zip")
    code, text = run(ASSET, "--check-pin", fp)
    check(code == 0, f"asset (fixture): --check-pin accepts the committed pin: exit {code}\n{text}")


def pin_lines(cid="0123456789abcdef" * 4, sha="fedcba9876543210" * 4, zip_bytes_="1234", unpacked="56789", files="12",
              lv="7", name=None):
    name = f"DOA2U-importer-{cid[:12]}.zip" if name is None else name
    return [f"name={name}", f"sha256={sha}", f"zip_bytes={zip_bytes_}", f"unpacked_bytes={unpacked}", f"files={files}",
            f"content_id={cid}", f"library_version={lv}"]


def test_check_pin(root):
    def verdict(data, label):
        p = os.path.join(root, f"pin_{label}.txt")
        write(p, data)
        return run(ASSET, "--check-pin", p) + (p,)

    good = pin_lines()
    for label, data in (("lf", "\n".join(good) + "\n"), ("crlf", "\r\n".join(good) + "\r\n"),
                        ("no last line end", "\n".join(good))):
        code, text, _p = verdict(data.encode("ascii"), label.replace(" ", "_"))
        check(code == 0 and "pin ok" in text, f"--check-pin, a good pin ({label}): accepted: exit {code}\n{text}")
    swapped = list(good)
    swapped[4], swapped[5] = swapped[5], swapped[4]
    cid = "0123456789abcdef" * 4
    rows = [("six lines", good[:6], "6 lines, expected 7 (name, sha256, zip_bytes, unpacked_bytes, files, content_id, "
                                    "library_version)"),
            ("eight lines", good + ["extra=1"], "8 lines, expected 7"),
            ("a blank line at the end", good + [""], "8 lines, expected 7"),
            ("keys out of order", swapped, f"line 5 'content_id={cid}' is not files=<value>"),
            ("a space before =", [good[0]] + ["sha256 =" + good[1][7:]] + good[2:], "line 2 'sha256 ="),
            ("sha256 upper case", pin_lines(sha="FEDCBA9876543210" * 4), "sha256 'FEDCBA98"),
            ("sha256 63 digits", pin_lines(sha="f" * 63), f"sha256 '{'f' * 63}' is not 64 lower-case hex digits"),
            ("content_id not hex", pin_lines(cid="g" * 64), f"content_id '{'g' * 64}' is not 64 lower-case hex digits"),
            ("zip_bytes 0", pin_lines(zip_bytes_="0"), "zip_bytes '0' is not a decimal number above 0"),
            ("zip_bytes leading zero", pin_lines(zip_bytes_="01234"), "zip_bytes '01234' is not a decimal number above 0"),
            ("zip_bytes trailing space", pin_lines(zip_bytes_="1234 "), "zip_bytes '1234 ' is not a decimal number"),
            ("unpacked_bytes negative", pin_lines(unpacked="-5"), "unpacked_bytes '-5' is not a decimal number"),
            ("unpacked_bytes 2^64", pin_lines(unpacked=str(1 << 64)), f"unpacked_bytes '{1 << 64}' is not a decimal"),
            ("files 2^32", pin_lines(files=str(1 << 32)), f"files '{1 << 32}' is not a decimal number"),
            ("files empty", pin_lines(files=""), "files '' is not a decimal number"),
            ("library_version 0", pin_lines(lv="0"), "library_version '0' is not a decimal number from 1 to 999999999"),
            ("library_version ten digits", pin_lines(lv="1234567890"), "library_version '1234567890' is not a decimal"),
            ("library_version 07", pin_lines(lv="07"), "library_version '07' is not a decimal"),
            ("name of other id", pin_lines(name="DOA2U-importer-0123456789ac.zip"),
             f"name 'DOA2U-importer-0123456789ac.zip' is not DOA2U-importer-{cid[:12]}.zip"),
            ("name with a tag", pin_lines(name=f"DOA2U-importer-{cid[:12]}-Windows-x64.zip"),
             f"is not DOA2U-importer-{cid[:12]}.zip")]
    for label, lines, needle in rows:
        code, text, _p = verdict(("\n".join(lines) + "\n").encode("ascii"), re.sub(r"\W+", "_", label))
        check(code == 1 and f"doa2u_asset: pin refused: " in text and needle in text,
              f"--check-pin, {label}: refused ({needle}): exit {code}\n{text}")
    code, text, _p = verdict(b"\xef\xbb\xbf" + ("\n".join(good) + "\n").encode("ascii"), "bom")
    check(code == 1 and "line 1 '\\ufeffname=" in text, f"--check-pin, a BOM: refused on line 1: exit {code}\n{text}")
    code, text, _p = verdict(("\n".join(good) + "\n").encode("ascii").replace(b"name=", b"name=\xff", 1), "latin")
    check(code == 1 and "pin refused: not UTF-8 text" in text, f"--check-pin, not UTF-8: refused: exit {code}\n{text}")
    missing = os.path.join(root, "no such pin.txt")
    code, text = run(ASSET, "--check-pin", missing)
    check(code == 1 and f"pin refused: cannot read {missing}" in text and "Traceback" not in text,
          f"--check-pin, no file: refused naming it: exit {code}\n{text}")
    code, text = run(ASSET, "--check-pin", missing, "--out", root)
    check(code == 2, f"--check-pin with another option: a usage error: exit {code}\n{text}")
    # T5-m6: a tree option given with --check-pin is refused too, --min-game-bytes included (it has a default)
    code, text = run(ASSET, "--check-pin", missing, "--min-game-bytes", "5")
    check(code == 2 and "--check-pin takes no other option" in text,
          f"--check-pin with --min-game-bytes: a usage error: exit {code}\n{text}")


def test_repo_pin_if_present(root):
    # Task 8 commits doa2u_importer_pin.txt; from then on the repository's own pin must pass the workflow's check
    p = os.path.join(REPO, PIN_FILE)
    present = os.path.isfile(p)
    code, text = run(ASSET, "--check-pin", p) if present else (None, f"no {PIN_FILE} in the repository yet")
    print(f"repository pin: {'present' if present else 'absent'}")
    check(not present or code == 0, f"the repository's {PIN_FILE} passes --check-pin: exit {code}\n{text}")


def test_workflow_importer_pin_and_draft(root):
    # importer download plan Task 5: the pin is checked right after Version (before anything is built), the release is
    # created as a draft pre-release (spec Q2), and its notes name the importer file, read from the pin
    text = workflow_text()
    names = re.findall(r"^\s+- name: (.+?)\s*$", text, re.M)
    at = names.index("Version") + 1 if "Version" in names else -1
    check(0 < at < len(names) and names[at] == "Importer pin", f"workflow: the step after Version is Importer pin: {names}")
    body = step_run_lines(text, "Importer pin")
    check(body[:1] == ["python -I doa4-recomp/tools/doa2u_asset.py --check-pin doa4-recomp/doa2u_importer_pin.txt"]
          and body[1:2] == ["if ($LASTEXITCODE -ne 0) { throw 'the DOA2U importer pin is missing or malformed' }"],
          f"workflow: Importer pin runs --check-pin and throws on a refusal: {body}")
    pub = step_run_lines(text, "Publish")
    create = [i for i, l in enumerate(pub) if l.startswith("gh release create ")]
    joined = " ".join(pub[create[0]:create[0] + 2]) if create else ""
    check(len(create) == 1 and " --prerelease --draft " in joined, f"workflow: gh release create ... --prerelease --draft: {joined}")
    dl = "Download the zip (or use Check for Updates in the game's Online tab)."
    i = pub.index(dl) if dl in pub else -1
    check(i >= 0 and pub[i + 1:i + 2] == ["The DOA2U importer ($importer) is downloaded by the game on the first DOA2U import."],
          f"workflow: the notes' line after {dl!r} names the importer: {pub[i:i + 3]}")
    check("$importer = (Get-Content doa4-recomp/doa2u_importer_pin.txt | ConvertFrom-StringData).name" in pub,
          f"workflow: Publish reads the importer's name from the pin: {pub}")


def test_stage_no_doa2u_option(root):
    # spec 4.2: release_stage stages the 0.3.8 set again; the doa2u options are gone (argparse: exit 2)
    build = make_build(root, decoys=False)
    tree, _files = doa2u_tree(root)
    for i, args in enumerate((["--doa2u", tree], ["--doa2u-check", os.path.join(root, "check.json")],
                              ["--min-game-bytes", "1"])):
        code, text, out = stage(root, build, *args, launcher=False, out_name=f"out{i}")
        check(code == 2 and args[0] in text and staged_names(out) == [],
              f"stage {args[0]}: an unknown option (exit 2), nothing staged: exit {code}\n{text}")
    code, text, out = stage(root, build, launcher=False, out_name="plain")
    sums = zip_members(out).get("SHA256SUMS.txt", b"")
    bridge = bool(getattr(load("release_stage"), "BRIDGE_LOOSE_ASSETS", False))
    want_plain = sorted([ZIP, "SHA256SUMS-windows.txt"] + (GAME_FILES + ["SHA256SUMS.txt", NOTICES] if bridge else []))
    check(code == 0 and staged_names(out) == want_plain
          and sums.count(b"\n") == len(GAME_FILES) and len(sums.split(b"\n")) == len(GAME_FILES) + 1,
          f"stage: inner SHA256SUMS.txt has exactly {len(GAME_FILES)} lines and staging matches expected set: exit {code}\n{sums!r}")


def test_asset_gate_all_options(root):
    tree, _files = doa2u_tree(root)
    _c, _t, rp = check_tree(root, tree)
    for i, (t, r) in enumerate(((tree, None), (None, rp))):
        code, text, out = asset_doa2u(root, t, r, out_name=f"out{i}")
        check(code == 1 and "give all three" in text, f"asset, one of --doa2u / --doa2u-check: refused: exit {code}\n{text}")
        check(staged_names(out) == [], "asset, one of the two options: nothing written")
    used = os.path.join(root, "used")
    write(os.path.join(used, "old.txt"), b"left from an earlier run")
    code, text, out = asset_doa2u(root, tree, rp, out_name="used")
    check(code == 1 and f"--out {used}: not a new or empty folder" in text and staged_names(out) == ["old.txt"],
          f"asset into a used folder: refused, nothing added: exit {code}\n{text}")


def test_asset_gate_stale_report(root):
    def changed_byte(t):
        p = os.path.join(t, "engine", "_internal", "zeta.bin")
        d = bytearray(read(p))
        d[40] ^= 1
        write(p, bytes(d))

    def added(t):
        write(os.path.join(t, "engine", "_internal", "new.txt"), b"added after the check")

    def removed(t):
        os.remove(os.path.join(t, "engine", "_internal", "Alpha.txt"))

    def renamed(t):
        os.rename(os.path.join(t, "engine", "_internal", "Alpha.txt"), os.path.join(t, "engine", "_internal", "Beta.txt"))

    for fn in (changed_byte, added, removed, renamed):
        sub = os.path.join(root, fn.__name__)
        tree, _files = doa2u_tree(sub)
        ccode, ctext, rp = check_tree(sub, tree)
        fn(tree)
        code, text, out = asset_doa2u(sub, tree, rp)
        check(ccode == 0 and code == 1 and "changed after its check" in text,
              f"asset, tree {fn.__name__} after the check: refused: check {ccode}, exit {code}\n{text}")
        check(staged_names(out) == [], f"asset, tree {fn.__name__}: nothing written")
    # a report whose verdict is refused, and a report that is not there
    sub = os.path.join(root, "refused")
    tree, _files = doa2u_tree(sub, extra={"engine/_internal/copy.bin": rnd("gameside", 5000)[64:400]})
    ccode, ctext, rp = check_tree(sub, tree)
    code, text, out = asset_doa2u(sub, tree, rp)
    check(ccode == 1 and code == 1 and "verdict" in text, f"asset, a refused check: refused: check {ccode}, exit {code}\n{text}")
    check(staged_names(out) == [], "asset, a refused check: nothing written")
    code, text, out = asset_doa2u(sub, tree, os.path.join(sub, "no such report.json"), out_name="out2")
    check(code == 1 and "report" in text and "Traceback" not in text, f"asset, no report file: refused: exit {code}\n{text}")


def test_asset_gate_patterns(root):
    for i, rel in enumerate(("engine/_internal/x.afs", "engine/STG.AFS", "importer/a.xex", "engine/_internal/m/intro.sfd",
                             "engine/y.dat", "importer/doa2u_importer/__pycache__/a.pyc")):
        sub = os.path.join(root, f"p{i}")
        tree, _files = doa2u_tree(sub, extra={rel: b"stand-in"})
        ccode, ctext, rp = check_tree(sub, tree)  # the report matches the tree, so only the name rule can refuse
        code, text, out = asset_doa2u(sub, tree, rp)
        needle = "__pycache__" if "__pycache__" in rel else "game data"
        check(ccode == 0 and code == 1 and "doa2u/" + rel in text and needle in text,
              f"asset with {rel}: refused ({needle}): check {ccode}, exit {code}\n{text}")
        check(staged_names(out) == [], f"asset with {rel}: nothing written")


def test_stage_folder_rule_doa2u_names(root):
    # a doa2u/ name given through --build is refused by the folder rule like any other (release_stage stages no doa2u/)
    build = make_build(root)
    write(os.path.join(build, "doa2u", "engine", "README.txt"), b"a doa2u/ name given through --build")
    for i, (extra, needle) in enumerate((("doa2u/engine/README.txt", "under a folder"), ("movie/intro.sfd", "under a folder"),
                                         ("doa2u\\engine\\README.txt", "under a folder"), ("default.xex", "game data"))):
        code, text, out = stage(root, build, "--extra", extra, launcher=False, out_name=f"out{i}")
        check(code == 1 and extra in text and needle in text, f"stage --extra {extra}: refused ({needle}): exit {code}\n{text}")
        check(staged_names(out) == [], f"stage --extra {extra}: nothing staged")


def test_asset_gate_python_missing(root):
    tree, _files = doa2u_tree(root, drop=("engine/_internal/python/python.exe",))
    ccode, _t, rp = check_tree(root, tree)
    code, text, out = asset_doa2u(root, tree, rp)
    check(ccode == 0 and code == 1 and "python.exe" in text and "missing" in text,
          f"asset without engine/_internal/python/python.exe: refused: check {ccode}, exit {code}\n{text}")
    check(staged_names(out) == [], "asset without python.exe: nothing written")


def test_asset_gate_report_inside_tree(root):
    tree, _files = doa2u_tree(root)
    _c, _t, rp = check_tree(root, tree)
    inside = os.path.join(tree, "engine", "check.json")
    shutil.copyfile(rp, inside)
    code, text, out = asset_doa2u(root, tree, inside)
    check(code == 1 and "inside" in text, f"asset, the report inside the tree: refused: exit {code}\n{text}")
    check(staged_names(out) == [], "asset, the report inside the tree: nothing written")


def zip_members(out, zip_name=ZIP):
    zp = os.path.join(out, zip_name)
    if not os.path.isfile(zp):
        return {}
    with zipfile.ZipFile(zp) as z:
        return {i.filename: z.read(i) for i in z.infolist()}


def test_stage_recomplauncher_json(root):
    # issue #27: the repository's recomplauncher.json is a top-level member of the zip, byte for byte, and is the
    # launcher's format 1 with only keys its schema knows; the program it starts is one of the staged game files
    import json
    build = make_build(root, decoys=False)
    code, text, out = stage(root, build, launcher=False)
    check(code == 0, f"stage (recomplauncher.json): exit {code}\n{text}")
    given = read(os.path.join(REPO, RL_JSON)) if os.path.isfile(os.path.join(REPO, RL_JSON)) else None
    check(given is not None and len(given) > 100, f"stage: the repository has a real {RL_JSON}")
    members = zip_members(out)
    check(RL_JSON in members, f"stage: {RL_JSON} is a top-level zip member: {sorted(members)}")
    check(given is not None and members.get(RL_JSON) == given, f"stage: zip member {RL_JSON} is the repository's file, byte for byte")
    try:
        doc = json.loads(members.get(RL_JSON, b"").decode("utf-8"))
    except ValueError as e:
        doc = None
        check(False, f"stage: zip member {RL_JSON} parses as JSON: {e}")
    if isinstance(doc, dict):
        check(doc.get("format") == 1 and type(doc.get("format")) is int, f"stage: {RL_JSON} has format 1: {doc.get('format')!r}")
        extra = sorted(set(doc) - RL_SCHEMA_KEYS)
        check(extra == [], f"stage: {RL_JSON} has only the schema's top-level keys; unknown: {extra}")
        for key, known in RL_SCHEMA_NESTED.items():
            value = doc.get(key)
            entries = [value] if key == "start" else (value or [])
            check(key != "start" or isinstance(value, dict), f"stage: {RL_JSON} start is an object: {value!r}")
            for i, entry in enumerate(entries):
                bad = sorted(set(entry) - known) if isinstance(entry, dict) else ["<not an object>"]
                check(bad == [], f"stage: {RL_JSON} {key}[{i}] has only the schema's keys; unknown: {bad}")
        # issue #27 (RL39 I1): the launcher backs up exactly the player's saves, the backups and the settings; never
        # the colour costumes (made from the player's game files, remade at the next start)
        want_saves = ["{documents}/dead_or_alive_4/B13EBABEBABEBABE", "{documents}/dead_or_alive_4/doa4_save_backups",
                      "{install}/dead_or_alive_4.toml"]
        check(doc.get("saves") == want_saves, f"stage: {RL_JSON} saves is exactly {want_saves}: {doc.get('saves')!r}")
        program = (doc.get("start") or {}).get("program") or [None]
        check(program[0] in GAME_FILES, f"stage: {RL_JSON} start.program[0] {program[0]!r} is one of {GAME_FILES}")
    # Windows release staging always stages the zip + SHA256SUMS-windows.txt (and loose bridge files while
    # BRIDGE_LOOSE_ASSETS is True for 0.4.25); every name updater::kFiles expects and inner SHA256SUMS.txt live in the zip.
    header = read(os.path.join(REPO, "src", "doa4_updater.h")).decode("utf-8")
    m = re.search(r"kFiles\[\]\s*=\s*\{([^}]*)\}", header)
    kfiles = re.findall(r'"([^"]+)"', m.group(1)) if m else []
    check(sorted(kfiles) == sorted(GAME_FILES), f"stage: updater::kFiles matches GAME_FILES: {kfiles}")
    bridge = bool(getattr(load("release_stage"), "BRIDGE_LOOSE_ASSETS", False))
    want_staged = sorted([ZIP, "SHA256SUMS-windows.txt"] + (GAME_FILES + ["SHA256SUMS.txt", NOTICES] if bridge else []))
    check(staged_names(out) == want_staged,
          f"stage: staging matches expected set (bridge={bridge}): {staged_names(out)}")
    for name in kfiles + ["SHA256SUMS.txt"]:
        check(name in members, f"stage: {name} is inside {ZIP}: {sorted(members)}")


def test_stage_never_ships_the_toml(root):
    # a player's dead_or_alive_4.toml left in the build folder is staged nowhere (loose or in the zip)
    build = make_build(root)
    write(os.path.join(build, "dead_or_alive_4.toml"), b"fullscreen = true\n")
    # RL39 M4a: one in a subfolder too, which a whole-name comparison misses ("cfg/dead_or_alive_4.toml")
    write(os.path.join(build, "cfg", "dead_or_alive_4.toml"), b"fullscreen = false\n")
    code, text, out = stage(root, build)
    check(code == 0, f"stage with a toml in the build folder: exit {code}\n{text}")
    members = zip_members(out)
    check(len(members) == len(GAME_FILES) + 4, f"stage with a toml: the zip was read ({len(members)} members)")
    staged = [os.path.join(d, f) for d, _, fs in os.walk(out) for f in fs] if os.path.isdir(out) else []
    for name in list(members) + staged:
        base = name.replace("\\", "/").rsplit("/", 1)[-1]
        check(base.lower() != "dead_or_alive_4.toml", f"stage: {name} is not the build folder's toml")


def test_stage_missing_recomplauncher_refused(root):
    build = make_build(root, decoys=False)
    missing = os.path.join(root, "no such recomplauncher.json")
    code, text, out = stage(root, build, "--recomplauncher", missing)
    check(code == 1 and missing in text and "Traceback" not in text,
          f"stage --recomplauncher <missing>: refused, the message names it: exit {code}\n{text}")
    check(staged_names(out) == [], f"stage --recomplauncher <missing>: nothing staged: {staged_names(out)}")


def test_asset_gate_game_names(root):
    # OP-SDD39 (final review B m2): the report's game files must include DOA4's default.xex and chrtwo.afs and DOA2U's
    # datadvd.afs, matched by base name (any case); a report over the DOA2U side only, or missing one of the three, or
    # holding a name only as part of a longer one, is refused naming what is missing
    rows = [(("datadvd.afs", "datahdd.afs", "DOA2.xbe"), "default.xex, chrtwo.afs"),
            (("chrtwo.afs", "datadvd.afs"), "default.xex"), (("default.xex", "datadvd.afs"), "chrtwo.afs"),
            (("default.xex", "chrtwo.afs"), "datadvd.afs"),
            (("old_default.xex", "chrtwo.afs", "datadvd.afs"), "default.xex"),
            (("DEFAULT.XEX", "ChrTwo.AFS", "DATADVD.AFS", "datahdd.afs"), None)]
    for i, (names, missing) in enumerate(rows):
        sub = os.path.join(root, f"n{i}")
        tree, _files = doa2u_tree(sub)
        ccode, ctext, rp = check_tree(sub, tree, games=game_side(sub, names, folder="g"))
        code, text, out = asset_doa2u(sub, tree, rp)
        if missing is None:
            check(ccode == 0 and code == 0, f"asset, game names {names}: accepted: check {ccode}, exit {code}\n{text}")
        else:
            check(ccode == 0 and code == 1 and f"game files lack {missing} (" in text,
                  f"asset, game names {names}: refused naming {missing}: check {ccode}, exit {code}\n{text}")
            check(staged_names(out) == [], f"asset, game names {names}: nothing written")


def test_asset_gate_template_names(root):
    # OP-SDD39 (final review B m1): one of the nine game-derived template names anywhere in the tree refuses by name
    # (an installed doa2u/ holds them after one import); a longer name that only starts with one is staged
    for i, rel in enumerate(("engine/_internal/data/native-8216f2a4.bin", "engine/_internal/data/model-template.tpr",
                             "importer/doa2u_importer/data/NATIVE-82C4D000.BIN", "engine/x/native-822aab6c.bin")):
        sub = os.path.join(root, f"t{i}")
        tree, _files = doa2u_tree(sub, extra={rel: b"template stand-in"})
        ccode, ctext, rp = check_tree(sub, tree)  # the report matches the tree, so only the name rule can refuse
        code, text, out = asset_doa2u(sub, tree, rp)
        check(ccode == 0 and code == 1 and "doa2u/" + rel in text and "derived template" in text,
              f"asset with {rel}: refused (a derived template name): check {ccode}, exit {code}\n{text}")
        check(staged_names(out) == [], f"asset with {rel}: nothing written")
    sub = os.path.join(root, "near")
    tree, _files = doa2u_tree(sub, extra={"engine/_internal/data/model-template.tpr.txt": b"notes"})
    ccode, ctext, rp = check_tree(sub, tree)
    code, text, out = asset_doa2u(sub, tree, rp)
    check(ccode == 0 and code == 0, f"asset with model-template.tpr.txt: accepted: check {ccode}, exit {code}\n{text}")


def refusal(fn, *args):
    """The message of the NoSection that fn(*args) raises, or None when it returns."""
    try:
        fn(*args)
    except Exception as e:  # any other class is reported by the caller's check on the class name
        return f"{type(e).__name__}: {e}"
    return None


def section_or_refusal(cs, text, version):
    """cs.section(text, version), or the refusal's text: a wrong refusal fails its own check, not the whole test."""
    try:
        return cs.section(text, version)
    except Exception as e:
        return f"{type(e).__name__}: {e}"


def test_changelog_section(root):
    cs = load("changelog_section")
    sec = lambda text, version: section_or_refusal(cs, text, version)  # noqa: E731
    # the body under '## <version> (...)' up to the next '## ' heading: the middle, the first (newest) and the last
    check(sec(CHANGELOG, "0.3.0") == BODY_030, f"section 0.3.0: exactly its body: {sec(CHANGELOG, '0.3.0')!r}")
    check(sec(CHANGELOG, "0.3.1") == "### New\n- Thirty-one feature.\n", f"section 0.3.1 (the first): its body, not 0.3.0's: {sec(CHANGELOG, '0.3.1')!r}")
    check(sec(CHANGELOG, "0.2.9") == "### Fixed\n- Twenty-nine fix.\n", f"section 0.2.9 (the last): its body to the end: {sec(CHANGELOG, '0.2.9')!r}")
    check(sec(CHANGELOG.rstrip("\n"), "0.2.9") == "### Fixed\n- Twenty-nine fix.\n",
          "section 0.2.9, no newline at the end of the file: the same body")
    # a CRLF checkout (git's autocrlf on a Windows runner) gives the same LF body
    check(sec(CHANGELOG.replace("\n", "\r\n"), "0.3.0") == BODY_030, "section 0.3.0 of a CRLF file: the same LF body")
    # refused: no section, a heading that only starts with the version, an empty section, the version twice
    for text, version, token in ((CHANGELOG, "0.4.0", "no section"),
                                 ("## 0.3.10 (2026-12-01)\n\n- Ten.\n", "0.3.1", "no section"),
                                 ("## 0.3.0 (2026-11-08)\n\n\n## 0.2.9 (2026-11-01)\n- Fix.\n", "0.3.0", "empty"),
                                 (CHANGELOG + "\n## 0.3.0 (2026-10-01)\n- Again.\n", "0.3.0", "twice")):
        msg = refusal(cs.section, text, version)
        check(msg is not None and msg.startswith("NoSection") and token in msg and version in msg,
              f"section {version} of {text[:40]!r}...: NoSection naming it ({token!r}): {msg!r}")
    # the command line, as the workflow calls it: --out gets the body as LF bytes, no BOM; without --out, stdout
    cp = os.path.join(root, "CHANGELOG.md")
    write(cp, CHANGELOG.replace("\n", "\r\n").encode("ascii"))
    o = os.path.join(root, "changes.md")
    code, text = run(SECTION, "0.3.0", "--changelog", cp, "--out", o)
    check(code == 0 and os.path.isfile(o) and read(o) == BODY_030.encode("ascii"),
          f"changelog_section 0.3.0 --out: exit {code}, the body's bytes: {read(o) if os.path.isfile(o) else None!r}\n{text}")
    code, text = run(SECTION, "0.3.0", "--changelog", cp)
    check(code == 0 and text == BODY_030, f"changelog_section 0.3.0 to stdout: exit {code}: {text!r}")
    for i, (args, token) in enumerate(((["0.4.0", "--changelog", cp], "no section"),
                                       (["0.4", "--changelog", cp], "x.y.z"),
                                       (["0.4.0", "--changelog", os.path.join(root, "absent.md")], "not found"))):
        o = os.path.join(root, f"refused_{i}.md")
        code, text = run(SECTION, *args, "--out", o)
        check(code == 1 and token in text and args[0] in text and "Traceback" not in text,
              f"changelog_section {args[0]} ({token}): exit 1 with the message: exit {code}\n{text}")
        check(not os.path.exists(o), f"changelog_section {args[0]} ({token}): no --out file written")


def test_repo_changelog(root):
    # the repository's CHANGELOG.md: ASCII, newest first, and the 0.3.1 section has the three headings. A checkout with
    # git's autocrlf (a Windows runner) has CRLF, so the line ends are read as the checkout has them: all CRLF or all LF.
    cs = load("changelog_section")
    raw = read(os.path.join(REPO, "CHANGELOG.md"))
    if raw.count(b"\r\n") == raw.count(b"\n"):
        raw = raw.replace(b"\r\n", b"\n")
    check(raw.isascii() and b"\r" not in raw and raw.startswith(b"# Changelog\n\n## "),
          f"CHANGELOG.md: ASCII, one kind of line end, '# Changelog' then a '## ' section: {raw[:40]!r}")
    versions = [tuple(int(n) for n in m) for m in re.findall(rb"^## (\d+)\.(\d+)\.(\d+) \(", raw, re.M)]
    check(len(versions) >= 1 and versions == sorted(versions, reverse=True), f"CHANGELOG.md: sections newest first: {versions}")
    body = section_or_refusal(cs, raw.decode("ascii", "replace"), "0.3.1")
    check(body.startswith("### New\n- ") and "\n### Fixed\n- " in body and "\n### Notes\n- " in body,
          f"CHANGELOG.md 0.3.1: New, Fixed, Notes: {body!r}")
    # the version the release workflow will publish (DOA4_NETPLAY_VERSION, read as its Version step reads it) has a
    # section, so a raised version without notes fails here, not at the end of the release job
    cmake = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8", "replace")
    m = re.search(r'set\(DOA4_NETPLAY_VERSION "([0-9]+\.[0-9]+\.[0-9]+)"', cmake)
    version = m.group(1) if m else "?"
    got = section_or_refusal(cs, raw.decode("ascii", "replace"), version)
    check(m is not None and not got.startswith("NoSection"), f"CHANGELOG.md has a section for DOA4_NETPLAY_VERSION {version}: {got!r}")


# ---- run_host_tests.py --------------------------------------------------------------------------------------------

def write_bat(folder, name, lines):
    write(os.path.join(folder, f"run_{name}_test.bat"), ("\r\n".join(["@echo off"] + lines) + "\r\n").encode("ascii"))


def host_run(*args):
    return run(RUN_HOST, *args)


def line_for(text, name):
    for line in text.splitlines():
        if line.startswith(name + ": "):
            return line
    return None


def test_runner_verdicts(root):
    d = os.path.join(root, "host tests")  # a space in the path, as a user's checkout may have
    write_bat(d, "a", ["echo PASSED: 3 checks, 0 failures", "exit /b 0"])
    write_bat(d, "b", ["echo FAILED: 3 checks, 1 failures", "exit /b 1"])
    write_bat(d, "c", ["exit /b 0"])
    code, text = host_run("--dir", d)
    check(code == 1, f"run_host_tests a/b/c: exit {code}\n{text}")
    check(line_for(text, "a") == "a: passed 3", f"run_host_tests: 'a: passed 3': {line_for(text, 'a')!r}\n{text}")
    check((line_for(text, "b") or "").startswith("b: FAILED"), f"run_host_tests: 'b: FAILED': {line_for(text, 'b')!r}\n{text}")
    check((line_for(text, "c") or "").startswith("c: did not run (no summary line"), f"run_host_tests: c did not run: {line_for(text, 'c')!r}\n{text}")
    check("FAILED: 3 checks, 1 failures" in text.split(line_for(text, "b") or "\0", 1)[-1],
          f"run_host_tests: the failed runner's output follows its line\n{text}")
    # --only: just the named runner
    code, text = host_run("--dir", d, "--only", "a")
    check(code == 0 and line_for(text, "a") == "a: passed 3" and line_for(text, "b") is None and line_for(text, "c") is None,
          f"run_host_tests --only a: exit {code}\n{text}")
    # --only with a name no runner has: refused, never a vacuous pass
    code, text = host_run("--dir", d, "--only", "zz")
    check(code != 0 and "zz" in text, f"run_host_tests --only zz: refused: exit {code}\n{text}")
    # an empty folder: no runner found is not a pass
    e = os.path.join(root, "empty")
    os.makedirs(e)
    code, text = host_run("--dir", e)
    check(code != 0 and "no runner" in text, f"run_host_tests on an empty folder: refused: exit {code}\n{text}")


def test_runner_exit_code_and_vacuous_pass(root):
    d = os.path.join(root, "host")
    write_bat(d, "x7", ["echo PASSED: 3 checks, 0 failures", "exit /b 7"])  # the exit code reaches the judge
    write_bat(d, "f0", ["echo FAILED: 3 checks, 1 failures", "exit /b 0"])  # a FAILED summary is never a pass
    write_bat(d, "z", ["echo PASSED: 0 checks, 0 failures", "exit /b 0"])   # no check ran: not a pass
    write_bat(d, "ok", ["echo FAILED: 1 checks, 1 failures", "echo PASSED: 12 checks, 0 failures", "exit /b 0"])  # the last summary counts, not the first
    code, text = host_run("--dir", d)
    check(code == 1, f"run_host_tests exit codes: exit {code}\n{text}")
    lx = line_for(text, "x7") or ""
    check(lx.startswith("x7: FAILED") and "exit 7" in lx, f"run_host_tests: PASSED line but exit 7 -> FAILED with the code: {lx!r}\n{text}")
    check((line_for(text, "f0") or "").startswith("f0: FAILED"), f"run_host_tests: FAILED line with exit 0 -> FAILED\n{text}")
    check((line_for(text, "z") or "").startswith("z: FAILED"), f"run_host_tests: 0 checks -> FAILED\n{text}")
    check(line_for(text, "ok") == "ok: passed 12", f"run_host_tests: the last summary line counts: {line_for(text, 'ok')!r}\n{text}")


def test_runner_shows_what_it_skipped(root):
    # a group that did not run (its game folder is not set) says SKIPPED: a passing runner's such lines are shown after its
    # own line, so it does not read as "everything ran"; its other lines stay hidden
    d = os.path.join(root, "host")
    write_bat(d, "half", ["echo real files: SKIPPED (DOA4_SUITS_GAME_DIR unset)", "echo skipped sections: 0", "echo a line of its own",
                          "echo real make missing: SKIPPED (DOA4_SUITS_GAME_DIR unset)", "echo PASSED: 3 checks, 0 failures", "exit /b 0"])
    write_bat(d, "whole", ["echo a line of its own", "echo PASSED: 4 checks, 0 failures", "exit /b 0"])
    code, text = host_run("--dir", d)
    check(code == 0, f"run_host_tests, a runner that skipped a group still passes: exit {code}\n{text}")
    check(text.splitlines() == ["half: passed 3", "    | real files: SKIPPED (DOA4_SUITS_GAME_DIR unset)",
                                "    | real make missing: SKIPPED (DOA4_SUITS_GAME_DIR unset)", "whole: passed 4",
                                "run_host_tests: 2 runners: 2 passed, 0 failed, 0 did not run"],
          f"run_host_tests: a passing runner's SKIPPED lines follow its line, and nothing else of its output\n{text}")


def test_runner_older_shapes(root):
    # runners whose tests print an older summary line (the table in run_host_tests.py), under their real names
    d = os.path.join(root, "host")
    write_bat(d, "toml_upsert", ["echo toml_upsert: all checks passed", "exit /b 0"])
    write_bat(d, "backup", ["echo 2 check(s) failed", "exit /b 1"])
    write_bat(d, "speakers", ["echo all speakers checks passed", "exit /b 0"])
    write_bat(d, "dpps", ["echo canonical NaN results all 0xFFC00000 and the redirect agrees with the SDK function: yes", "exit /b 0"])
    code, text = host_run("--dir", d)
    check(code == 1, f"run_host_tests older shapes: exit {code} (backup failed)\n{text}")
    check(line_for(text, "toml_upsert") == "toml_upsert: passed", f"older shape: toml_upsert passed\n{text}")
    check((line_for(text, "backup") or "").startswith("backup: FAILED"), f"older shape: backup FAILED\n{text}")
    check(line_for(text, "speakers") == "speakers: passed", f"older shape: speakers passed\n{text}")
    check(line_for(text, "dpps") == "dpps: passed", f"older shape: dpps passed\n{text}")
    write_bat(d, "dpps", ["echo canonical NaN results all 0xFFC00000 and the redirect agrees with the SDK function: NO", "exit /b 1"])
    write_bat(d, "speakers", ["echo 1 FAILED", "exit /b 1"])
    write_bat(d, "toml_upsert", ["echo PASSED: 4 checks, 0 failures", "exit /b 0"])  # not toml_upsert's own line
    code, text = host_run("--dir", d, "--only", "dpps", "speakers", "toml_upsert")
    check(code == 1, f"run_host_tests older shapes, failing: exit {code}\n{text}")
    check((line_for(text, "dpps") or "").startswith("dpps: FAILED"), f"older shape: dpps NO -> FAILED\n{text}")
    check((line_for(text, "speakers") or "").startswith("speakers: FAILED"), f"older shape: speakers FAILED\n{text}")
    check((line_for(text, "toml_upsert") or "").startswith("toml_upsert: did not run"),
          f"older shape: a line that is not the runner's own is no summary\n{text}")


def test_runner_timeout(root):
    # R4-5: a runner that hangs is "did not run (timed out ...)", fails the run, and does not stop the others
    d = os.path.join(root, "host")
    write_bat(d, "hang", ["echo PASSED: 3 checks, 0 failures", "ping -n 60 127.0.0.1 >nul", "exit /b 0"])  # a summary line, then a sleep
    write_bat(d, "zok", ["echo PASSED: 3 checks, 0 failures", "exit /b 0"])
    t0 = time.time()
    code, text = host_run("--dir", d, "--timeout", "3")
    took = time.time() - t0
    check(code == 1, f"run_host_tests timeout: exit {code}\n{text}")
    check((line_for(text, "hang") or "").startswith("hang: did not run (timed out"), f"run_host_tests timeout: 'hang: did not run (timed out': {line_for(text, 'hang')!r}\n{text}")
    check(line_for(text, "zok") == "zok: passed 3", f"run_host_tests timeout: the next runner still runs: {line_for(text, 'zok')!r}\n{text}")
    check("1 passed, 0 failed, 1 did not run" in text, f"run_host_tests timeout: the count line\n{text}")
    check(took < 40, f"run_host_tests timeout: the hung runner was stopped after the limit, not after its sleep ({took:.0f} s)")
    # the default is 600 s, and a runner within its limit is judged as before
    check(load("run_host_tests").DEFAULT_TIMEOUT == 600, "run_host_tests: the default per-runner timeout is 600 s")
    code, text = host_run("--dir", d, "--only", "zok", "--timeout", "30")
    check(code == 0 and line_for(text, "zok") == "zok: passed 3", f"run_host_tests, within the limit: exit {code}\n{text}")


def test_runner_parallel_jobs(root):
    # --jobs N runs runners concurrently with isolated TEMP/TMP per runner and rejects --jobs < 1
    d = os.path.join(root, "host_par")
    for n in ("p1", "p2", "p3", "p4"):
        write_bat(d, n, [
            'echo %TEMP%> "%TEMP%\\probe.txt"',
            'if not exist "%TEMP%\\probe.txt" exit /b 9',
            "echo PASSED: 2 checks, 0 failures",
            "exit /b 0",
        ])
    code, text = host_run("--dir", d, "--jobs", "2")
    check(code == 0 and "4 passed, 0 failed, 0 did not run" in text, f"run_host_tests --jobs 2: exit {code}\n{text}")
    for n in ("p1", "p2", "p3", "p4"):
        check(line_for(text, n) == f"{n}: passed 2", f"run_host_tests --jobs 2: {n} passed: {line_for(text, n)!r}\n{text}")
    code, text = host_run("--dir", d, "--jobs", "0")
    check(code != 0 and "--jobs" in text, f"run_host_tests --jobs 0: refused: exit {code}\n{text}")


def shape_found(source, alternatives):
    """The first alternative (a list of literals) of which every literal is in `source`, or None."""
    for alt in alternatives:
        if all(w in source for w in alt):
            return alt
    return None


def test_shape_found(root):
    # the "default" shape is printed in one of two source forms; each form needs BOTH of its literals
    two = [['"%s: %d checks, %d failures', '"FAILED" : "PASSED"'], ['"FAILED: %d checks, %d failures', '"PASSED: %d checks, 0 failures']]
    ternary = 'printf("%s: %d checks, %d failures\n", f ? "FAILED" : "PASSED", a, b);'
    split = 'printf("FAILED: %d checks, %d failures\n", a, b); printf("PASSED: %d checks, 0 failures\n", a);'
    check(shape_found(ternary, two) == two[0] and shape_found(split, two) == two[1], "shape_found: both real source forms are accepted")
    check(shape_found('printf("PASSED: %d checks, 0 failures\n", a);', two) is None, "shape_found: a source with only the PASSED line is refused")
    check(shape_found('printf("FAILED: %d checks, %d failures\n", a, b);', two) is None, "shape_found: a source with only the FAILED line is refused")
    check(shape_found('printf("%s: %d checks, %d failures\n", a, b, c);', two) is None, "shape_found: a source that never says FAILED / PASSED is refused")
    check(shape_found("", two) is None, "shape_found: an empty source is refused")


def test_table_matches_sources(root):
    # every real runner: the summary shape run_host_tests.py expects is the one its test source prints
    rht = load("run_host_tests")
    literals = {
        "default": [['"%s: %d checks, %d failures', '"FAILED" : "PASSED"'],
                    ['"FAILED: %d checks, %d failures', '"PASSED: %d checks, 0 failures']],
        "speakers": [['"all speakers checks passed', '"%d FAILED']],
        "dpps": [['the redirect agrees with the SDK function: %s', '"yes" : "NO"']],
    }
    bats = sorted(f for f in os.listdir(HOST) if re.fullmatch(r"run_\w+_test\.bat", f))
    check(len(bats) >= 30, f"table: the real runners are found: {len(bats)}")
    for bat in bats:
        name = bat[len("run_"):-len("_test.bat")]
        text = read(os.path.join(HOST, bat)).decode("utf-8", "replace")
        exe = re.findall(r'/Fe"%OUT%\\(\w+)\.exe"', text)
        src = os.path.join(HOST, exe[0] + ".cpp") if exe else ""
        source = read(src).decode("utf-8", "replace") if src and os.path.isfile(src) else ""
        kind = rht.shape_kind(name)
        want = literals.get(kind) or [[f'"{name}: all checks passed', '"%d check(s) failed']]
        check(bool(source) and shape_found(source, want) is not None,
              f"table: {bat} ({kind}) prints one of {want} in {os.path.basename(src) or '?'}")


def test_runners_use_the_pinned_llvm(root):
    # every real runner compiles with the LLVM the release workflow pins (DOA4_LLVM_BIN, set to C:\LLVM\bin there): a
    # runner that puts a literal LLVM folder first on PATH compiles with the image's own LLVM in CI, which a newer Visual
    # Studio STL refuses (0.3.7's first release run: run_afs_overlay_test.bat, clang 20 against STL 14.52)
    bats = sorted(f for f in os.listdir(HOST) if re.fullmatch(r"run_\w+_test\.bat", f))
    check(len(bats) >= 30, f"llvm: the real runners are found: {len(bats)}")
    for bat in bats:
        text = read(os.path.join(HOST, bat)).decode("utf-8", "replace")
        lines = [l.strip() for l in text.splitlines()]
        default = any(l.lower().startswith('if not defined doa4_llvm_bin set "doa4_llvm_bin=') for l in lines)
        uses = any(l.startswith('set "PATH=%DOA4_LLVM_BIN%;') for l in lines)
        literal = [l for l in lines if re.match(r'set "PATH=[A-Za-z]:', l)]
        check(default and uses and not literal,
              f"llvm: {bat} defaults DOA4_LLVM_BIN, puts it first on PATH and no literal folder before it"
              + ("" if default and uses and not literal else f" (default {default}, uses {uses}, literal {literal})"))


# ---- PGO: pgo_source_id.py, pgo_recipe.py, the workflow and np_build.bat wiring ------------------------------------

PGO_ID = os.path.join(TOOLS, "pgo_source_id.py")
PGO_RECIPE = os.path.join(TOOLS, "pgo_recipe.py")
WORKFLOW = os.path.join(REPO, ".github", "workflows", "netplay-release.yml")
NP_BUILD = os.path.join(TOOLS, "np_build.bat")
SDK_A = "4fe33826f8387d0e98e64bbcb5923355c45d9898"
SDK_B = "29495ab15083d8aa77bd7b560bdd39689ebea077"
# G3's list, written out here (not read from the tool), so a tool that drops or adds a path fails source_id_moves
ID_FILES = {"src/x.cpp": b"int x = 1;\n", "src/net/y.cpp": b"int y = 2;\n", "generated/g.cpp": b"int g = 3;\n",
            "third_party/t/t.h": b"#define T 4\n", "CMakeLists.txt": b"project(doa4)\n",
            "CMakePresets.json": b"{\"version\": 6}\n", "hints.toml": b"[hints]\na = 1\n",
            "dead_or_alive_4_manifest.toml": b"[manifest]\nb = 2\n"}
OTHER_FILES = {"tools/y.py": b"print(1)\n", "README.md": b"# readme\n",
               "netplay_sdk.txt": f"repo=https://example.invalid/sdk\ncommit={SDK_A}\n".encode("ascii")}
PROFILE_BYTES = b"\xff\x00synthetic profile, not a real one\x00\r\n\x01"  # never a real profile


def git(repo, *args):
    p = subprocess.run(["git", "-C", repo, "-c", "user.name=t", "-c", "user.email=t@t", *args], capture_output=True,
                       text=True, encoding="utf-8", errors="replace", timeout=120)
    return p.returncode, p.stdout + p.stderr


def make_repo(root, name="game", files=None):
    repo = os.path.join(root, name)
    files = files or {**ID_FILES, **OTHER_FILES}
    for rel, data in files.items():
        write(os.path.join(repo, *rel.split("/")), data)
    git(repo, "init", "-q")
    if any(rel.startswith("generated/") for rel in files):
        write(os.path.join(repo, ".gitignore"), b"/generated/\n")
        git(os.path.join(repo, "generated"), "init", "-q")
        commit_generated(repo, "init")
    commit(repo, "init")
    return repo


def pin_generated(repo, commit_id):
    write(os.path.join(repo, "generated_pin.txt"), f"repo=https://example.invalid/gen\ncommit={commit_id}\n".encode("ascii"))


def commit_generated(repo, msg="change"):
    """Commits generated/ in its own repository and pins that commit (the pin itself is left for the caller to commit)."""
    gen = os.path.join(repo, "generated")
    commit(gen, msg)
    pin_generated(repo, head(gen))


def commit(repo, msg="change"):
    git(repo, "add", "-A")
    code, text = git(repo, "commit", "-q", "-m", msg)
    check(code == 0, f"fixture: git commit '{msg}' in {repo}: exit {code}\n{text}")


def head(repo):
    code, text = git(repo, "rev-parse", "HEAD")
    return text.strip() if code == 0 else "?"


def pgo(*args):
    return run(PGO_ID, *args)


def compute(repo, sdk=SDK_A):
    return pgo("compute", "--repo", repo, *(["--sdk", sdk] if sdk else []))


def line_of(text, prefix):
    for line in text.splitlines():
        if line.startswith(prefix):
            return line
    return None


def put_pgo(repo, source=None, profile=True):
    """pgo/doa4.profdata (synthetic bytes) and pgo/source.txt (the given text), each only when asked."""
    if profile:
        write(os.path.join(repo, "pgo", "doa4.profdata"), PROFILE_BYTES)
    if source is not None:
        write(os.path.join(repo, "pgo", "source.txt"), source.encode("ascii"))


def use_line(repo):
    return "pgo: use " + os.path.abspath(os.path.join(repo, "pgo", "doa4.profdata")).replace("\\", "/")


def oracle_game(repo):
    """G3 recomputed here: sha256 of the sorted 'git ls-tree -r HEAD' lines of the seven paths, one LF after each.
    One repository holding all seven gives the lines: the id must be what it was when generated/ was tracked."""
    paths = ["src", "generated", "third_party", "CMakeLists.txt", "CMakePresets.json", "hints.toml",
             "dead_or_alive_4_manifest.toml"]
    one = tempfile.mkdtemp(prefix="one_repo_", dir=os.path.dirname(repo))
    for rel in paths:
        src, dst = os.path.join(repo, rel), os.path.join(one, rel)
        if os.path.isdir(src):
            shutil.copytree(src, dst, ignore=shutil.ignore_patterns(".git"))
        else:
            shutil.copy(src, dst)
    git(one, "init", "-q")
    commit(one, "one")
    p = subprocess.run(["git", "ls-tree", "-r", "HEAD", "--", *paths], cwd=one, capture_output=True)
    lines = sorted(p.stdout.decode("utf-8").splitlines())
    return hashlib.sha256("".join(l + "\n" for l in lines).encode("utf-8")).hexdigest(), len(lines)


def test_pgo_source_id_stable(root):
    repo = make_repo(root)
    c1, t1 = compute(repo)
    c2, t2 = compute(repo)
    check(c1 == 0 and c2 == 0 and t1 == t2, f"source id: same tree twice, same output: exit {c1}/{c2}\n{t1}\n{t2}")
    want, n = oracle_game(repo)
    check(n == len(ID_FILES), f"source id oracle: the fixture has {len(ID_FILES)} tracked files under the seven paths: {n}")
    check(t1 == f"game={want}\nsdk={SDK_A}\nllvm=23.1.4\nnames=portable\n", f"source id: exactly the four lines (G3 + names):\n{t1!r}\nwant game={want}")
    # without --sdk, the sdk line is the pin's commit
    c3, t3 = compute(repo, sdk=None)
    check(c3 == 0 and line_of(t3, "sdk=") == f"sdk={SDK_A}", f"source id without --sdk: the pin's commit: exit {c3}\n{t3}")
    # a change under pgo/, in tools/, the README and the SDK pin, committed: the game line is the same
    put_pgo(repo, source=t1)
    write(os.path.join(repo, "tools", "y.py"), b"print(2)\n")
    write(os.path.join(repo, "README.md"), b"# readme, changed\n")
    write(os.path.join(repo, "netplay_sdk.txt"), f"repo=https://example.invalid/sdk\ncommit={SDK_B}\n".encode("ascii"))
    commit(repo, "outside the id")
    c4, t4 = compute(repo)
    check(c4 == 0 and line_of(t4, "game=") == line_of(t1, "game=") and line_of(t1, "game=") is not None,
          f"source id: pgo/, tools/, README and netplay_sdk.txt do not move the game line: exit {c4}\n{t1}\n{t4}")
    # a short or non-hex --sdk is refused (the check compares full commit ids as text)
    for bad in ("4fe33826", "z" * 40):
        c5, t5 = compute(repo, sdk=bad)
        check(c5 == 1 and "pgo: refused:" in t5 and "Traceback" not in t5, f"compute --sdk {bad}: refused: exit {c5}\n{t5}")


def test_pgo_source_id_moves(root):
    repo = make_repo(root)
    code, text = compute(repo)
    before = line_of(text, "game=")
    check(code == 0 and before is not None, f"source id moves: first compute: exit {code}\n{text}")
    # one byte in a file under each of the seven paths, committed: each moves the game line (a new value each time)
    seen = {before}
    for rel, data in ID_FILES.items():
        if rel == "src/net/y.cpp":
            continue
        write(os.path.join(repo, *rel.split("/")), data.replace(b"\n", b" \n", 1))
        if rel.startswith("generated/"):
            commit_generated(repo, "byte in " + rel)
        commit(repo, "byte in " + rel)
        code, text = compute(repo)
        now = line_of(text, "game=")
        check(code == 0 and now is not None and now not in seen, f"source id: a byte changed in {rel} moves the game line: exit {code}\n{text}")
        want, _ = oracle_game(repo)
        check(now == f"game={want}", f"source id after {rel}: equals the oracle: {now} vs {want}")
        seen.add(now)
    # a new file under src/ moves it too
    write(os.path.join(repo, "src", "new.cpp"), b"int n;\n")
    commit(repo, "new file")
    code, text = compute(repo)
    check(code == 0 and line_of(text, "game=") not in seen, f"source id: a new file under src/ moves the game line\n{text}")


def test_pgo_generated_checkout_must_match_the_pin(root):
    repo = make_repo(root)
    gen, pin = os.path.join(repo, "generated"), os.path.join(repo, "generated_pin.txt")
    first = head(gen)
    code, text = compute(repo)
    check(code == 0, f"generated: the fixture computes: exit {code}\n{text}")

    def refused(what, *words):
        code, text = compute(repo)
        check(code == 1 and "pgo: refused:" in text and "Traceback" not in text and all(w in text for w in words),
              f"generated: {what}: refused, naming {words}: exit {code}\n{text}")

    # an edited, a new and a deleted file
    write(os.path.join(gen, "g.cpp"), b"int g = 4;\n")
    refused("an edited file", "differs in generated/g.cpp")
    git(gen, "checkout", "-q", "--", ".")
    write(os.path.join(gen, "h.cpp"), b"int h;\n")
    refused("a new file", "differs in generated/h.cpp")
    os.remove(os.path.join(gen, "h.cpp"))
    os.remove(os.path.join(gen, "g.cpp"))
    refused("a deleted file", "differs in generated/g.cpp")
    git(gen, "checkout", "-q", "--", ".")
    check(compute(repo)[0] == 0, "generated: the fixture is whole again")
    # the checkout moved on, the pin did not
    write(os.path.join(gen, "g.cpp"), b"int g = 5;\n")
    commit(gen, "newer")
    refused("a checkout at another commit", head(gen), first, "fetch_generated.py")
    git(gen, "checkout", "-q", first)
    # the pin moved, the checkout did not; a missing pin
    pin_generated(repo, SDK_B)
    refused("a pin naming another commit", first, SDK_B)
    os.remove(pin)
    refused("no pin", "generated_pin.txt could not be read")
    pin_generated(repo, first)
    check(compute(repo)[0] == 0, "generated: whole again with the pin back")
    # a plain folder: git would answer for the game's repository there
    os.rename(os.path.join(gen, ".git"), os.path.join(root, "gen_git"))
    refused("a plain folder", "not a checkout", "fetch_generated.py")
    os.rename(os.path.join(root, "gen_git"), os.path.join(gen, ".git"))
    # tracked again (an old branch merged back in)
    os.rename(os.path.join(gen, ".git"), os.path.join(root, "gen_git"))
    git(repo, "add", "-f", "generated/g.cpp")
    git(repo, "commit", "-q", "-m", "back in")
    os.rename(os.path.join(root, "gen_git"), os.path.join(gen, ".git"))
    refused("generated/ tracked by the game's repository", "is tracked", "git rm")


FETCH_GENERATED = os.path.join(TOOLS, "fetch_generated.py")


def test_fetch_generated(root):
    repo = make_repo(root)
    gen = os.path.join(repo, "generated")
    first = head(gen)
    private = os.path.join(root, "private")
    shutil.copytree(gen, private)
    git(private, "config", "uploadpack.allowAnySHA1InWant", "true")
    write(os.path.join(private, "g.cpp"), b"int g = 9;\n")
    commit(private, "second")
    second = head(private)

    def fetch(*args):
        return run(FETCH_GENERATED, "--repo", repo, *(args or ("--from", private)))

    def wipe():
        def writable(fn, path, _):
            os.chmod(path, 0o700)
            fn(path)
        shutil.rmtree(gen, onexc=writable)

    def files():
        return {n: read(os.path.join(gen, n)).replace(b"\r\n", b"\n") for n in os.listdir(gen) if n != ".git"}

    # no folder at all: made at the pinned commit, not at the private repository's newest one
    wipe()
    code, text = fetch()
    check(code == 0 and head(gen) == first and files() == {"g.cpp": b"int g = 3;\n"}, f"fetch: a missing folder: exit {code}\n{text}\n{files()}")
    check(compute(repo)[0] == 0, "fetch: the profile check takes what fetch made")
    # again: nothing to do
    code, text = fetch()
    check(code == 0 and head(gen) == first, f"fetch twice: exit {code}\n{text}")
    # the pin moves on: a clean checkout follows
    pin_generated(repo, second)
    code, text = fetch()
    check(code == 0 and head(gen) == second and files() == {"g.cpp": b"int g = 9;\n"}, f"fetch: a new pin: exit {code}\n{text}\n{files()}")
    # changes are kept, whether the pin moved or not
    for pin in (second, first):
        pin_generated(repo, pin)
        write(os.path.join(gen, "g.cpp"), b"int mine;\n")
        code, text = fetch()
        check(code == 1 and "refused" in text and files() == {"g.cpp": b"int mine;\n"} and head(gen) == second,
              f"fetch: an edited checkout is left alone: exit {code}\n{text}\n{files()}")
    # a file git would carry along to the new pin: the checkout stays where it is
    pin_generated(repo, second)
    git(gen, "checkout", "-q", "--", ".")
    write(os.path.join(gen, "mine.cpp"), b"int mine;\n")
    pin_generated(repo, first)
    code, text = fetch()
    check(code == 1 and head(gen) == second and "mine.cpp" in files(), f"fetch: a checkout with a new file does not move: exit {code}\n{text}")
    # a plain folder with the right files becomes a checkout; with other files they stay and it is refused
    for data, want in ((b"int g = 3;\n", 0), (b"int other;\n", 1)):
        wipe()
        write(os.path.join(gen, "g.cpp"), data)
        code, text = fetch()
        check(code == want and files() == {"g.cpp": data}, f"fetch: a plain folder holding {data!r}: exit {code}, want {want}\n{text}\n{files()}")
    # the game's own repository is never moved or changed by any of it
    code, text = git(repo, "log", "--oneline")
    check(len(text.splitlines()) == 1, f"fetch: the game's repository keeps its one commit: {text}")
    # a malformed pin
    for bad in (b"repo=x\ncommit=4fe33826\n", b"commit=" + first.encode("ascii") + b"\n"):
        write(os.path.join(repo, "generated_pin.txt"), bad)
        code, text = fetch()
        check(code == 1 and "generated_pin.txt needs" in text and "Traceback" not in text, f"fetch: pin {bad!r}: refused: exit {code}\n{text}")


def test_generated_is_not_in_this_repository(root):
    code, text = git(REPO, "ls-files", "--", "generated")
    check(code == 0 and text.strip() == "", f"generated/ is not tracked here: exit {code}, {len(text.splitlines())} files")
    code, text = git(REPO, "check-ignore", "--no-index", "generated/default/dead_or_alive_4_recomp.1.cpp")
    check(code == 0, f"generated/ is ignored, so git add -A leaves it out: exit {code}\n{text}")


def test_workflows_take_generated_from_the_pin(root):
    macos_workflow = os.path.join(REPO, ".github", "workflows", "macos-build.yml")
    macos_attach = os.path.join(REPO, ".github", "workflows", "macos-attach.yml")
    for path, jobs, gen_path, reusable_forwards in (
            (WORKFLOW, 7, "doa4-recomp/generated", 0),
            (LINUX_WORKFLOW, 1, "doa4-recomp/generated", 0),
            (macos_workflow, 1, "generated", 0),
            (macos_attach, 0, None, 1)):
        t = read(path).decode("utf-8").replace("\r\n", "\n")
        name = os.path.basename(path)
        steps = workflow_steps(t)
        gets = [i for i, s in enumerate(steps) if "repository: dwreckgg/doa4-generated" in s]
        check(len(gets) == jobs, f"{name}: {jobs} step(s) take the generated code: {len(gets)}")
        for i in gets:
            s = steps[i]
            check(all(re.search(r"(?m)^\s*" + re.escape(l) + r"$", s) for l in (
                "uses: actions/checkout@v5", "ref: ${{ steps.generated-pin.outputs.commit }}",
                "ssh-key: ${{ secrets.GENERATED_READ_KEY }}", f"path: {gen_path}", "persist-credentials: false")),
                f"{name}: the pinned commit, read with the read-only key, into {gen_path}/, key not kept: {s}")
            check("id: generated-pin" in steps[i - 1] and "generated_pin.txt" in steps[i - 1], f"{name}: the pin is read just before: {steps[i - 1]!r}")
        if gen_path == "doa4-recomp/generated":
            # the game's own checkout empties its folder, so in each job it comes first
            order = "".join("G" if i in gets else "c" if "path: doa4-recomp," in s else "" for i, s in enumerate(steps))
            check(re.fullmatch(f"c(cG){{{jobs}}}c" if jobs > 1 else "cG", order) is not None, f"{name}: each building or testing job checks out the game, then the generated code (the tests read it too): {order}")
        check(t.count("secrets.GENERATED_READ_KEY") == jobs + reusable_forwards, f"{name}: no other step sees the key")
        if reusable_forwards:
            check("uses: ./.github/workflows/macos-build.yml" in t, f"{name}: forwards key only to reusable macos-build.yml")
        check(re.search(r"(?m)^\s*pull_request", t) is None, f"{name}: never runs for a pull request")


def test_pgo_none_when_absent(root):
    repo = make_repo(root)
    sdk = make_repo(root, "sdk", {"a.txt": b"sdk\n"})
    for how in ("pin", "worktree:" + sdk):
        code, text = pgo("check", "--repo", repo, "--sdk-from", how)
        check(code == 0 and text.strip() == "pgo: none", f"check --sdk-from {how}, no pgo/ files: exit 0, 'pgo: none': exit {code}\n{text!r}")


def test_pgo_refuses_half(root):
    repo = make_repo(root)
    code, text = compute(repo)
    put_pgo(repo, source=None, profile=True)
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: profile without source.txt" in text and "pgo: use" not in text,
          f"check, profile alone: refused: exit {code}\n{text}")
    os.remove(os.path.join(repo, "pgo", "doa4.profdata"))
    c, src = compute(repo)
    put_pgo(repo, source=src, profile=False)
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: source.txt without profile" in text and "pgo: use" not in text,
          f"check, source.txt alone (a matching one): refused: exit {code}\n{text}")


def test_pgo_mismatch_refuses(root):
    repo = make_repo(root)
    code, src = compute(repo)
    put_pgo(repo, source=src)
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 0 and text.strip() == use_line(repo), f"check, matching files: exit 0, '{use_line(repo)}': exit {code}\n{text!r}")
    # source.txt with CRLF (a committed file in a CRLF checkout) reads the same
    put_pgo(repo, source=src.replace("\n", "\r\n"))
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 0 and text.strip() == use_line(repo), f"check, CRLF source.txt: still used: exit {code}\n{text!r}")
    # a fix lands after the profile was made (Review Focus 2): committed, so the tree is clean and the game differs
    write(os.path.join(repo, "src", "x.cpp"), b"int x = 10;\n")
    commit(repo, "hot fix")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: game tree differs" in text and "working tree" not in text and "pgo: use" not in text,
          f"check after a committed fix: refused, game tree differs: exit {code}\n{text}")
    # llvm differs, with the game and the sdk right
    code, src2 = compute(repo)
    put_pgo(repo, source=src2.replace("llvm=23.1.4", "llvm=23.1.3"))
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: llvm differs" in text and "pgo: use" not in text, f"check, llvm=23.1.3: refused: exit {code}\n{text}")
    # a source.txt without its sdk line is refused, never read as a match
    put_pgo(repo, source="".join(l + "\n" for l in src2.splitlines() if not l.startswith("sdk=")))
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused:" in text and "pgo: use" not in text and "Traceback" not in text,
          f"check, source.txt without sdk=: refused: exit {code}\n{text}")
    # the naming mode (names review F1): a profile from before the names line (game, sdk and llvm all matching) and one
    # made in the other mode are refused; a profile made in one mode gives a build in the other mode nothing, silently
    put_pgo(repo, source="".join(l + "\n" for l in src2.splitlines() if not l.startswith("names=")))
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: source.txt malformed: no names line" in text and "pgo: use" not in text,
          f"check, a three-line source.txt (made before the names line) with game, sdk and llvm right: refused: exit {code}\n{text}")
    for other in ("path", "basename"):  # basename: a profile made with the names flag but without the macro prefix maps
        put_pgo(repo, source=src2.replace("names=portable", "names=" + other))
        code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
        check(code == 1 and "pgo: refused: names differ" in text and "pgo: use" not in text, f"check, names={other}: refused: exit {code}\n{text}")
    put_pgo(repo, source=src2)
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 0 and text.strip() == use_line(repo), f"check, the same four lines again: used: exit {code}\n{text!r}")


def test_pgo_sdk_differs(root):
    repo = make_repo(root)
    # pin: netplay_sdk.txt names SDK_A
    code, src = compute(repo, sdk=SDK_B)
    put_pgo(repo, source=src)
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: sdk differs" in text and "pgo: use" not in text, f"check, sdk={SDK_B[:8]} vs pin {SDK_A[:8]}: refused: exit {code}\n{text}")
    write(os.path.join(repo, "netplay_sdk.txt"), f"repo=https://example.invalid/sdk\ncommit={SDK_B}\n".encode("ascii"))
    commit(repo, "pin moves")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 0 and text.strip() == use_line(repo), f"check, pin moved to the profile's sdk: used: exit {code}\n{text}")
    # worktree:PATH reads that repository's HEAD
    sdk = make_repo(root, "sdk", {"a.txt": b"sdk\n"})
    h = head(sdk)
    code, src = compute(repo, sdk=h)
    put_pgo(repo, source=src)
    code, text = pgo("check", "--repo", repo, "--sdk-from", "worktree:" + sdk)
    check(code == 0 and text.strip() == use_line(repo), f"check --sdk-from worktree, HEAD {h[:8]}: used: exit {code}\n{text}")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: sdk differs" in text, f"check --sdk-from pin, profile made against the worktree: refused: exit {code}\n{text}")
    write(os.path.join(sdk, "a.txt"), b"sdk moved\n")
    commit(sdk, "sdk moves")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "worktree:" + sdk)
    check(code == 1 and "pgo: refused: sdk differs" in text and "pgo: use" not in text, f"check --sdk-from worktree after an SDK commit: refused: exit {code}\n{text}")


def test_pgo_dirty_tree_refused(root):
    repo = make_repo(root)
    code, src = compute(repo)
    put_pgo(repo, source=src)
    write(os.path.join(repo, "src", "x.cpp"), b"int x = 11;\n")  # edited, not committed: HEAD's id would match
    code, text = compute(repo)
    check(code == 1 and "pgo: refused: working tree differs in src/x.cpp" in text and "game=" not in text,
          f"compute, src/x.cpp edited: refused: exit {code}\n{text}")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "pgo: refused: working tree differs in src/x.cpp" in text and "pgo: use" not in text,
          f"check, src/x.cpp edited, matching files: refused: exit {code}\n{text}")
    git(repo, "checkout", "--", "src/x.cpp")
    write(os.path.join(repo, "hints.toml"), b"[hints]\na = 9\n")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "working tree differs in hints.toml" in text, f"check, hints.toml edited: refused: exit {code}\n{text}")
    git(repo, "checkout", "--", "hints.toml")
    write(os.path.join(repo, "src", "new.cpp"), b"int n;\n")  # untracked under src/
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 1 and "working tree differs in src/new.cpp" in text, f"check, untracked src/new.cpp: refused: exit {code}\n{text}")
    os.remove(os.path.join(repo, "src", "new.cpp"))
    # edits outside the seven paths do not count
    write(os.path.join(repo, "tools", "y.py"), b"print(3)\n")
    write(os.path.join(repo, "notes.txt"), b"untracked\n")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 0 and text.strip() == use_line(repo), f"check, edits outside the paths only: used: exit {code}\n{text}")
    # no profile at all: a working tree under development configures plainly (nothing is compiled from the id)
    shutil.rmtree(os.path.join(repo, "pgo"))
    write(os.path.join(repo, "src", "x.cpp"), b"int x = 12;\n")
    code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
    check(code == 0 and text.strip() == "pgo: none", f"check, no pgo/ files and src edited: 'pgo: none': exit {code}\n{text}")


def workflow_text():
    return read(WORKFLOW).decode("utf-8").replace("\r\n", "\n")


def workflow_paths(text):
    m = re.search(r"^\s+paths:\s*\[(.*?)\]", text, re.M | re.S)
    return re.findall(r"'([^']+)'", m.group(1)) if m else []


def publish_rule(text):
    return text.split("# PUBLISH RULE", 1)[-1].split("\non:", 1)[0] if "# PUBLISH RULE" in text else ""


def configure_step(text):
    m = re.search(r"- name: Configure and build\n(.*?)(?=\n      - name: |\Z)", text, re.S)
    return [l.strip() for l in m.group(1).split("\n")] if m else []


def test_pgo_workflow_wiring(root):
    text = workflow_text()
    check("pgo/**" in workflow_paths(text), f"workflow: paths: has 'pgo/**': {workflow_paths(text)}")
    check("docs/PGO.md" in text, "workflow: a comment names docs/PGO.md")
    rule = publish_rule(text)
    check("pgo/" in rule, f"workflow: the PUBLISH RULE comment lists pgo/ among the game's inputs: {rule!r}")
    lines = configure_step(text)
    i_check = next((i for i, l in enumerate(lines) if "tools/pgo_source_id.py check --sdk-from pin" in l), None)
    i_cmake = next((i for i, l in enumerate(lines) if l.startswith("cmake --preset")), None)
    check(i_check is not None and i_cmake is not None and i_check < i_cmake,
          f"workflow Configure: the check runs before cmake: check line {i_check}, cmake line {i_cmake}")
    if i_check is None or i_cmake is None or i_check >= i_cmake:
        return
    # the check's exit code is caught on the next line and stops the job before cmake
    m = re.fullmatch(r'set "(\w+)=%errorlevel%"', lines[i_check + 1])
    rc = m.group(1) if m else "?"
    check(m is not None, f"workflow Configure: the line after the check keeps its exit code: {lines[i_check + 1]!r}")
    check(f'if not "%{rc}%"=="0" exit /b 1' in lines[i_check + 1:i_cmake], f"workflow Configure: a non-zero check stops the job before cmake")
    # the profile flag: one line in Windows Configure, gated on 'pgo: use', setting a variable reset before it
    flag_lines = [l.strip() for l in lines if "-fprofile-use" in l]
    check(len(flag_lines) == 1 and '"pgo: use"' in flag_lines[0], f"workflow: -fprofile-use only in one line, gated on 'pgo: use': {flag_lines}")
    m = re.search(r'set "(\w+)= -fprofile-use=%%c' + re.escape(" " + NAMES + MAPS_WF) + '"', flag_lines[0]) if flag_lines else None
    var = m.group(1) if m else "?"
    i_flag = lines.index(flag_lines[0]) if flag_lines and flag_lines[0] in lines else None
    check(m is not None and i_flag is not None and i_check < i_flag < i_cmake, f"workflow Configure: the flag line sits between the check and cmake: {i_flag}")
    check(f'set "{var}="' in lines[i_check:i_flag or 0], f"workflow Configure: {var} is cleared before the flag line")
    cm = lines[i_cmake]
    check(f'"-DCMAKE_C_FLAGS=-march=x86-64-v2%{var}%"' in cm and f'"-DCMAKE_CXX_FLAGS=-march=x86-64-v2%{var}%"' in cm,
          f"workflow Configure: cmake passes %{var}% in both C and C++ flags: {cm}")
    check("profile" not in cm, f"workflow Configure: the cmake line names no profile itself: {cm}")


def test_rpo_release_workflow_option(root):
    """Release plan Task 2 (e, audit Item 4): the Configure step's one `cmake --preset win-amd64-release` line passes
    -DDOA4_RPO_RELEASE=ON exactly once (the release exe starts DOA ONLINE by default) and never the test build's option;
    a comment elsewhere in the workflow cannot satisfy it."""
    lines = [l for l in configure_step(workflow_text()) if l.startswith("cmake --preset win-amd64-release")]
    words = lines[0].split() if len(lines) == 1 else []
    check(len(lines) == 1 and words.count("-DDOA4_RPO_RELEASE=ON") == 1 and not any("DOA4_RPO_TEST_BUILD" in w for w in words)
          and sum("DOA4_RPO_RELEASE" in w for w in words) == 1,
          f"workflow Configure: one cmake --preset win-amd64-release line, -DDOA4_RPO_RELEASE=ON once, no other rpo value: {lines}")


def test_pgo_paths_list_agrees(root):
    ids = load("pgo_source_id")
    listed = workflow_paths(workflow_text())
    # the art pack is data in the exe, not a function: it starts a release run, and the profile fits whatever it holds
    not_in_id = ("pgo/**", "netplay_sdk.txt", "assets/costume_art/**")
    # generated/ is not in this repository: its pin is what a push changes
    want = sorted("generated" if p == "generated_pin.txt" else p[:-3] if p.endswith("/**") else p for p in listed if p not in not_in_id)
    check(len(listed) >= 9 and "netplay_sdk.txt" in listed, f"paths agree: the workflow's paths: list was read: {listed}")
    # src/doa4_costume_art_data.cpp compiles the pack in (#embed), so a new pack is a new game
    check("assets/costume_art/**" in listed and "costume art" in publish_rule(workflow_text()),
          f"paths agree: a new costume art pack starts a release run, and the PUBLISH RULE names it: {listed}")
    # CMakeLists.txt compiles its stages_version in, by which the game offers the stages again
    stages = "tools/doa2u_importer/data/expected_stages.json"
    check(stages in listed and stages in ids.ID_PATHS and "stages" in publish_rule(workflow_text())
          and stages in read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8"),
          f"paths agree: a new list of the DOA2U stages starts a release run, and the PUBLISH RULE names it: {listed}")
    check(sorted(ids.ID_PATHS) == want, f"paths agree: pgo_source_id.ID_PATHS {sorted(ids.ID_PATHS)} == the workflow's {want}")
    for p in ids.ID_PATHS:
        check(os.path.exists(os.path.join(REPO, p)), f"paths agree: {p} exists in this repository")


def test_pgo_gitattributes_binary(root):
    path = os.path.join(REPO, ".gitattributes")
    lines = read(path).decode("ascii").replace("\r\n", "\n").split("\n") if os.path.isfile(path) else []
    check("pgo/*.profdata binary" in lines, f".gitattributes: the line 'pgo/*.profdata binary': {lines}")
    code, text = git(REPO, "check-attr", "binary", "diff", "text", "--", "pgo/doa4.profdata")
    check(code == 0 and "binary: set" in text and "text: unset" in text and "diff: unset" in text,
          f"git check-attr on pgo/doa4.profdata: binary (no text conversion, no diff): exit {code}\n{text}")


def test_pgo_np_build_wiring(root):
    text = read(NP_BUILD).decode("ascii").replace("\r\n", "\n")
    lines = text.split("\n")
    cm = [l for l in lines if l.startswith("cmake --preset")]
    check(len(cm) == 1, f"np_build.bat: one configure line: {cm}")
    cm = cm[0] if cm else ""
    # every configure passes all four flag variables, so none keeps a cached value from an earlier configure
    for name in ("CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS", "CMAKE_EXE_LINKER_FLAGS", "CMAKE_SHARED_LINKER_FLAGS"):
        check(f'"-D{name}=' in cm, f"np_build.bat: the configure line passes {name}: {cm}")
    i_cm = lines.index(cm) if cm in lines else -1
    i_check = next((i for i, l in enumerate(lines) if 'pgo_source_id.py" check --sdk-from "worktree:%DOA4_SDK%"' in l), None)
    check(i_check is not None and i_check < i_cm, f"np_build.bat: the check runs before cmake (lines {i_check}, {i_cm})")
    flag_lines = [l for l in lines if "-fprofile-use" in l]
    check(len(flag_lines) == 1 and '"pgo: use"' in flag_lines[0], f"np_build.bat: -fprofile-use only in one line gated on 'pgo: use': {flag_lines}")
    for needle in ("-fprofile-generate", "-DDOA4_PGO_DUMP", "-Wl,/force:unresolved", "-Wl,/export:__llvm_profile_dump"):
        check(needle in text, f"np_build.bat: the instrumented mode passes {needle}")
    # the profile names of file-local functions carry no source path in either mode (docs/PGO.md), so a build at
    # another path (CI) finds them: the flag sits in the gen line and in the use line, and nowhere else
    ids = load("pgo_source_id")
    check(getattr(ids, "NAMES_FLAG", None) == NAMES and getattr(ids, "MACRO_ROOTS", None) == ("/doa4", "/rexglue-sdk")
          and getattr(ids, "NAMES_MODE", None) == "portable",
          f"pgo_source_id.py: NAMES_FLAG is the scripts' flag, MACRO_ROOTS their map targets, NAMES_MODE portable: "
          f"{getattr(ids, 'NAMES_FLAG', None)!r}, {getattr(ids, 'MACRO_ROOTS', None)!r}, {getattr(ids, 'NAMES_MODE', None)!r}")
    # the anonymous-namespace hash follows the source file's name: both profile lines map the game and SDK roots
    root_lines = [l for l in lines if l.startswith('set "PGO_ROOT=')]
    check(root_lines == ['set "PGO_ROOT=%CD:\\=/%"'] and lines.index(root_lines[0]) > lines.index('cd /d "%~dp0.."'),
          f"np_build.bat: PGO_ROOT is the worktree's folder with forward slashes, set after the cd: {root_lines}")
    gen_lines = [l for l in lines if "-fprofile-generate" in l and not l.lower().startswith("rem ")]
    names_lines = [l for l in lines if NAMES in l and not l.lower().startswith("rem ")]  # commands, not the comment
    check(len(gen_lines) == 1 and len(flag_lines) == 1 and sorted(names_lines) == sorted(gen_lines + flag_lines),
          f"np_build.bat: {NAMES!r} in exactly the gen and the use line: gen {gen_lines}, use {flag_lines}, with it {names_lines}")
    maps_lines = [l for l in lines if MAPS_BAT.strip() in l and not l.lower().startswith("rem ")]
    check(len(gen_lines) == 1 and len(flag_lines) == 1 and sorted(maps_lines) == sorted(gen_lines + flag_lines)
          and all(l.rstrip().endswith(NAMES + MAPS_BAT + '"') for l in maps_lines),
          f"np_build.bat: the gen and the use line end with {NAMES + MAPS_BAT!r}: {maps_lines}")
    check(not any(l.rstrip().endswith("(") for l in lines), "np_build.bat: no parenthesised block (no errorlevel read inside one)")


def check_no_v3_build_route():
    """No build route may name the AVX2 CPU level outside the narrow runtime-CPUID-gated exemptions."""
    needle = "x86-64-v" + "3"  # built at run time so this file does not match itself
    r = subprocess.run(["git", "grep", "-n", "-I", needle, "--", ".", ":!thirdparty", ":!generated"],
                       cwd=REPO, capture_output=True, text=True)
    # git grep exits 0 (hits) or 1 (none); anything else, or any stderr, means the search did not run
    check(r.returncode in (0, 1) and not r.stderr.strip(), f"git grep ran: rc {r.returncode}, stderr {r.stderr.strip()!r}")
    # one table: file -> text a hit must hold to be exempt (None: every hit in the file).
    # suitconv_fp_control.cpp is the FMA control (dev PC only); doa4_fpu_v3.cpp is the
    # runtime-CPUID-gated AVX2+FMA dispatch TU and its host test.
    exempt = {
        "CMakeLists.txt": "src/doa4_fpu_v3.cpp",
        "src/doa4_fpu_v3.cpp": None,
        "tests/host/run_doa4_fpu_dispatch_test.bat": "doa4_fpu_v3.cpp",
        "tests/host/suitconv_fp_control.cpp": None,
    }

    def is_exempt(line):
        path, _, rest = line.partition(":")
        if path not in exempt:
            return False
        return exempt[path] is None or exempt[path] in rest

    lines = r.stdout.splitlines()
    exempt_found = sorted({l.split(":")[0] for l in lines if is_exempt(l)})
    check(exempt_found == sorted(exempt),
          f"positive control: the raw search output holds a hit for each exempt entry (the search found the tree): {exempt_found}")
    hits = [l for l in lines if not is_exempt(l)]
    check(not hits, f"no {needle} build route outside the exempt entries: {hits}")


def test_no_v3_build_route(root):
    check_no_v3_build_route()



# ---- the wiring under real cmd: the workflow step's own lines and np_build.bat configure, cmake replaced by a recorder

WF_STEP = "Configure and build"
WF_VSDEVCMD = r'set "DOA4_VSDEVCMD=%VS%\Common7\Tools\VsDevCmd.bat"'
BAT_VSDEVCMD = r'"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat"'
PLAIN = "-march=x86-64-v2"
SHLINK = "-Wl,/force:unresolved -Wl,/export:__llvm_profile_dump"
GUARD = "pgo: use line read but no flag set"
NAMES = "-mllvm -static-func-full-module-prefix=false"  # path-free profile names for file-local functions
# path-free anonymous-namespace names: the game and SDK roots mapped to fixed tokens (the script text and the workflow text)
MAPS_BAT = " -fmacro-prefix-map=%PGO_ROOT%=/doa4 -fmacro-prefix-map=%DOA4_SDK%=/rexglue-sdk"
MAPS_WF = (" -fmacro-prefix-map=%GITHUB_WORKSPACE:\\=/%/doa4-recomp=/doa4"
           " -fmacro-prefix-map=%GITHUB_WORKSPACE:\\=/%/rexglue-sdk=/rexglue-sdk")


def maps_want(game_root, sdk_root):
    """The two map flags as cmake receives them, for a game and an SDK root with forward slashes."""
    return f" -fmacro-prefix-map={game_root}=/doa4 -fmacro-prefix-map={sdk_root}=/rexglue-sdk"


def step_run_lines(text, step):
    """The 'run: |' block of the named workflow step, dedented: the lines the runner writes into its .cmd file."""
    lines = text.split("\n")
    i = next((k for k, l in enumerate(lines) if l.strip() == f"- name: {step}"), None)
    j = next((k for k in range(i + 1, len(lines)) if lines[k].strip() == "run: |"), None) if i is not None else None
    if j is None:
        return []
    key = len(lines[j]) - len(lines[j].lstrip())
    body = []
    for l in lines[j + 1:]:
        if l.strip() and len(l) - len(l.lstrip()) <= key:
            break
        body.append(l)
    while body and not body[-1].strip():
        body.pop()
    ind = min((len(l) - len(l.lstrip()) for l in body if l.strip()), default=0)
    return [l[ind:] for l in body]


def make_stubs(root):
    """cmake.cmd (first on PATH) records its arguments one per line through Python's own argv parsing (what cmake.exe
    would get); VsDevCmd.bat does nothing. A .cmd called without CALL ends its caller, so nothing after cmake runs."""
    d = os.path.join(root, "stubs")
    os.makedirs(d)
    rec_py = os.path.join(d, "cmake_rec.py")
    with open(rec_py, "w", encoding="ascii", newline="\n") as f:
        f.write("import os, sys\n"
                "with open(os.environ['DOA4_TEST_CMAKE_REC'], 'a', encoding='utf-8', newline=chr(10)) as f:\n"
                "    f.write(''.join(a + chr(10) for a in sys.argv[1:]) + '--end of call--' + chr(10))\n")
    with open(os.path.join(d, "cmake.cmd"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(f'@"{sys.executable}" -I -B "{rec_py}" %*\n')
    vsdev = os.path.join(d, "VsDevCmd.bat")
    with open(vsdev, "w", encoding="ascii", newline="\r\n") as f:
        f.write("@exit /b 0\n")
    return d, vsdev


def recorded_calls(rec):
    if not os.path.isfile(rec):
        return None
    return [c.split("\n")[:-1] for c in read(rec).decode("utf-8").split("--end of call--\n") if c]


def dflags(args):
    out = {}
    for a in args:
        if a.startswith("-D") and "=" in a:
            k, _, v = a[2:].partition("=")
            out[k] = v
    return out


def test_pgo_wiring_cmd(root):
    check(os.name == "nt", "wiring under cmd: needs Windows cmd (CI is Windows); never skipped")
    if os.name != "nt":
        return
    root = os.path.realpath(root)  # long names (a runner's TEMP can be an 8.3 path)
    stubs, vsdev = make_stubs(root)
    # the workflow side: the step's lines read from the workflow file, up to its first cmake line
    body = step_run_lines(workflow_text(), WF_STEP)
    i_cm = next((i for i, l in enumerate(body) if l.startswith("cmake --preset")), None)
    n_vs = body.count(WF_VSDEVCMD)
    check(i_cm is not None and n_vs == 1, f"wiring fixture: the step has a cmake --preset line ({i_cm}) and one VsDevCmd line ({n_vs}): {body}")
    if i_cm is None or n_vs != 1:
        return
    body = [f'set "DOA4_VSDEVCMD={vsdev}"' if l == WF_VSDEVCMD else re.sub(r"\$\{\{[^}]*\}\}", "x", l) for l in body[:i_cm + 1]]
    # the bat side: a fixture repository with np_build.bat (its absolute VsDevCmd path pointed at the stub) and
    # pgo_source_id.py in tools/, the seven id paths from ID_FILES, and netplay_sdk.txt naming the fixture SDK's HEAD
    bat = read(NP_BUILD)
    n_bat = bat.count(BAT_VSDEVCMD.encode("ascii"))
    check(n_bat == 1, f"wiring fixture: np_build.bat calls VsDevCmd at its one absolute path: {n_bat}")
    if n_bat != 1:
        return
    bat = bat.replace(BAT_VSDEVCMD.encode("ascii"), f'"{vsdev}"'.encode("utf-8"))
    sdk = make_repo(root, "sdk", {"a.txt": b"sdk\n"})
    ws = os.path.join(root, "ws")
    files = {**ID_FILES, "tools/y.py": b"print(1)\n", "README.md": b"# readme\n",
             "netplay_sdk.txt": f"repo=https://example.invalid/sdk\ncommit={head(sdk)}\n".encode("ascii"),
             "tools/pgo_source_id.py": read(PGO_ID), "tools/np_build.bat": bat}
    repo = make_repo(ws, "doa4-recomp", files)
    fx_bat = os.path.join(repo, "tools", "np_build.bat")
    rt = os.path.join(root, "runner_temp")
    os.makedirs(rt)
    base = {k: v for k, v in os.environ.items() if not k.upper().startswith("PGO_") and k.upper() != "DOA4_PGO"}
    base.update(PATH=stubs + os.pathsep + os.path.dirname(sys.executable) + os.pathsep + os.environ.get("PATH", ""),
                RUNNER_TEMP=rt, GITHUB_WORKSPACE=r"D:\a\r\r", DOA4_SDK=sdk.replace(os.sep, "/"))
    n = [0]

    def run_side(side, extra=None, wf_body=None, bat_path=None):
        n[0] += 1
        rec = os.path.join(root, f"rec_{n[0]}.txt")
        env = dict(base, DOA4_TEST_CMAKE_REC=rec, **(extra or {}))
        if side == "workflow":
            script = os.path.join(root, f"wf_{n[0]}.cmd")
            with open(script, "w", encoding="utf-8", newline="\r\n") as f:
                f.write("\n".join(["@echo off", f'cd /d "{ws}"', *(wf_body or body)]) + "\n")
            line = f'cmd /D /E:ON /V:OFF /S /C "CALL "{script}""'
        else:
            line = f'cmd /D /E:ON /V:OFF /S /C "CALL "{bat_path or fx_bat}" configure"'
        try:
            p = subprocess.run(line, cwd=root, env=env, capture_output=True, text=True, encoding="utf-8",
                               errors="replace", timeout=180)
            code, out = p.returncode, p.stdout + p.stderr
        except subprocess.TimeoutExpired:
            code, out = "timeout", ""
        return code, out, recorded_calls(rec)

    def reached(what, res):
        code, out, calls = res
        ok = calls is not None and len(calls) == 1 and calls[0][:2] == ["--preset", "win-amd64-release"]
        check(ok and code == 0, f"wiring {what}: cmake reached once with --preset, exit 0: exit {code}, calls {calls}\n{out}")
        return (dflags(calls[0]), calls[0]) if ok else ({}, [])

    def stopped(what, res, text):
        code, out, calls = res
        check(calls is None, f"wiring {what}: cmake never reached: {calls}\n{out}")
        check(code not in (0, "timeout"), f"wiring {what}: exit code not 0: {code}\n{out}")
        check(text in out, f"wiring {what}: prints {text!r}:\n{out}")

    def plain(what, f, args, bat_side):
        check(f.get("CMAKE_C_FLAGS") == PLAIN and f.get("CMAKE_CXX_FLAGS") == PLAIN,
              f"wiring {what}: plain C and C++ flags: {f.get('CMAKE_C_FLAGS')!r}, {f.get('CMAKE_CXX_FLAGS')!r}")
        check(not any("-fprofile" in a or "-bogus" in a or "static-func" in a or "prefix-map" in a for a in args),
              f"wiring {what}: no -fprofile, no profile-name flag and nothing inherited anywhere: {args}")
        check(f.get("CMAKE_SHARED_LINKER_FLAGS", "") == "" and f.get("CMAKE_EXE_LINKER_FLAGS", "") == "",
              f"wiring {what}: linker flags empty: {f.get('CMAKE_SHARED_LINKER_FLAGS')!r}, {f.get('CMAKE_EXE_LINKER_FLAGS')!r}")
        if bat_side:
            check("CMAKE_SHARED_LINKER_FLAGS" in f and "CMAKE_EXE_LINKER_FLAGS" in f, f"wiring {what}: both linker flags passed (empty): {args}")

    sides = ("workflow", "np_build.bat")
    # none: no pgo/ folder; inherited: PGO_C / PGO_USE set in the environment, no pgo/ folder
    for side in sides:
        f, args = reached(f"{side} none", run_side(side))
        plain(f"{side} none", f, args, side != "workflow")
        f, args = reached(f"{side} inherited", run_side(side, {"PGO_C": " -bogus", "PGO_USE": " -bogus"}))
        plain(f"{side} inherited PGO_C/PGO_USE= -bogus", f, args, side != "workflow")
    # gen (np_build.bat only), an absolute folder with backslashes
    gen_dir = os.path.join(root, "prof")
    res = run_side("np_build.bat", {"DOA4_PGO": "gen:" + gen_dir})
    f, args = reached("np_build.bat gen", res)
    bat_maps = maps_want(repo.replace(os.sep, "/"), sdk.replace(os.sep, "/"))
    wf_maps = maps_want("D:/a/r/r/doa4-recomp", "D:/a/r/r/rexglue-sdk")  # GITHUB_WORKSPACE=D:\a\r\r above
    want = f"{PLAIN} -fprofile-generate={gen_dir.replace(os.sep, '/')} -DDOA4_PGO_DUMP {NAMES}{bat_maps}"
    check(f.get("CMAKE_C_FLAGS") == want and f.get("CMAKE_CXX_FLAGS") == want,
          f"wiring np_build.bat gen: C and C++ flags are {want!r}: {f.get('CMAKE_C_FLAGS')!r}, {f.get('CMAKE_CXX_FLAGS')!r}")
    check(f.get("CMAKE_SHARED_LINKER_FLAGS") == SHLINK, f"wiring np_build.bat gen: shared linker flags {SHLINK!r}: {f.get('CMAKE_SHARED_LINKER_FLAGS')!r}")
    check(f.get("CMAKE_EXE_LINKER_FLAGS") == "", f"wiring np_build.bat gen: exe linker flags passed empty: {f.get('CMAKE_EXE_LINKER_FLAGS')!r}")
    # use: matching pgo/ files (made against the fixture SDK's HEAD, which the pin names too)
    code, src = compute(repo, sdk=head(sdk))
    check(code == 0, f"wiring fixture: compute: exit {code}\n{src}")
    put_pgo(repo, source=src)
    profile = os.path.join(repo, "pgo", "doa4.profdata")
    for side in sides:
        res = run_side(side)
        f, args = reached(f"{side} use", res)
        m = re.search(r"^pgo: use (\S.*?)\s*$", res[1], re.M)
        path = m.group(1) if m else ""
        check(m is not None and "\\" not in path and os.path.isabs(path) and os.path.isfile(path) and os.path.samefile(path, profile),
              f"wiring {side} use: 'pgo: use <absolute path, forward slashes>' names the fixture's profile: {path!r}\n{res[1]}")
        want = f"{PLAIN} -fprofile-use={path} {NAMES}" + (wf_maps if side == "workflow" else bat_maps)
        check(bool(path) and f.get("CMAKE_C_FLAGS") == want and f.get("CMAKE_CXX_FLAGS") == want,
              f"wiring {side} use: C and C++ flags are {want!r}: {f.get('CMAKE_C_FLAGS')!r}, {f.get('CMAKE_CXX_FLAGS')!r}")
        check("-fprofile" not in f.get("CMAKE_SHARED_LINKER_FLAGS", "") + f.get("CMAKE_EXE_LINKER_FLAGS", ""),
              f"wiring {side} use: no profile flag in the linker flags: {args}")
        if side != "workflow":
            check(f.get("CMAKE_SHARED_LINKER_FLAGS") == "" and f.get("CMAKE_EXE_LINKER_FLAGS") == "", f"wiring {side} use: linker flags passed empty: {args}")
    # round-3 review R3-1: a caller's DOA4_SDK with backslashes and a trailing separator still gives the forward-slash
    # SDK map (clang matches the map against CMake's forward-slash compile paths and says nothing when it does not match)
    # (the third spelling is relative to the cmd's folder, root: made absolute before np_build.bat changes folder)
    for spelled in (sdk.replace("/", os.sep) + os.sep, sdk.replace(os.sep, "/") + "/", os.path.relpath(sdk, root) + os.sep):
        res = run_side("np_build.bat", {"DOA4_SDK": spelled})
        f, args = reached(f"np_build.bat use, DOA4_SDK={spelled!r}", res)
        m = re.search(r"^pgo: use (\S.*?)\s*$", res[1], re.M)
        want = f"{PLAIN} -fprofile-use={m.group(1) if m else '?'} {NAMES}{bat_maps}"
        check(f.get("CMAKE_C_FLAGS") == want and f.get("REXSDK_DIR") == sdk.replace(os.sep, "/"),
              f"wiring np_build.bat use, DOA4_SDK={spelled!r}: the map and REXSDK_DIR name the SDK in forward slashes, no trailing "
              f"slash: {f.get('CMAKE_C_FLAGS')!r}, REXSDK_DIR {f.get('REXSDK_DIR')!r}")
    # off (np_build.bat only), with the matching pgo/ files present: still plain
    res = run_side("np_build.bat", {"DOA4_PGO": "off"})
    f, args = reached("np_build.bat off", res)
    plain("np_build.bat off", f, args, True)
    check("pgo: off" in res[1], f"wiring np_build.bat off: prints 'pgo: off':\n{res[1]}")
    # the guard: the flag line dropped from a copy, so a 'pgo: use' line sets no flag: the job stops before cmake
    wf_flag = [i for i, l in enumerate(body) if "-fprofile-use=%%c" in l]
    bat_lines = bat.split(b"\r\n")
    bat_flag = [i for i, l in enumerate(bat_lines) if b"-fprofile-use=%%c" in l]
    check(len(wf_flag) == 1 and len(bat_flag) == 1, f"wiring fixture: one flag line each: {wf_flag}, {bat_flag}")
    if len(wf_flag) == 1 and len(bat_flag) == 1:
        noflag_body = body[:wf_flag[0]] + ["rem the flag line, dropped by the test"] + body[wf_flag[0] + 1:]
        stopped("workflow use, flag line dropped", run_side("workflow", wf_body=noflag_body), GUARD)
        noflag_bat = os.path.join(repo, "tools", "np_build_noflag.bat")
        write(noflag_bat, b"\r\n".join(bat_lines[:bat_flag[0]] + [b"rem the flag line, dropped by the test"] + bat_lines[bat_flag[0] + 1:]))
        stopped("np_build.bat use, flag line dropped", run_side("np_build.bat", bat_path=noflag_bat), GUARD)
        os.remove(noflag_bat)
    # half: the profile alone
    os.remove(os.path.join(repo, "pgo", "source.txt"))
    for side in sides:
        stopped(f"{side} half", run_side(side), "pgo: refused: profile without source.txt")
    # mismatch: a fix committed after the profile was made
    put_pgo(repo, source=src)
    write(os.path.join(repo, "src", "x.cpp"), b"int x = 10;\n")
    commit(repo, "hot fix")
    for side in sides:
        stopped(f"{side} mismatch", run_side(side), "pgo: refused: game tree differs")


def test_pgo_gen_preset(root):
    """Dedicated persistent pgo-gen presets, ThinLTO cache flags, and np_build.bat configure-pgo-gen."""
    data = json.loads(read(os.path.join(REPO, "CMakePresets.json")).decode("utf-8"))
    cfg = {p["name"]: p for p in data["configurePresets"]}
    bld = {p["name"]: p for p in data["buildPresets"]}
    for name, parent, bdir in (
        ("win-amd64-pgo-gen", "win-amd64-release", "${sourceDir}/out/build/win-amd64-pgo-gen"),
        ("linux-amd64-pgo-gen", "linux-amd64-release", "${sourceDir}/out/build/linux-amd64-pgo-gen"),
    ):
        p = cfg.get(name)
        check(p is not None and p.get("inherits") == parent and p.get("binaryDir") == bdir
              and p.get("cacheVariables", {}).get("REXGLUE_SKIP_CODEGEN") == "ON",
              f"CMakePresets: {name} inherits {parent} with own binaryDir {bdir} and REXGLUE_SKIP_CODEGEN=ON: {p}")
        bp = bld.get(name)
        check(bp is not None and bp.get("configurePreset") == name,
              f"CMakePresets: buildPreset {name} targets {name}: {bp}")
    cm = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8")
    check("DOA4_LTO_CACHE_DIR" in cm and "${CMAKE_BINARY_DIR}/lto_cache" in cm
          and "/lldltocache:${DOA4_LTO_CACHE_DIR}" in cm,
          "CMakeLists.txt: Windows ThinLTO cache enabled via /lldltocache:${DOA4_LTO_CACHE_DIR}")
    check("--thinlto-cache-dir=${DOA4_LTO_CACHE_DIR}" in cm,
          "CMakeLists.txt: Linux ThinLTO cache enabled via --thinlto-cache-dir=${DOA4_LTO_CACHE_DIR}")
    if os.name != "nt":
        return
    root = os.path.realpath(root)
    stubs, vsdev = make_stubs(root)
    bat = read(NP_BUILD).replace(BAT_VSDEVCMD.encode("ascii"), f'"{vsdev}"'.encode("utf-8"))
    sdk = make_repo(root, "sdk", {"a.txt": b"sdk\n"})
    ws = os.path.join(root, "ws")
    files = {**ID_FILES, "netplay_sdk.txt": f"repo=https://example.invalid/sdk\ncommit={head(sdk)}\n".encode("ascii"),
             "tools/pgo_source_id.py": read(PGO_ID), "tools/np_build.bat": bat}
    repo = make_repo(ws, "doa4-recomp", files)
    fx_bat = os.path.join(repo, "tools", "np_build.bat")
    rec = os.path.join(root, "rec_pgogen.txt")
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("PGO_") and k.upper() != "DOA4_PGO"}
    env.update(PATH=stubs + os.pathsep + os.path.dirname(sys.executable) + os.pathsep + os.environ.get("PATH", ""),
               DOA4_SDK=sdk.replace(os.sep, "/"), DOA4_TEST_CMAKE_REC=rec)
    line = f'cmd /D /E:ON /V:OFF /S /C "CALL "{fx_bat}" configure-pgo-gen"'
    p = subprocess.run(line, cwd=root, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=180)
    calls = recorded_calls(rec)
    ok = p.returncode == 0 and calls is not None and len(calls) == 1 and calls[0][:2] == ["--preset", "win-amd64-pgo-gen"]
    check(ok, f"configure-pgo-gen: cmake reached once with --preset win-amd64-pgo-gen: rc={p.returncode}, calls={calls}\n{p.stdout}{p.stderr}")
    if ok:
        f = dflags(calls[0])
        bat_maps = maps_want(repo.replace(os.sep, "/"), sdk.replace(os.sep, "/"))
        want = f"{PLAIN} -fprofile-generate -DDOA4_PGO_DUMP {NAMES}{bat_maps}"
        check(f.get("CMAKE_C_FLAGS") == want and f.get("CMAKE_CXX_FLAGS") == want,
              f"configure-pgo-gen: path-free -fprofile-generate flags: got C={f.get('CMAKE_C_FLAGS')!r} want={want!r}")
        check(f.get("CMAKE_SHARED_LINKER_FLAGS") == SHLINK and f.get("CMAKE_EXE_LINKER_FLAGS") == "",
              f"configure-pgo-gen: linker flags: shared={f.get('CMAKE_SHARED_LINKER_FLAGS')!r} exe={f.get('CMAKE_EXE_LINKER_FLAGS')!r}")
        check("--fresh" not in calls[0], f"configure-pgo-gen: never passes --fresh (keeps incremental cache): {calls[0]}")
        check("pgo: gen env" in p.stdout, f"configure-pgo-gen: prints 'pgo: gen env':\n{p.stdout}")


def test_np_run_posix_and_linux_pgo_dump(root):
    """Task 2: Linux dl_iterate_phdr __llvm_profile_dump and POSIX-clean tools/np_run.py."""
    src = read(os.path.join(REPO, "src", "net", "np_session.cpp")).decode("utf-8")
    m = re.search(r"#ifdef DOA4_PGO_DUMP\b(.*?)#endif", src[src.find("const int exe_rc = __llvm_profile_dump"):], re.S)
    # Locate the second DOA4_PGO_DUMP block (the dump loop itself)
    pos = src.find("const int exe_rc = __llvm_profile_dump")
    start = src.rfind("#ifdef DOA4_PGO_DUMP", 0, pos)
    end = src.find("if (ask_host && s.host.quit)", pos)
    block = src[start:end] if start >= 0 and end > pos else ""
    check("#elif defined(__linux__)" in block and "dl_iterate_phdr" in block and "RTLD_NOLOAD" in block
          and '"__llvm_profile_dump"' in block and "dlpi_name" in block,
          f"np_session.cpp: Linux DOA4_PGO_DUMP uses dl_iterate_phdr + RTLD_NOLOAD + dlsym(__llvm_profile_dump):\n{block[:400]}")
    nr = load("np_run")
    orig_plat = nr.sys.platform
    try:
        nr.sys.platform = "linux"
        ns = nr.build_parser().parse_args(["record", "t", "--userdata", "u", "--runs", "r"])
        check(nr.launch_startupinfo(ns) is None, "np_run: launch_startupinfo returns None on POSIX")
        check(nr.hidden_startupinfo() is None, "np_run: hidden_startupinfo returns None on POSIX")
    finally:
        nr.sys.platform = orig_plat
    nr_text = read(os.path.join(REPO, "tools", "np_run.py")).decode("utf-8")
    check("start_new_session" in nr_text and "killpg" in nr_text,
          "np_run.py: uses start_new_session and os.killpg for POSIX timeout cleanup")




def test_pgo_source_unreadable(root):
    """M1: a source.txt that exists but cannot be read is a refusal, never a traceback (a deny-read ACE, as the
    review's probe made it; a directory named source.txt never reaches the read: it is not a file)."""
    repo = make_repo(root)
    code, src = compute(repo)
    put_pgo(repo, source=src)
    path = os.path.join(repo, "pgo", "source.txt")
    user = os.environ.get("USERNAME", "")
    d = subprocess.run(["icacls", path, "/deny", f"{user}:(R)"], capture_output=True, text=True, errors="replace", timeout=60)
    check(d.returncode == 0, f"fixture: icacls /deny {user}:(R): exit {d.returncode}\n{d.stdout}{d.stderr}")
    try:
        try:
            with open(path, "rb") as f:
                f.read()
            readable = True
        except OSError:
            readable = False
        check(not readable, "fixture: source.txt with the deny-read ACE cannot be read here")
        code, text = pgo("check", "--repo", repo, "--sdk-from", "pin")
        check(code == 1 and "pgo: refused: source.txt could not be read:" in text and "Traceback" not in text and "pgo: use" not in text,
              f"check, unreadable source.txt: refused, no traceback: exit {code}\n{text}")
    finally:
        subprocess.run(["icacls", path, "/remove:d", user], capture_output=True, timeout=60)


def test_pgo_llvm_version_agrees(root):
    """M2: LLVM in pgo_source_id.py is the workflow's LLVM: its step's name and its download URL."""
    spec = importlib.util.spec_from_file_location("pgo_source_id_m2", PGO_ID)
    ids = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ids)
    text = workflow_text()
    names = re.findall(r"^\s*- name: LLVM (\d+\.\d+\.\d+)\s*$", text, re.M)
    urls = re.findall(r"llvmorg-(\d+\.\d+\.\d+)", text)
    check(len(names) == 1 and names[0] == ids.LLVM, f"LLVM: the workflow's one 'LLVM x.y.z' step names {ids.LLVM}: {names}")
    check(len(urls) >= 1 and all(u == ids.LLVM for u in urls), f"LLVM: the workflow's download URL is llvmorg-{ids.LLVM}: {urls}")


WAY_OUT = "(to build without the profile: DOA4_PGO=off locally; in CI delete pgo/doa4.profdata and pgo/source.txt)"


def test_pgo_refusal_way_out(root):
    """M4: every refusal printed by check ends with the way out, and BUILDING.md section 6 says it too."""
    repo = make_repo(root)
    code, src = compute(repo)
    cases = []
    put_pgo(repo, source=None)
    cases.append(("profile alone", pgo("check", "--repo", repo, "--sdk-from", "pin")))
    os.remove(os.path.join(repo, "pgo", "doa4.profdata"))
    put_pgo(repo, source=src, profile=False)
    cases.append(("source.txt alone", pgo("check", "--repo", repo, "--sdk-from", "pin")))
    put_pgo(repo, source=src)
    cases.append(("bad --sdk-from", pgo("check", "--repo", repo, "--sdk-from", "nowhere")))
    put_pgo(repo, source=src.replace("llvm=23.1.4", "llvm=23.1.3"))
    cases.append(("llvm", pgo("check", "--repo", repo, "--sdk-from", "pin")))
    put_pgo(repo, source="game=1\n")
    cases.append(("malformed", pgo("check", "--repo", repo, "--sdk-from", "pin")))
    put_pgo(repo, source=src.replace(SDK_A, SDK_B))
    cases.append(("sdk", pgo("check", "--repo", repo, "--sdk-from", "pin")))
    put_pgo(repo, source=src)
    write(os.path.join(repo, "src", "x.cpp"), b"int x = 11;\n")
    cases.append(("dirty", pgo("check", "--repo", repo, "--sdk-from", "pin")))
    commit(repo, "hot fix")
    cases.append(("game", pgo("check", "--repo", repo, "--sdk-from", "pin")))
    for what, (code, text) in cases:
        lines = [l for l in text.splitlines() if l.startswith("pgo: refused:")]
        check(code == 1 and len(lines) == 1 and lines[0].endswith(" " + WAY_OUT),
              f"check refusal ({what}) ends with the way out: exit {code}\n{text}")
    building = read(os.path.join(REPO, "docs", "BUILDING.md")).decode("utf-8")
    s6 = building.split("## 6. Build", 1)[-1].split("## 7.", 1)[0]
    check("DOA4_PGO=off" in s6 and "pgo/doa4.profdata" in s6 and "pgo/source.txt" in s6,
          "docs/BUILDING.md section 6: a refusal's way out (DOA4_PGO=off; in CI delete both pgo/ files)")


def test_pgo_docs(root):
    doc = os.path.join(REPO, "docs", "PGO.md")
    text = read(doc).decode("utf-8").replace("\r\n", "\n") if os.path.isfile(doc) else ""
    # release plan Task 2: 60 -> 75, for the release build option section (training build OFF, build ids)
    check(0 < text.count("\n") < 75, f"docs/PGO.md: exists, under 75 lines: {text.count(chr(10))}")
    for needle in ("tools/pgo_recipe.py", "pgo/source.txt", "pgo/doa4.profdata", "DOA4_PGO",
                   "out/build/win-amd64-release", "ninja", "HEAD commit", NAMES, "names=portable", "-fmacro-prefix-map"):
        check(needle in text, f"docs/PGO.md names {needle}")
    building = read(os.path.join(REPO, "docs", "BUILDING.md")).decode("utf-8")
    s6 = building.split("## 6. Build", 1)[-1].split("## 7.", 1)[0]
    check("PGO.md" in s6, "docs/BUILDING.md section 6 links docs/PGO.md")


GOOD_LOG = "12:00:00.1 quit at frame 4000: quit frame\n12:00:00.2 pgo dump: exe 0, dlls 12/12\n"


def test_pgo_recipe_run_judge(root):
    rc = load("pgo_recipe")
    judge = rc.judge_run
    ok, why = judge(0, "status ok\nexit 0 after 74 s\n", GOOD_LOG, 13)
    check(ok is True, f"run judge: a good run is good: {why}")
    ok, why = judge(0, "status ok\r\nexit 0\r\n", GOOD_LOG.replace("\n", "\r\n"), 13)
    check(ok is True, f"run judge: CRLF files read the same: {why}")
    bad = [((1, "status ok\n", GOOD_LOG, 13), "exit"),
           ((0, "status failed\n", GOOD_LOG, 13), "status"),
           ((0, "note\nstatus ok\n", GOOD_LOG, 13), "status"),
           ((0, None, GOOD_LOG, 13), "status"),
           ((0, "status ok\n", GOOD_LOG.replace("dlls 12/12", "dlls 11/12 (failed: rexapp.dll=-1)"), 13), "dump"),
           ((0, "status ok\n", GOOD_LOG.replace("dlls 12/12", "dlls 0/0"), 1), "dump"),
           ((0, "status ok\n", GOOD_LOG.replace("exe 0,", "exe 3,"), 13), "dump"),
           ((0, "status ok\n", GOOD_LOG.replace("dlls 12/12", "dlls 12/12 extra"), 13), "dump"),
           ((0, "status ok\n", "12:00:00.1 quit at frame 4000: quit frame\n", 13), "dump"),
           ((0, "status ok\n", None, 13), "dump"),
           ((0, "status ok\n", GOOD_LOG, 12), "profraw"),
           ((0, "status ok\n", GOOD_LOG, 14), "profraw"),
           ((0, "status ok\n", GOOD_LOG, 0), "profraw")]
    for args, token in bad:
        ok, why = judge(*args)
        check(ok is False and token in why, f"run judge {args[0]}, {args[1]!r}, dump line {('dump' in (args[2] or ''))}, {args[3]} profraw: refused naming {token!r}: {ok} {why!r}")
    # source.txt text: compute's four lines, normalised to LF; anything else refused
    good = f"game={'a' * 64}\nsdk={SDK_B}\nllvm=23.1.4\nnames=portable\n"
    good_linux = f"game={'a' * 64}\nsdk={SDK_B}\nllvm=23\nnames=portable\n"
    check(rc.source_text(good.replace("\n", "\r\n")) == good, "recipe: source.txt text from compute's CRLF output is LF")
    check(rc.source_text(good_linux) == good_linux, "recipe: source_text accepts Linux llvm=23")
    for wrong in (good.replace("llvm=23.1.4\n", ""), good.replace("a" * 64, "a" * 63), "pgo: refused: x\n", good + "x=1\n",
                  good.replace("names=portable\n", ""), good.replace("names=portable", "names=path"),
                  good.replace("names=portable", "names=basename")):
        try:
            rc.source_text(wrong)
            got = "accepted"
        except ValueError as e:
            got = f"ValueError: {e}"
        check(got.startswith("ValueError"), f"recipe: source.txt text refused for {wrong!r}: {got}")


def recipe_cli(root, toml_text, stray=False):
    out = os.path.join(root, "out")
    if stray:
        write(os.path.join(out, "prof", "left.profraw"), b"old")
    toml = os.path.join(root, "dead_or_alive_4.toml")
    write(toml, toml_text.encode("ascii"))
    wt = os.path.join(root, "not a worktree")
    os.makedirs(wt)
    code, text = run(PGO_RECIPE, "--worktree", wt, "--sdk", os.path.join(root, "no sdk"), "--out", out,
                     "--tag-prefix", "t1", "--toml", toml, "--userdata", os.path.join(root, "ud"))
    log = read(os.path.join(out, "recipe.log")).decode("utf-8") if os.path.isfile(os.path.join(out, "recipe.log")) else ""
    return code, text, log, out


def test_pgo_recipe_stray_profraw(root):
    rc = load("pgo_recipe")
    prof = os.path.join(root, "prof")
    check(rc.stray_profraw(prof) == [], "stray: a missing folder has none")
    os.makedirs(prof)
    check(rc.stray_profraw(prof) == [], "stray: an empty folder has none")
    write(os.path.join(prof, "tag", "default_1_0.profraw"), b"moved")
    write(os.path.join(prof, "notes.profraw.txt"), b"not one")
    check(rc.stray_profraw(prof) == [], f"stray: files moved into a script's folder are not stray: {rc.stray_profraw(prof)}")
    write(os.path.join(prof, "default_2_0.profraw"), b"left")
    check(rc.stray_profraw(prof) == ["default_2_0.profraw"], f"stray: a .profraw in the folder itself is: {rc.stray_profraw(prof)}")
    code, text, log, out = recipe_cli(root, "audio_mute = true\n", stray=True)
    last = log.strip().split("\n")[-1] if log.strip() else ""
    check(code == 1 and "recipe stopped:" in last and "left.profraw" in last, f"recipe with a stray .profraw: stopped before anything: exit {code}\n{log}\n{text}")
    check(sorted(os.listdir(out)) == ["prof", "recipe.log"], f"recipe with a stray .profraw: nothing else written: {sorted(os.listdir(out))}")


def test_pgo_recipe_toml_unmuted_refused(root):
    rc = load("pgo_recipe")
    check(rc.toml_muted("a = 1\naudio_mute = true\n") and rc.toml_muted("audio_mute = true\r\n"), "toml: audio_mute = true is muted (LF and CRLF)")
    for text in ("audio_mute = false\n", "# audio_mute = true\n", "audio_mute = truer\n", "", "x_audio_mute = true\n"):
        check(not rc.toml_muted(text), f"toml: {text!r} is not muted")
    code, text, log, out = recipe_cli(root, "audio_mute = false\n")
    last = log.strip().split("\n")[-1] if log.strip() else ""
    check(code == 1 and "recipe stopped:" in last and "audio_mute = true" in last, f"recipe, unmuted toml: stopped: exit {code}\n{log}\n{text}")
    check(re.match(r"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d ", last) is not None, f"recipe.log lines carry their time: {last!r}")
    check(sorted(os.listdir(out)) == ["recipe.log"], f"recipe, unmuted toml: nothing else written: {sorted(os.listdir(out))}")


def test_pgo_recipe_reused_out(root):
    """M7a: preflight refuses an --out folder an earlier recipe used: runs/ exists, or a .profraw anywhere under prof/."""
    rc = load("pgo_recipe")
    out = os.path.join(root, "o")
    check(rc.reused_out(out) is None, "reused out: a missing folder is fresh")
    write(os.path.join(out, "prof", "notes.txt"), b"x")
    write(os.path.join(out, "prof", "tag", "readme.txt"), b"x")
    check(rc.reused_out(out) is None, f"reused out: prof/ without .profraw is fresh: {rc.reused_out(out)}")
    write(os.path.join(out, "prof", "tag", "default_1_0.profraw"), b"old")
    why = rc.reused_out(out) or ""
    check("default_1_0.profraw" in why and os.path.join("prof", "tag") in why, f"reused out: a .profraw in prof/tag/ is named: {why!r}")
    shutil.rmtree(os.path.join(out, "prof"))
    os.makedirs(os.path.join(out, "runs"))
    why = rc.reused_out(out) or ""
    check(os.path.join(out, "runs") in why, f"reused out: an existing runs/ is named: {why!r}")
    # through the CLI: stopped before anything else, the reason in recipe.log's last line
    os.makedirs(os.path.join(root, "out", "runs"))
    code, text, log, out2 = recipe_cli(root, "audio_mute = true\n")
    last = log.strip().split("\n")[-1] if log.strip() else ""
    check(code == 1 and "recipe stopped:" in last and os.path.join(out2, "runs") in last, f"recipe with an existing runs/: stopped naming it: exit {code}\n{log}\n{text}")
    check(sorted(os.listdir(out2)) == ["recipe.log", "runs"], f"recipe with an existing runs/: nothing else written: {sorted(os.listdir(out2))}")


def test_pgo_recipe_snapshot_games(root):
    """M7b: after a timeout only games started from the instrumented snapshot are killed, never another session's."""
    rc = load("pgo_recipe")
    snap = os.path.join(root, "wt", "out", "build", "win-amd64-release", "np_bin", "pgI")
    text = ("101|" + os.path.join(snap, "dead_or_alive_4.exe") + "\r\n"
            "102|" + os.path.join(root, "wt-lp", "out", "np_bin", "lp-rc1", "dead_or_alive_4.exe") + "\r\n"
            "103|\r\n"
            "\r\n"
            "104|" + os.path.join(snap + "2", "dead_or_alive_4.exe") + "\n"
            "105|" + snap.upper().replace(os.sep, "/") + "/DEAD_OR_ALIVE_4.EXE\n"
            "106|" + os.path.join(snap, "TracyClient.exe") + "\n"
            "107|" + os.path.join(snap, "sub", "dead_or_alive_4.exe") + "\n")
    procs = rc.parse_procs(text)
    check(procs[:3] == [(101, os.path.join(snap, "dead_or_alive_4.exe")),
                        (102, os.path.join(root, "wt-lp", "out", "np_bin", "lp-rc1", "dead_or_alive_4.exe")), (103, None)]
          and len(procs) == 7, f"parse_procs: pid and image path per line, None for no path, blank lines skipped: {procs}")
    pids = rc.games_in_snapshot(procs, snap)
    check(pids == [101, 105, 107], f"games in the snapshot: 101, 105 (case, slashes) and 107 (a subfolder); never 102 (another worktree), 103 (no path), 104 (a sibling folder), 106 (not the game): {pids}")
    check(rc.games_in_snapshot([(102, procs[1][1])], snap) == [], "games in the snapshot: a game outside it alone: none")


def test_pgo_recipe_timeout_kills_tree(root):
    """M7b: a run past its timeout has its whole process tree killed (taskkill /T /F), the child included."""
    rc = load("pgo_recipe")
    out = os.path.join(root, "out")
    os.makedirs(out)  # the recipe's first log line makes it before any run
    pidfile = os.path.join(root, "child.pid")
    child = os.path.join(root, "child.py")
    with open(child, "w", encoding="ascii", newline="\n") as f:
        f.write("import os, sys, time\nopen(sys.argv[1], 'w').write(str(os.getpid()))\ntime.sleep(120)\n")
    parent = os.path.join(root, "parent.py")
    with open(parent, "w", encoding="ascii", newline="\n") as f:
        f.write("import subprocess, sys\nsubprocess.run([sys.executable, '-I', sys.argv[1], sys.argv[2]])\n")
    r = rc.Recipe(rc.argparse.Namespace(out=out, worktree=root, sdk=root, tag_prefix="t"))
    start = time.monotonic()
    code = r.to_log("slow.log", [sys.executable, "-I", parent, child, pidfile], timeout=4)
    took = time.monotonic() - start
    check(code == "timeout" and took < 90, f"to_log past its timeout: 'timeout' soon after: {code!r} after {took:.0f} s")
    log = read(r.log_path).decode("utf-8") if os.path.isfile(r.log_path) else ""
    check("taskkill /T /F" in log, f"recipe.log names the tree kill:\n{log}")
    pid = read(pidfile).decode("ascii").strip() if os.path.isfile(pidfile) else ""
    alive = True
    for _ in range(20):
        t = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/NH"], capture_output=True, text=True, errors="replace", timeout=60)
        alive = bool(pid) and pid in t.stdout.split()
        if not alive:
            break
        time.sleep(0.5)
    check(pid.isdigit() and not alive, f"the child of the timed-out run (pid {pid!r}) is gone")
    if pid.isdigit() and alive:
        subprocess.run(["taskkill", "/PID", pid, "/F"], capture_output=True, timeout=60)


def test_pgo_recipe_configure_off(root):
    """M7c: the recipe ends, after the instrumented build ran, with a DOA4_PGO=off configure; its exit goes into
    recipe.log, before the last line, and a failed one does not touch pgo/."""
    rc = load("pgo_recipe")
    wt = os.path.join(root, "wt")
    write(os.path.join(wt, "pgo", "doa4.profdata"), PROFILE_BYTES)
    write(os.path.join(wt, "pgo", "source.txt"), b"game=x\n")

    def stub(code):
        write(os.path.join(wt, "tools", "np_build.bat"),
              f"@echo off\r\necho stub %1 DOA4_PGO=%DOA4_PGO% DOA4_SDK=%DOA4_SDK%\r\nexit /b {code}\r\n".encode("ascii"))

    def recipe(name, instrumented):
        out = os.path.join(root, name)
        r = rc.Recipe(rc.argparse.Namespace(out=out, worktree=wt, sdk=os.path.join(root, "sdk"), tag_prefix="t"))
        r.instrumented = instrumented
        r.log("recipe start: test")  # as main() does first, which makes the folder
        return r, out

    def log_lines(r):
        return read(r.log_path).decode("utf-8").strip().split("\n") if os.path.isfile(r.log_path) else []

    stub(3)
    r, out = recipe("o1", True)
    r.end(None)
    lines = log_lines(r)
    cfg = read(os.path.join(out, "configure_off.log")).decode("utf-8", "replace") if os.path.isfile(os.path.join(out, "configure_off.log")) else ""
    check("stub configure DOA4_PGO=off" in cfg and "exit 3" in cfg, f"configure off: np_build.bat configure with DOA4_PGO=off, logged with its exit:\n{cfg}")
    check(len(lines) >= 2 and "configure off: exit 3" in lines[-2] and lines[-1].endswith(" recipe done"),
          f"configure off failed: its exit in recipe.log, then 'recipe done': {lines}")
    check(read(os.path.join(wt, "pgo", "doa4.profdata")) == PROFILE_BYTES and read(os.path.join(wt, "pgo", "source.txt")) == b"game=x\n",
          "configure off failed: pgo/ is not undone")
    stub(0)
    r, out = recipe("o2", True)
    r.end("a reason")
    lines = log_lines(r)
    check(len(lines) >= 2 and "configure off: exit 0" in lines[-2] and lines[-1].endswith(" recipe stopped: a reason"),
          f"stopped after the build: configure off, then 'recipe stopped': {lines}")
    r, out = recipe("o3", False)
    r.end("before the build")
    lines = log_lines(r)
    check(not os.path.exists(os.path.join(out, "configure_off.log")) and not any("configure off" in l for l in lines)
          and lines[-1:] and lines[-1].endswith(" recipe stopped: before the build"), f"stopped before the build: no configure: {lines}")


def test_pgo_recipe_parallel_and_vsync(root):
    """Task 3: parallel uncapped training via LLVM_PROFILE_FILE, --vsync opt-out, sibling abort, and Linux mode."""
    rc = load("pgo_recipe")
    prof = os.path.join(root, "prof")
    pat = rc.profile_env(prof, "tag")
    check("\\" not in pat and pat.endswith("/tag/%p_%m.profraw"),
          f"profile_env: forward-slash per-script LLVM_PROFILE_FILE pattern: {pat!r}")
    args_fast = rc.train_args("tag", "C:/e/dead_or_alive_4.exe", "C:/ud", "C:/runs", prof, 900, "C:/cache", vsync=False)
    check("--arg=--headless=true" in args_fast and "--arg=--vsync=false" in args_fast
          and "DOA4_NP_FIX=all-audio" in args_fast
          and f"LLVM_PROFILE_FILE={pat}" in args_fast,
          f"train_args(vsync=False): passes headless, vsync=false, DOA4_NP_FIX=all-audio, and LLVM_PROFILE_FILE: {args_fast}")
    args_vs = rc.train_args("tag", "C:/e/dead_or_alive_4.exe", "C:/ud", "C:/runs", prof, 900, None, vsync=True)
    check("--arg=--headless=true" in args_vs and "--arg=--vsync=false" not in args_vs
          and "DOA4_NP_FIX=all-audio" not in args_vs
          and f"LLVM_PROFILE_FILE={pat}" in args_vs,
          f"train_args(vsync=True): omits --vsync=false and DOA4_NP_FIX=all-audio, keeps headless and LLVM_PROFILE_FILE: {args_vs}")
    # Parallel train() with a stub np_run.py that sleeps 1.5s per script -> 4 scripts in parallel finish well under 5.0s
    wt = os.path.join(root, "wt")
    stub_run = os.path.join(wt, "tools", "np_run.py")
    write(stub_run, (
        "import os, sys, time\n"
        "name = sys.argv[2]\n"
        "runs = sys.argv[sys.argv.index('--runs') + 1]\n"
        "env_args = [sys.argv[i + 1] for i, a in enumerate(sys.argv[:-1]) if a == '--env']\n"
        "lpf = next((e.split('=', 1)[1] for e in env_args if e.startswith('LLVM_PROFILE_FILE=')), '')\n"
        "out = os.path.join(runs, name, 'out')\n"
        "os.makedirs(out, exist_ok=True)\n"
        "time.sleep(1.5)\n"
        "pdir = os.path.dirname(lpf)\n"
        "os.makedirs(pdir, exist_ok=True)\n"
        "for i in range(3):\n"
        "    open(os.path.join(pdir, f'p_{i}.profraw'), 'wb').write(b'raw')\n"
        "open(os.path.join(out, 'run_result.txt'), 'w').write('status ok\\n')\n"
        "open(os.path.join(out, 'np_log.txt'), 'w').write('pgo dump: exe 0, dlls 2/2\\n')\n"
    ).encode("ascii"))
    out_ok = os.path.join(root, "out_ok")
    r = rc.Recipe(rc.argparse.Namespace(
        out=out_ok, worktree=wt, sdk=root, tag_prefix="t", toml="", userdata=os.path.join(root, "ud"),
        cache=None, timeout=60, llvm_bin=root, jobs=4, vsync=False, platform="windows",
        clang="clang-23", clangxx="clang++-23"))
    r.game_running = lambda: False
    t0 = time.monotonic()
    r.train(os.path.join(root, "snap", "dead_or_alive_4.exe"))
    took = time.monotonic() - t0
    check(took < 5.0, f"parallel train(jobs=4): 4x1.5s stubs ran concurrently in {took:.2f}s (<5.0s)")
    for s in rc.SCRIPTS:
        got = rc.stray_profraw(os.path.join(out_ok, "prof", s))
        check(len(got) == 3, f"parallel train: prof/{s} has 3 isolated .profraw files: {got}")
    # Failure in one script aborts siblings cleanly without hanging
    write(stub_run, (
        "import os, sys, time\n"
        "name = sys.argv[2]\n"
        "if name == 'train_tag':\n"
        "    sys.exit(2)\n"
        "time.sleep(30)\n"
    ).encode("ascii"))
    out_fail = os.path.join(root, "out_fail")
    r2 = rc.Recipe(rc.argparse.Namespace(
        out=out_fail, worktree=wt, sdk=root, tag_prefix="t", toml="", userdata=os.path.join(root, "ud"),
        cache=None, timeout=60, llvm_bin=root, jobs=4, vsync=False, platform="windows",
        clang="clang-23", clangxx="clang++-23"))
    r2.game_running = lambda: False
    t0 = time.monotonic()
    stopped_msg = None
    try:
        r2.train(os.path.join(root, "snap", "dead_or_alive_4.exe"))
    except rc.Stop as e:
        stopped_msg = str(e)
    took_fail = time.monotonic() - t0
    check(stopped_msg is not None and "tag" in stopped_msg and took_fail < 10.0,
          f"parallel train fail-fast: stopped on tag in {took_fail:.2f}s (killed 30s siblings): {stopped_msg!r}")
    # Linux output file targets
    r_lin = rc.Recipe(rc.argparse.Namespace(
        out=os.path.join(root, "out_lin"), worktree=wt, sdk=root, tag_prefix="t", toml="", userdata=root,
        cache=None, timeout=60, llvm_bin=root, jobs=4, vsync=False, platform="linux",
        clang="clang-23", clangxx="clang++-23"))
    check(r_lin.profile_dest_names() == ("doa4-linux.profdata", "source-linux.txt"),
          f"linux platform writes doa4-linux.profdata + source-linux.txt: {r_lin.profile_dest_names()}")
    check(r.profile_dest_names() == ("doa4.profdata", "source.txt"),
          f"windows platform writes doa4.profdata + source.txt: {r.profile_dest_names()}")
    # Linux gpu_driver default and ELF atexit .so profraw judge
    args_lin = rc.train_args("tag", "/e/dead_or_alive_4", "/ud", "/runs", prof, 900, None, vsync=False, gpu_driver="null")
    check("--arg=--gpu.driver=null" in args_lin, f"train_args(gpu_driver='null'): passes --arg=--gpu.driver=null: {args_lin}")
    ok_lin, why_lin = rc.judge_run(0, "status ok\n", "pgo dump: exe 0, dlls 0/0\n", 17, platform="linux")
    check(ok_lin is True, f"judge_run(linux): accepts dlls 0/0 when ELF .so destructors wrote >=16 profraws: {why_lin}")
    ok_lin1, why_lin1 = rc.judge_run(0, "status ok\n", "pgo dump: exe 0, dlls 0/0\n", 1, platform="linux")
    check(ok_lin1 is False and "profraw" in why_lin1, f"judge_run(linux): refuses dlls 0/0 with only 1 profraw: {ok_lin1} {why_lin1}")
    ok_lin_partial, why_lin_partial = rc.judge_run(0, "status ok\n", "pgo dump: exe 0, dlls 0/0\n", 3, platform="linux")
    check(ok_lin_partial is False and "profraw" in why_lin_partial,
          f"judge_run(linux): refuses partial watchdog dump (only 3 profraws): {ok_lin_partial} {why_lin_partial}")
    ok_win, _ = rc.judge_run(0, "status ok\n", "pgo dump: exe 0, dlls 0/0\n", 17, platform="windows")
    check(ok_win is False, "judge_run(windows): still refuses dlls 0/0")
    # Important #1: abort set before to_log() prevents leaking a long-running child, and _kill_proc_tree skips reaped procs
    r_ab = rc.Recipe(rc.argparse.Namespace(
        out=os.path.join(root, "out_abort"), worktree=wt, sdk=root, tag_prefix="t", toml="", userdata=root,
        cache=None, timeout=60, llvm_bin=root, jobs=4, vsync=False, platform="windows",
        clang="clang-23", clangxx="clang++-23"))
    r_ab._abort.set()
    t0 = time.monotonic()
    ab_code = r_ab.to_log("aborted.log", [sys.executable, "-c", "import time; time.sleep(6)"], timeout=60)
    check(ab_code != 0 and (time.monotonic() - t0) < 3.0,
          f"to_log when _abort already set: terminates immediately instead of sleeping 6s (code={ab_code})")
    done_p = subprocess.Popen([sys.executable, "-c", "pass"])
    done_p.wait()
    check("already exited" in r_ab._kill_proc_tree(done_p),
          f"_kill_proc_tree on reaped process is a safe no-op: {r_ab._kill_proc_tree(done_p)!r}")
    # Important #2: games_in_snapshot resolves symlinks (os.path.realpath) and np_run forwards SIGTERM to child group
    pgo_src = read(PGO_RECIPE).decode("utf-8")
    check("os.path.realpath(snapshot)" in pgo_src, "games_in_snapshot uses os.path.realpath(snapshot) for Linux /proc symlinks")
    nr_src = read(os.path.join(REPO, "tools", "np_run.py")).decode("utf-8")
    check("signal.SIGTERM" in nr_src, "np_run.py handles SIGTERM on POSIX to kill its detached child process group")


def test_ci_scoped_release_defines_and_parallel_rollback_patch(root):
    """Project 2 Task 1: scope DOA4_RELEASE_* defines to the 5 reading TUs and parallelize rollback_patch.py."""
    cm = read(os.path.join(REPO, "CMakeLists.txt")).decode("utf-8")
    # DOA4_RELEASE_PORT_COMMIT must NOT be broadcast to all 266 dead_or_alive_4_common TUs
    m_common = re.search(r"target_compile_definitions\s*\(\s*dead_or_alive_4_common\b[^)]*DOA4_RELEASE_PORT_COMMIT", cm, re.S)
    m_loop = re.search(r"foreach\s*\(\s*\w+\s+dead_or_alive_4\s+dead_or_alive_4_common\s*\)\s*target_compile_definitions[^)]*DOA4_RELEASE_PORT_COMMIT", cm, re.S)
    check(m_common is None and m_loop is None,
          "CMakeLists.txt: DOA4_RELEASE_PORT_COMMIT is NOT applied globally to all dead_or_alive_4_common TUs")
    check("set_source_files_properties(" in cm and "src/doa4_doa2u_importer_game.cpp" in cm
          and "src/doa4_menu.cpp" in cm and "src/doa4_updater.cpp" in cm and "src/net/np_session.cpp" in cm,
          "CMakeLists.txt: DOA4_RELEASE_* defines scoped via set_source_files_properties to the 4 host TUs")
    # rollback_patch.py: patch_recomp supports jobs= and serial vs parallel are byte-identical
    import inspect
    rp = load("rollback_patch")
    sig = inspect.signature(rp.patch_recomp)
    check("jobs" in sig.parameters, f"rollback_patch.patch_recomp accepts jobs parameter: {sig}")
    if "jobs" in sig.parameters:
        sample = (
            b"DEFINE_REX_FUNC(sub_82000000) {\n"
            b"\tPPCRegister r3{};\n"
            b"\t__imp__sub_82000004(ctx, base);\n"
            b"\tsub_82000008(ctx, base);\n"
            b"\tREX_STORE_U32(ea, r3.u32);\n"
            b"}\n"
        )
        names = [f"dead_or_alive_4_recomp.{i}.cpp" for i in range(12)]
        data = {n: sample for n in names}
        expect = {k: 0 for k in rp.SCALAR_ROWS + ["REX_RAW_ADDR( lines"] + [c[0] for c in rp.CLASSES]}
        expect["recomp files"] = len(names)
        expect["REX_STORE_U32("] = len(names)
        new1, cnt1 = rp.patch_recomp(names, data, expect, hooked_subs=set(), jobs=1)
        new2, cnt2 = rp.patch_recomp(names, data, expect, hooked_subs=set(), jobs=2)
        check(new1 == new2 and cnt1 == cnt2,
              f"rollback_patch.patch_recomp: jobs=1 and jobs=2 produce byte-identical outputs and counts: {cnt1} vs {cnt2}")
        check(all(b"__imp__sub_82000008" in new2[n] for n in names),
              "rollback_patch.patch_recomp(jobs=2): devirtualized unhooked call in all files")
        # Important #3: exercise real CLI ProcessPoolExecutor (Windows spawn pickling under python -I)
        cli_gen = os.path.join(root, "cli_gen")
        os.makedirs(cli_gen)
        for n in names:
            write(os.path.join(cli_gen, n), sample)
        write(os.path.join(cli_gen, rp.HEADER), read(os.path.join(REPO, "generated", "default", rp.HEADER)))
        for o in rp.OTHERS:
            write(os.path.join(cli_gen, o), b"// stub\n")
        exp_json = os.path.join(root, "expect.json")
        write(exp_json, json.dumps(expect).encode("ascii"))
        o1, o2 = os.path.join(root, "cli_out1"), os.path.join(root, "cli_out2")
        env_base = dict(os.environ, ROLLBACK_PATCH_EXPECT=exp_json)
        p1 = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "rollback_patch.py"), cli_gen, o1],
                            env=dict(env_base, ROLLBACK_PATCH_JOBS="1"), capture_output=True, text=True, timeout=60)
        p2 = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "rollback_patch.py"), cli_gen, o2],
                            env=dict(env_base, ROLLBACK_PATCH_JOBS="2"), capture_output=True, text=True, timeout=60)
        check(p1.returncode == 0 and p2.returncode == 0
              and all(read(os.path.join(o1, n)) == read(os.path.join(o2, n)) for n in names),
              f"rollback_patch CLI python -I spawn jobs=1 vs jobs=2 byte-identical: rc1={p1.returncode} rc2={p2.returncode}\n{p2.stdout}{p2.stderr}")


def test_host_tests_shard_and_lld(root):
    """Project 2 Task 2: run_host_tests.py --shard K/N, --lld (_CL_), and run_afs_overlay_test.bat DOA4_VSDEVCMD."""
    rh = load("run_host_tests")
    all_names = [f"t{i:02d}" for i in range(18)] + ["np_online", "suitconv_job", "doa2u_runtime", "rp_meet"]
    parts = [rh.select_shard(all_names, f"{k}/6") for k in range(1, 7)]
    flat = [n for p in parts for n in p]
    check(sorted(flat) == sorted(all_names) and len(flat) == len(all_names),
          f"select_shard(1..6/6): exact disjoint partition of all {len(all_names)} runners: {parts}")
    # SLOW_FIRST runners are distributed across distinct shards rather than bunched into shard 1
    slow_shards = {i for i, p in enumerate(parts) if any(s in p for s in ("np_online", "suitconv_job", "doa2u_runtime"))}
    check(len(slow_shards) == 3, f"select_shard distributes SLOW_FIRST across shards: {slow_shards}")
    for bad in ("0/6", "7/6", "1/0", "bad", "1/2/3"):
        try:
            rh.select_shard(all_names, bad)
            got = "accepted"
        except ValueError:
            got = "ValueError"
        check(got == "ValueError", f"select_shard rejects invalid spec {bad!r}: {got}")
    # CLI --shard and --lld on synthetic runners
    tdir = os.path.join(root, "runners")
    os.makedirs(tdir)
    for n in ("alpha", "beta", "gamma", "delta"):
        write(os.path.join(tdir, f"run_{n}_test.bat"), (
            f"@echo off\r\n"
            f"echo CL=%_CL_%\r\n"
            f"echo PASSED: 1 checks, 0 failures\r\n"
        ).encode("ascii"))
    code, out = run(os.path.join(TOOLS, "run_host_tests.py"), "--dir", tdir, "--shard", "1/2", "--lld")
    check(code == 0 and "run_host_tests: 2 runners: 2 passed, 0 failed, 0 did not run" in out,
          f"run_host_tests --shard 1/2 --lld: runs 2 of 4 runners and passes: rc={code}\n{out}")
    code_bad, _ = run(os.path.join(TOOLS, "run_host_tests.py"), "--dir", tdir, "--shard", "0/2")
    check(code_bad == 1, f"run_host_tests --shard 0/2: exits 1: {code_bad}")
    # Verify --lld sets -fuse-ld=lld and -Qunused-arguments in child _CL_
    probe_dir = os.path.join(root, "probe_lld")
    os.makedirs(probe_dir)
    out_file = os.path.join(root, "cl_env.txt")
    write(os.path.join(probe_dir, "run_clprobe_test.bat"), (
        f"@echo off\r\n"
        f'echo %_CL_%>"%OUT_FILE%"\r\n'
        f"echo PASSED: 1 checks, 0 failures\r\n"
    ).replace("%OUT_FILE%", out_file).encode("ascii"))
    code_lld, out_lld = run(os.path.join(TOOLS, "run_host_tests.py"), "--dir", probe_dir, "--lld")
    cl_val = read(out_file).decode("utf-8", "replace").strip() if os.path.isfile(out_file) else ""
    check(code_lld == 0 and "-fuse-ld=lld" in cl_val and "-Qunused-arguments" in cl_val,
          f"run_host_tests --lld injects -fuse-ld=lld -Qunused-arguments into _CL_: rc={code_lld} cl={cl_val!r}\n{out_lld}")
    # run_afs_overlay_test.bat respects DOA4_VSDEVCMD
    afs_bat = read(os.path.join(HOST, "run_afs_overlay_test.bat")).decode("ascii", "replace")
    check("if not defined DOA4_VSDEVCMD" in afs_bat and 'call "%DOA4_VSDEVCMD%"' in afs_bat,
          f"run_afs_overlay_test.bat respects DOA4_VSDEVCMD:\n{afs_bat[:300]}")


def test_np_tools_parallel_jobs(root):
    """Project 2 Task 3: NP_TOOLS_JOBS process-isolated sub-sharding in tests/tools/test_np_tools.py."""
    np_test = os.path.join(REPO, "tests", "tools", "test_np_tools.py")
    base_env = {k: v for k, v in os.environ.items() if not k.startswith("NP_TOOLS_")}
    base_env["NP_TOOLS_ONLY"] = "rpo_server_set_"

    def run_np(extra):
        env = dict(base_env, **extra)
        p = subprocess.run([sys.executable, "-I", np_test], capture_output=True, text=True, env=env, timeout=120)
        return p.returncode, p.stdout + p.stderr

    rc1, out1 = run_np({"NP_TOOLS_JOBS": "1"})
    m1 = re.search(r"(\d+) checks, (\d+) failures", out1)
    check(rc1 == 0 and m1 is not None and int(m1.group(1)) > 0 and int(m1.group(2)) == 0,
          f"test_np_tools NP_TOOLS_JOBS=1 baseline: rc={rc1}\n{out1}")
    rc2, out2 = run_np({"NP_TOOLS_JOBS": "2"})
    m2 = re.search(r"(\d+) checks, (\d+) failures", out2)
    check(rc2 == 0 and m2 is not None and m1 is not None
          and int(m2.group(1)) == int(m1.group(1)) and int(m2.group(2)) == 0
          and "NP_TOOLS_JOBS=2" in out2,
          f"test_np_tools NP_TOOLS_JOBS=2 matches exact check count and announces parallel workers: rc={rc2}\n{out2}")
    for bad in ("0", "abc", "-1"):
        rcb, outb = run_np({"NP_TOOLS_JOBS": bad})
        check(rcb == 1 and "invalid NP_TOOLS_JOBS" in outb,
              f"test_np_tools rejects invalid NP_TOOLS_JOBS={bad!r}: rc={rcb}\n{outb}")


def test_netplay_release_ci_speedups(root):
    """Project 2 Task 4: caching, dead_or_alive_4_common full-core build, sharded tests, and USE_SELF_HOSTED_BUILD."""
    t = workflow_text()
    check("actions/cache@v4" in t, "netplay-release: uses actions/cache@v4")
    for needle in ("llvm-23.1.4-win-x64", "netplay_sdk.txt", "ccache", "lto_cache"):
        check(needle in t, f"netplay-release: caches/configures {needle}")
    check("USE_SELF_HOSTED_BUILD" in t and "windows-2025-vs2026" in t and "ubuntu-22.04" in t,
          "netplay-release: supports opt-in USE_SELF_HOSTED_BUILD defaulting to GitHub-hosted runners")
    # Both build and build-linux compile dead_or_alive_4_common at full runner cores before dead_or_alive_4
    m_win = re.search(r"(?ms)^  build:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    m_lin = re.search(r"(?ms)^  build-linux:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    m_ht = re.search(r"(?ms)^  host-tests:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    m_np = re.search(r"(?ms)^  netplay-tool-tests:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    wj = m_win.group(1) if m_win else ""
    lj = m_lin.group(1) if m_lin else ""
    htj = m_ht.group(1) if m_ht else ""
    npj = m_np.group(1) if m_np else ""
    check("--target dead_or_alive_4_common" in wj and wj.index("--target dead_or_alive_4_common") < wj.index("--target dead_or_alive_4 "),
          "netplay-release build: compiles dead_or_alive_4_common at full cores before dead_or_alive_4")
    check("--target dead_or_alive_4_common" in lj and lj.index("--target dead_or_alive_4_common") < lj.index("--target dead_or_alive_4 "),
          "netplay-release build-linux: compiles dead_or_alive_4_common at full cores before dead_or_alive_4")
    check("shard: [1, 2, 3, 4, 5, 6]" in htj and "--shard ${{ matrix.shard }}/6" in htj and "--lld" in htj,
          "netplay-release host-tests: 6 parallel shards with --lld")
    check("shard: [1, 2, 3, 4]" in npj and "NP_TOOLS_JOBS=1" in npj and "NP_TOOLS_SHARD=${{ matrix.shard }}/4" in npj,
          "netplay-release netplay-tool-tests: 4 shards with NP_TOOLS_JOBS=1")
    doc_path = os.path.join(REPO, "docs", "SELF_HOSTED_RUNNER.md")
    doc = read(doc_path).decode("utf-8") if os.path.isfile(doc_path) else ""
    check(bool(doc) and "USE_SELF_HOSTED_BUILD" in doc and "22.04" in doc and "2.35" in doc,
          "docs/SELF_HOSTED_RUNNER.md documents USE_SELF_HOSTED_BUILD and Ubuntu 22.04 GLIBC <= 2.35 container")
    # Critical #1: self-hosted builds clean staging / staging-linux before staging
    check("Remove-Item -Recurse -Force staging" in wj and "rm -rf staging-linux" in lj,
          "netplay-release: clears staging / staging-linux before release_stage on persistent self-hosted workspaces")
    # Critical #2: Linux Docker runner doc chowns /var/cache/doa4-ci to runner
    check("chown -R runner:runner /var/cache/doa4-ci" in doc,
          "docs/SELF_HOSTED_RUNNER.md chowns /var/cache/doa4-ci for runner user")
    # Important #1: self-hosted builds persist DOA4_LTO_CACHE_DIR outside cleaned checkout
    check("DOA4_LTO_CACHE_DIR" in wj and "DOA4_LTO_CACHE_DIR" in lj,
          "netplay-release: passes persistent DOA4_LTO_CACHE_DIR on self-hosted runners")
    # Important #2: ccache hashes PGO profdata via CCACHE_EXTRAFILES
    check("CCACHE_EXTRAFILES" in wj and "CCACHE_EXTRAFILES" in lj,
          "netplay-release: sets CCACHE_EXTRAFILES to PGO profdata in build and build-linux")
    # Important #4: persistent Windows rexglue-sdk resets/cleans replaced symlinks before checkout
    check("submodule foreach --recursive" in wj and "git -C rexglue-sdk reset --hard" in wj,
          "netplay-release build: resets/cleans persistent rexglue-sdk checkout before updating SDK commit")


# ---- the Linux job: run_host_tests_posix.py, tests/host/posix_manifest.txt, linux-build.yml -------------------------

RUN_POSIX = os.path.join(TOOLS, "run_host_tests_posix.py")
POSIX_MANIFEST = os.path.join(HOST, "posix_manifest.txt")
LINUX_WORKFLOW = os.path.join(REPO, ".github", "workflows", "linux-build.yml")
BACKSLASH = chr(92)
LEFT_OUT_STARTS = ("windows header: ", "needs the SDK: ", "needs game files: ", "other: ")
UPDATER_REFUSAL_FLAGS = ["-D_GLIBCXX_ASSERTIONS", "-D_CRT_SECURE_NO_WARNINGS", "-DDOA4_UPDATER_HOST_TEST", "-pthread"]  # the first 3 are the .bat's translated defines; the rest the POSIX-only flags


def rel_repo(path):
    """`path` as a repo-relative name with '/', or None when it lies outside the repo or holds an unexpanded variable."""
    if "%" in path or "!" in path:
        return None
    rel = os.path.relpath(os.path.normpath(path), REPO)
    return None if rel.startswith("..") or os.path.isabs(rel) else rel.replace(BACKSLASH, "/")


def bat_tokens(line):
    return re.findall(r'(?:[^\s"]+|"[^"]*")+', line)


def read_runner_bat(path):
    """How run_<name>_test.bat builds its test, by the three shapes the manifest's rules name:
    'a' one literal clang-cl line; 'b' the same line with flags, folders or its source list held in set variables (a
    `for ... do set SRCS=!SRCS! "%%f"` over a folder's *.cpp included); 'c' compile loops, separate object and link
    steps, or a Python step. shape None = the file fits none of them.
    Returns a dict: shape; sources (the .cpp files as repo-relative '/' names; for 'c' the test source its /Fe exe
    names, then every literal and loop-expanded .cpp of its compile lines); outside (.cpp tokens that are not repo
    files); options (the other tokens of the one /Fe line of 'a' and 'b', variables expanded); compile_lines (how many
    command lines call clang-cl); sdk (a line names %REXSDK_DIR%)."""
    import glob
    here = os.path.dirname(os.path.abspath(path)) + os.sep
    text = read(path).decode("utf-8", "replace").replace("\r\n", "\n")
    text = re.sub(r"\^[ \t]*\n[ \t]*", " ", text)
    lines = [l.strip() for l in text.split("\n")]
    lines = [l for l in lines if l and not re.match(r"(?i)(rem\b|::)", l)]
    var = {}

    def expand(s):
        s = s.replace("%~dp0", here)
        s = re.sub(r"!(\w+)!", lambda m: var.get(m.group(1).upper(), m.group(0)), s)
        return re.sub(r"%(\w+)%", lambda m: var.get(m.group(1).upper(), m.group(0)), s)

    def calls_compiler(l):
        return re.search(r"(?<![\w-])clang-cl(?![\w-])", l) is not None

    loops, compile_lines, block = [], [], None
    loop_compiles = python_step = helper_builds = 0
    for l in lines:
        m = re.fullmatch(r'(?i)(?:if not defined \w+ )?set "?(\w+)=(.*?)"?', l)
        if m:
            var[m.group(1).upper()] = expand(m.group(2))
            continue
        m = re.fullmatch(r'(?i)for %%(\w) in \("([^"]*\*[^"]*)"\) do set (\w+)=!(\w+)! "%%(\w)"', l)
        if m and m.group(3).upper() == m.group(4).upper() and m.group(1) == m.group(5):
            var[m.group(3).upper()] = " ".join(f'"{p}"' for p in sorted(glob.glob(expand(m.group(2)))))
            continue
        m = re.fullmatch(r'(?i)for %%(\w) in \(([^()"*]+)\) do (.+)', l)
        if m:
            body = [] if m.group(3) == "(" else [m.group(3)]
            loops.append((m.group(1), m.group(2).split(), body))
            block = body if m.group(3) == "(" else None
            loop_compiles += sum(1 for b in body if calls_compiler(b))
            continue
        if block is not None:
            if l == ")":
                block = None
            else:
                block.append(l)
                loop_compiles += 1 if calls_compiler(l) else 0
            continue
        if calls_compiler(l):
            compile_lines.append(l)
        elif re.match(r'(?i)call\s+"%~dp0build_\w+_host\.bat"', l):
            helper_builds += 1
        elif re.match(r"(?i)(py|python|python3)(\.exe)?\s", l):
            python_step += 1
    fe = [l for l in compile_lines if "/Fe" in l]
    link = any(t.rstrip('"').lower().endswith(".obj") and not t.startswith("/Fo")
               for l in compile_lines for t in bat_tokens(l))

    def cpps(l):
        return re.findall(r'"([^"]+\.cpp)"', expand(l))

    shape, raw, options = None, [], []
    if loop_compiles or link or python_step or helper_builds:
        shape = "c"
        exe = re.findall(r'/Fe"%OUT%\\(\w+)\.exe"', text)
        raw = [os.path.join(here, exe[0] + ".cpp")] if exe else []
        for l in compile_lines:
            raw += cpps(l)
        for v, items, body in loops:
            for b in body:
                if calls_compiler(b):
                    for item in items:
                        raw += cpps(b.replace("%%" + v, item))
    elif len(fe) == 1:
        bare = fe[0].replace("%~dp0", "").replace("%OUT%", "")
        shape = "b" if re.search(r"%\w+%|!\w+!", bare) else "a"
        raw = cpps(fe[0])
        options = [t for t in bat_tokens(expand(fe[0]))[1:] if not t.rstrip('"').lower().endswith(".cpp")]
    sources, outside = [], []
    for p in raw:
        rel = rel_repo(p)
        if rel is None:
            outside.append(p)
        elif rel not in sources:
            sources.append(rel)
    return {"shape": shape, "sources": sources, "outside": outside, "options": options,
            "compile_lines": len(compile_lines) + loop_compiles + helper_builds, "sdk": any("%rexsdk_dir%" in l.lower() for l in lines)}


def posix_flags(options):
    """The Linux line's flags for a runner's clang-cl options (the manifest's translation rule): each /D<X> is -D<X>,
    except /D_MSVC_STL_HARDENING=1 -> -D_GLIBCXX_ASSERTIONS and the Windows-only three, which are dropped; an include
    folder inside the repo is `-I <folder>`; /clang:<x> is <x>; -fsanitize=<x> and -fsanitize-trap=<x> pass through as
    they are (clang spells them the same on Linux; ruling P5-10), and no other -f option. Returns a dict: flags;
    outside (include folders that are not in the repo); fp (/fp: options); libs (Windows link libraries, dropped); std (a /std: other than c++latest);
    unknown (anything else)."""
    out = {"flags": [], "outside": [], "fp": [], "libs": [], "std": [], "unknown": []}
    i = 0
    while i < len(options):
        t = options[i]
        i += 1
        if t in ("/nologo", "/EHsc", "/O2", "/W4", "/std:c++latest") or t.startswith("/Fo") or t.startswith("/Fe"):
            continue
        if t.startswith("/std:"):
            out["std"].append(t)
        elif t == "/D_MSVC_STL_HARDENING=1":
            out["flags"].append("-D_GLIBCXX_ASSERTIONS")
        elif t.startswith("/D_WIN32_WINNT=") or t in ("/DWIN32_LEAN_AND_MEAN", "/DNOMINMAX"):
            continue
        elif t.startswith("/D"):
            out["flags"].append("-D" + t[2:])
        elif t.startswith("/I") or t == "-I":
            folder = t[2:] if t.startswith("/I") else (options[i] if i < len(options) else "")
            i += 0 if t.startswith("/I") else 1
            rel = rel_repo(folder.strip('"'))
            if rel is None:
                out["outside"].append(folder.strip('"'))
            else:
                out["flags"] += ["-I", rel]
        elif t.startswith("/clang:"):
            out["flags"].append(t[len("/clang:"):])
        elif t.startswith("-fsanitize="):
            out["flags"].append(t)
        elif t.startswith("-fsanitize-trap="):
            out["flags"].append(t)
        elif t.startswith("/fp:"):
            out["fp"].append(t)
        elif t.lower().endswith(".lib"):
            out["libs"].append(t)
        else:
            out["unknown"].append(t)
    return out


def include_dirs_of(flags):
    """The repo folders a run line's flags give with -I ({SDK} folders are not in the repo and are left out)."""
    return [flags[i + 1] for i, f in enumerate(flags[:-1]) if f == "-I" and "{SDK}" not in flags[i + 1]]


# The runner's WINDOWS_HEADERS, written out here: a name dropped from or added to the constant fails a check below.
WINDOWS_HEADERS_PIN = ("windows.h", "winsock2.h", "ws2tcpip.h", "winhttp.h", "bcrypt.h", "iphlpapi.h", "intrin.h", "process.h",
                       "psapi.h", "mmsystem.h", "shlobj.h", "shellapi.h", "shobjidl.h", "knownfolders.h", "objbase.h", "wincodec.h",
                       "winioctl.h", "wrl/client.h", "mstcpip.h", "wlanapi.h", "tlhelp32.h", "share.h", "io.h", "direct.h",
                       "conio.h")
# C and C++ standard headers that the sources include inside a Windows-only block (they are no Windows headers).
STANDARD_IN_WINDOWS_BLOCKS = ("cwchar",)


def left_out_reason(name, rp):
    """The reason the manifest's rules give run_<name>_test.bat for being left out, or None when they give it a run
    line. In the rules' order: a Windows header its sources reach outside a Windows-only block; a multi-step build;
    the SDK or a folder outside the repo named by the .bat; floating-point build options; a quoted include that is in
    no repo folder (updater_refusal's picosha2 is the one allowed)."""
    bat = read_runner_bat(os.path.join(HOST, f"run_{name}_test.bat"))
    if bat["shape"] is None:
        return "no rule: the .bat fits none of the three shapes"
    pf = posix_flags(bat["options"])
    dirs = include_dirs_of(pf["flags"])
    paths = [os.path.join(REPO, s) for s in bat["sources"]]
    hits = ([h for h in (rp.windows_reach(p, REPO) for p in paths) if h]
            or [h for h in (rp.windows_reach(p, REPO, dirs) for p in paths) if h])
    if hits:
        return "windows header: %s:%d %s" % hits[0]
    if bat["shape"] == "c":
        return f"other: multi-step build ({bat['compile_lines']} compile lines)"
    outside = bat["outside"] + pf["outside"]
    if bat["sdk"] or outside:
        what = (["%REXSDK_DIR%"] if bat["sdk"] else []) + [o if "%" in o else os.path.relpath(o, REPO).replace(BACKSLASH, "/")
                                                           for o in outside]
        return "needs the SDK: " + ", ".join(dict.fromkeys(what))
    if pf["fp"]:
        return f"other: floating-point build options ({' '.join(pf['fp'])})"
    unresolved = [u for p in paths for u in rp.unresolved_includes(p, REPO, dirs)]
    if unresolved:
        return "other: an include that is in no repo folder (%s:%d %s)" % unresolved[0]
    if pf["unknown"]:
        return f"no rule: clang-cl options {pf['unknown']}"
    return None


def real_manifest():
    rp = load("run_host_tests_posix")
    text = read(POSIX_MANIFEST).decode("utf-8") if os.path.isfile(POSIX_MANIFEST) else ""
    return (rp, text) + tuple(rp.parse_manifest(text))


def test_posix_manifest_covers_every_runner(root):
    rp, text, runs, left, errors = real_manifest()
    check(bool(text) and not errors, f"posix manifest: the real file parses with no error: {errors or 'no text'}")
    bats = {f[len("run_"):-len("_test.bat")] for f in os.listdir(HOST) if re.fullmatch(r"run_\w+_test\.bat", f)}
    check(len(bats) >= 30, f"posix manifest: the real runners are found: {len(bats)}")
    names = {n for n, _, _ in runs} | {n for n, _ in left}
    check(not (bats - names), f"posix manifest: every run_<name>_test.bat is on a line; missing: {sorted(bats - names)}")
    check(not (names - bats), f"posix manifest: every line names a run_<name>_test.bat; no runner for: {sorted(names - bats)}")
    by_name = {n: (s, f) for n, s, f in runs}
    check("updater_refusal" in by_name and "cpu_info" in by_name,
          f"posix manifest: updater_refusal and cpu_info are run lines: {sorted(by_name)}")
    check(by_name.get("updater_refusal", (None, None))[1] == UPDATER_REFUSAL_FLAGS,
          f"posix manifest: updater_refusal's flags are {UPDATER_REFUSAL_FLAGS}: {by_name.get('updater_refusal')}")
    missing = [f"{n}: {s}" for n, srcs, _ in runs for s in srcs if not os.path.isfile(os.path.join(REPO, s))]
    check(len(runs) >= 1 and not missing, f"posix manifest: at least one run line ({len(runs)}), every source a file: {missing}")
    odd = [f"{n}: {r}" for n, r in left if not r.startswith(LEFT_OUT_STARTS)]
    check(not odd, f"posix manifest: each left-out reason starts with one of {LEFT_OUT_STARTS}: {odd}")
    attrs = read(os.path.join(REPO, ".gitattributes")).decode("ascii").replace("\r\n", "\n").split("\n")
    want = [p + " text eol=lf" for p in (".github/workflows/linux-build.yml", "tools/run_host_tests_posix.py",
                                         "tests/host/posix_manifest.txt", "tests/host/posix_sdk_manifest.txt")]
    check(all(w in attrs for w in want), f".gitattributes: the four Linux job files are 'text eol=lf': {attrs}")


POSIX_SDK_MANIFEST = os.path.join(HOST, "posix_sdk_manifest.txt")
# The SDK's tests/host/run_<name>_test.bat files on ReXGlue v0.13.0 (`rx013-040-sdk`): the SDK list names each once.
# The Linux job compares the list with the SDK checkout itself (--check-names --repo); this copy is what the suite can
# see without an SDK.
SDK_HOST_RUNNERS = ("cp_discard", "cp_drain", "pad_calibration", "savestate_announce", "savestate_log",
                    "savestate_map", "savestate_observe", "savestate_threads", "savestate_view",
                    "submit_snapshot", "unlocked", "upload_segment")


def test_linux_sdk_list(root):
    # the SDK's host tests the Linux job runs: judged by their own summary line, listed in posix_sdk_manifest.txt
    rht = load("run_host_tests")
    ok = "submit_snapshot host test: 57 checks, 0 failures\n"
    bad = "submit_snapshot host test: 57 checks, 2 failures\n"
    got = rht.judge("submit_snapshot", ok, 0)
    check(got[:2] == ("passed", 57), f"sdk list: judge reads submit_snapshot's own summary line, 57 checks: {got}")
    got = rht.judge("submit_snapshot", bad, 1)
    check(got[0] == "FAILED", f"sdk list: submit_snapshot with 2 failures and exit 1 is FAILED: {got}")
    # the likeliest wrong pass pattern takes any failure count; exit 0 must not rescue a line that says 2 failures
    got = rht.judge("submit_snapshot", bad, 0)
    check(got[0] == "FAILED", f"sdk list: submit_snapshot with 2 failures is FAILED even at exit 0: {got}")
    # the entry is the one judge() uses for the name (the DEFAULT line is not submit_snapshot's) ...
    got = rht.judge("submit_snapshot", "PASSED: 57 checks, 0 failures\n", 0)
    check(got[0] == "did not run", f"sdk list: submit_snapshot is not judged by the DEFAULT line: {got}")
    # ... and a name without an entry still uses DEFAULT (a guard: true before and after the entry)
    got = (rht.judge("sdk_list_unlisted", "PASSED: 5 checks, 0 failures\n", 0), rht.judge("sdk_list_unlisted", ok, 0))
    check(got[0][:2] == ("passed", 5) and got[1][0] == "did not run",
          f"sdk list: a name without an entry is judged by DEFAULT, not by submit_snapshot's line: {got}")
    rp = load("run_host_tests_posix")
    raw = read(POSIX_SDK_MANIFEST) if os.path.isfile(POSIX_SDK_MANIFEST) else b""
    runs, left, errors = rp.parse_manifest(raw.decode("utf-8"))
    check(bool(raw) and not errors and b"\r" not in raw, f"sdk list: posix_sdk_manifest.txt is there, LF only, parses with no error: {errors}")
    want_run = [("cp_discard", ["tests/host/cp_discard_host_test.cpp"], ["-I", "include"]),
                ("cp_drain", ["tests/host/cp_drain_host_test.cpp"], ["-I", "include"]),
                ("pad_calibration", ["tests/host/pad_calibration_host_test.cpp"], ["-I", "include"]),
                ("submit_snapshot", ["tests/host/submit_snapshot_host_test.cpp", "src/gpu/submit_snapshot.cpp"],
                 ["-I", "include", "-DREX_SUBMIT_SNAPSHOT_HOST_TEST", "-pthread"]),
                ("unlocked", ["tests/host/unlocked_host_test.cpp"], ["-I", "include", "-ffp-contract=off"]),
                ("upload_segment", ["tests/host/upload_segment_host_test.cpp"], ["-I", "include", "-I", "src"])]
    check(runs == want_run, f"sdk list: run lines match cp_discard, cp_drain, pad_calibration, submit_snapshot, unlocked and upload_segment: {runs}")
    run_names = {r[0] for r in want_run}
    want_left = [(n, "Windows-only memory_win.cpp and VirtualProtect test harness") for n in SDK_HOST_RUNNERS if n not in run_names]
    check(len(left) == len(want_left) and sorted(left) == want_left,
          f"sdk list: left-out lines match other SDK runners: {left}")


def test_posix_manifest_parser(root):
    parse = load("run_host_tests_posix").parse_manifest

    def errors_name(errors, *needles):
        return len(errors) == 1 and all(n in errors[0] for n in needles)

    text = "# a comment\n\na | tests/host/a.cpp src/b.cpp | -DX=1 -I {SDK}/inc\nb | tests/host/b.cpp |\n!c | windows header: src/c.h:3 windows.h\n"
    want = ([("a", ["tests/host/a.cpp", "src/b.cpp"], ["-DX=1", "-I", "{SDK}/inc"]), ("b", ["tests/host/b.cpp"], [])],
            [("c", "windows header: src/c.h:3 windows.h")], [])
    got = parse(text)
    check(tuple(got) == want, f"parser: a comment, an empty line, a run line with flags, one with none, a left-out line: {got}")
    got = parse(text.replace("\n", "\r\n"))
    check(tuple(got) == want, f"parser: CRLF line ends give the same result as LF: {got}")
    runs, left, errors = parse("a | x.cpp |\nb | y.cpp |\na | z.cpp | -DZ\n")
    check(runs == [("a", ["x.cpp"], []), ("b", ["y.cpp"], [])] and left == [] and errors_name(errors, "line 3", "a", "line 1"),
          f"parser: a name on two run lines is an error naming it and both lines, and the first stays: {runs} {errors}")
    runs, left, errors = parse("a | x.cpp |\n!a | other: why\n")
    check(runs == [("a", ["x.cpp"], [])] and left == [] and errors_name(errors, "line 2", "a", "line 1"),
          f"parser: a name on a run line and a left-out line is an error: {runs} {left} {errors}")
    runs, left, errors = parse("!a | other: one\n\n!a | other: two\n")
    check(runs == [] and left == [("a", "other: one")] and errors_name(errors, "line 3", "a", "line 1"),
          f"parser: a name on two left-out lines is an error, and the first stays: {left} {errors}")
    for what, bad in (("a run line with one | only", "a | x.cpp\n"), ("an empty name", " | x.cpp |\n"),
                      ("an empty sources field", "a |  | -DX\n"), ("a left-out line with no reason", "!a\n"),
                      ("a left-out line with an empty reason", "!a |  \n"), ("a name that is not a word", "a-b | x.cpp |\n"),
                      ("a left-out line with no name", "! | other: why\n")):
        runs, left, errors = parse("ok | k.cpp |\n" + bad)
        check(runs == [("ok", ["k.cpp"], [])] and left == [] and errors_name(errors, "line 2"),
              f"parser: {what} is an error on its line and adds nothing: {runs} {left} {errors}")
    got = parse("a | x.cpp | -DX | -DY\n")
    check(tuple(got) == ([("a", ["x.cpp"], ["-DX", "|", "-DY"])], [], []), f"parser: a third | belongs to the flags: {got}")
    got = parse("!a | other: p | q\n")
    check(tuple(got) == ([], [("a", "other: p | q")], []), f"parser: a | inside a reason belongs to the reason: {got}")
    got = parse("")
    check(tuple(got) == ([], [], []), f"parser: an empty text is three empty lists: {got}")


def test_posix_flags_sanitize(root):
    # ruling P5-10 (match-wait Task 5): -fsanitize=<x> and -fsanitize-trap=<x> pass through verbatim, in their order
    # among the other flags (clang spells them the same on Linux); any other -f... option stays unknown
    pf = posix_flags(["/nologo", "/O2", "/D_MSVC_STL_HARDENING=1", "-fsanitize=undefined", "-fsanitize-trap=undefined",
                      "/DX=1"])
    check(pf["flags"] == ["-D_GLIBCXX_ASSERTIONS", "-fsanitize=undefined", "-fsanitize-trap=undefined", "-DX=1"] and
          pf["unknown"] == [], f"posix_flags: the two sanitizer flags pass through in order: {pf}")
    pf = posix_flags(["-fsanitize-trap=undefined", "-fsanitize=address"])
    check(pf["flags"] == ["-fsanitize-trap=undefined", "-fsanitize=address"] and pf["unknown"] == [],
          f"posix_flags: the trap flag before the sanitizer keeps its place: {pf}")
    pf = posix_flags(["-fsomething", "-fsanitize", "-fno-sanitize=undefined", "-fsanitize-recover=all"])
    check(pf["flags"] == [] and pf["unknown"] == ["-fsomething", "-fsanitize", "-fno-sanitize=undefined",
                                                  "-fsanitize-recover=all"],
          f"posix_flags: any other -f option stays unknown: {pf}")


def test_posix_manifest_windows_reach(root):
    rp = load("run_host_tests_posix")
    w = os.path.join(root, "walk")

    def src(rel, *lines):
        write(os.path.join(w, rel), ("\n".join(lines) + "\n").encode("ascii"))
        return os.path.join(w, rel)

    def reach(rel, *lines, dirs=()):
        return rp.windows_reach(src(rel, *lines), w, dirs)

    check("windows.h" in rp.WINDOWS_HEADERS and "winsock2.h" in rp.WINDOWS_HEADERS and "vector" not in rp.WINDOWS_HEADERS
          and "unistd.h" not in rp.WINDOWS_HEADERS, f"walk: WINDOWS_HEADERS names the Windows headers only: {sorted(rp.WINDOWS_HEADERS)}")
    got = reach("u1.cpp", "#include <vector>", "#include <windows.h>")
    check(got == ("u1.cpp", 2, "windows.h"), f"walk: an unguarded Windows header is reached, with its file and line: {got}")
    got = reach("u1b.cpp", "#include <vector>", "  #  include <Windows.h>  // the SDK's spelling")
    check(got == ("u1b.cpp", 2, "Windows.h"), f"walk: the header's name is compared without case, spaces allowed: {got}")
    got = reach("u0.cpp", "#include <vector>", "#include <unistd.h>", "// #include <windows.h>", "/* text", "#include <windows.h>", "*/")
    check(got is None, f"walk: a source with no Windows header outside a comment reaches none: {got}")
    src("a/one.h", '#include "two.h"')
    src("a/two.h", "#pragma once", "#include <string>", "#include <winsock2.h>")
    got = reach("u2.cpp", '#include "a/one.h"')
    check(got == ("a/two.h", 3, "winsock2.h"), f"walk: a Windows header two local includes away is reached where it sits: {got}")
    # where a quoted include is looked for: the including file's folder first, then the repo root, then src/
    src("sub/pick.h", "#include <vector>")
    src("pick.h", "#include <windows.h>")
    got = reach("sub/first.cpp", '#include "pick.h"')
    check(got is None, f"walk: the including file's folder comes before the repo root: {got}")
    src("rooted/x.h", "#include <io.h>")
    got = reach("sub/second.cpp", '#include "rooted/x.h"')
    check(got == ("rooted/x.h", 1, "io.h"), f"walk: an include not beside the file is found from the repo root: {got}")
    src("src/deep/s.h", "#include <winhttp.h>")
    got = reach("sub/third.cpp", '#include "deep/s.h"')
    check(got == ("src/deep/s.h", 1, "winhttp.h"), f"walk: then from src/: {got}")
    src("inc/lib/l.h", "#include <bcrypt.h>")
    got = reach("sub/fourth.cpp", '#include "lib/l.h"', dirs=("inc",))
    check(got == ("inc/lib/l.h", 1, "bcrypt.h"), f"walk: then from the run line's -I folders: {got}")
    check(rp.unresolved_includes(os.path.join(w, "sub/fourth.cpp"), w) == [("sub/fourth.cpp", 1, "lib/l.h")]
          and rp.windows_reach(os.path.join(w, "sub/fourth.cpp"), w) is None,
          "walk: without that folder the include is reported as unresolved (file, line, name), not followed")
    check(rp.unresolved_includes(os.path.join(w, "u2.cpp"), w) == [], "walk: a closure whose includes all resolve reports none unresolved")
    # guards
    got = reach("g1.cpp", "#ifdef _WIN32", "#include <windows.h>", "#endif")
    check(got is None, f"walk: inside #ifdef _WIN32 is guarded: {got}")
    got = reach("g2.cpp", "#if defined(_WIN32)  // Windows", "#include <windows.h>", "#endif")
    check(got is None, f"walk: inside #if defined(_WIN32) is guarded: {got}")
    got = reach("g3.cpp", "#ifndef _WIN32", "#include <unistd.h>", "#else", "#include <windows.h>", "#endif")
    check(got is None, f"walk: the #else of #ifndef _WIN32 is guarded: {got}")
    got = reach("g3b.cpp", "#if !defined(_WIN32)", "#include <unistd.h>", "#else", "#include <windows.h>", "#endif")
    check(got is None, f"walk: the #else of #if !defined(_WIN32) is guarded: {got}")
    got = reach("g3c.cpp", "#ifndef _WIN32", "#include <windows.h>", "#else", "#include <io.h>", "#endif")
    check(got == ("g3c.cpp", 2, "windows.h"), f"walk: the first branch of #ifndef _WIN32 is the non-Windows one: {got}")
    got = reach("g4.cpp", "#ifdef _WIN32", "#include <io.h>", "#else", "#include <windows.h>", "#endif")
    check(got == ("g4.cpp", 4, "windows.h"), f"walk: the #else of #ifdef _WIN32 is the non-Windows branch, unguarded: {got}")
    got = reach("g5.cpp", "#ifndef G5_H", "#define G5_H", "#ifdef _WIN32", "#include <io.h>", "#endif", "#include <windows.h>", "#endif")
    check(got == ("g5.cpp", 6, "windows.h"), f"walk: a guard closed before the include does not guard it: {got}")
    got = reach("g6.cpp", "#if defined(_WIN32) || defined(X)", "#include <windows.h>", "#endif")
    check(got == ("g6.cpp", 2, "windows.h"), f"walk: #if defined(_WIN32) || ... is not a Windows-only block: {got}")
    got = reach("g7.cpp", "#ifdef _WIN32", "#ifndef NOMINMAX", "#define NOMINMAX", "#endif", "#include <windows.h>", "#endif")
    check(got is None, f"walk: an unrelated #ifndef closed inside the _WIN32 block leaves the block open: {got}")
    got = reach("g7b.cpp", "#ifdef _WIN32", "#ifdef X", "#include <io.h>", "#else", "#include <windows.h>", "#endif", "#endif")
    check(got is None, f"walk: an unrelated #ifdef / #else inside the _WIN32 block stays guarded: {got}")
    src("winonly.h", "#include <windows.h>")
    got = reach("g8.cpp", "#ifdef _WIN32", '#include "winonly.h"', "#endif", "#include <vector>")
    check(got is None, f"walk: a quoted include inside a Windows-only block is not followed: {got}")
    got = reach("g8b.cpp", "#ifdef _WIN32", "#else", '#include "winonly.h"', "#endif")
    check(got == ("winonly.h", 1, "windows.h"), f"walk: the same include in the non-Windows branch is followed: {got}")
    got = reach("g9.cpp", "#if defined(__linux__)", "#include <unistd.h>", "#elif defined(_WIN32)", "#include <windows.h>", "#endif")
    check(got is None, f"walk: an #elif defined(_WIN32) branch is guarded: {got}")
    got = reach("g9b.cpp", "#ifdef _WIN32", "#include <io.h>", "#elif defined(__APPLE__)", "#include <windows.h>", "#endif")
    check(got == ("g9b.cpp", 4, "windows.h"), f"walk: an #elif after the _WIN32 branch is not Windows-only: {got}")
    got = reach("g9c.cpp", "#if defined(__linux__)", "#elif defined(_WIN32)", "#include <io.h>", "#else", "#include <windows.h>", "#endif")
    check(got == ("g9c.cpp", 5, "windows.h"), f"walk: the #else after an #elif chain is not Windows-only: {got}")
    got = reach("g10.cpp", "#ifdef _MSC_VER", "#include <intrin.h>", "#endif")
    check(got == ("g10.cpp", 2, "intrin.h"), f"walk: a guard the walk does not know (_MSC_VER) counts as unguarded: {got}")
    # an include cycle ends, and the walk goes on after it
    src("c1.h", '#include "c2.h"')
    src("c2.h", '#include "c1.h"')
    got = reach("cyc.cpp", '#include "c1.h"')
    check(got is None, f"walk: an include cycle ends: {got}")
    got = reach("cyc2.cpp", '#include "c1.h"', "#include <conio.h>")
    check(got == ("cyc2.cpp", 2, "conio.h"), f"walk: a header after an include cycle is still reached: {got}")
    # C++23's #elifdef / #elifndef, and text that only looks like a comment or a directive
    got = reach("e1.cpp", "#ifdef _WIN32", "#include <io.h>", "#elifndef FOO", "#include <windows.h>", "#endif")
    check(got == ("e1.cpp", 4, "windows.h"), f"walk: an #elifndef branch after #ifdef _WIN32 is not Windows-only: {got}")
    got = reach("e2.cpp", "#ifdef _WIN32", "#include <io.h>", "#elifdef __linux__", "#include <windows.h>", "#endif")
    check(got == ("e2.cpp", 4, "windows.h"), f"walk: an #elifdef branch after #ifdef _WIN32 is not Windows-only: {got}")
    got = reach("e3.cpp", "#ifdef __linux__", "#include <unistd.h>", "#elifdef _WIN32", "#include <windows.h>", "#endif")
    check(got is None, f"walk: an #elifdef _WIN32 branch is guarded: {got}")
    got = reach("s1.cpp", 'const char* a = "dir/*";', "#include <windows.h>", 'const char* b = "*/";')
    check(got == ("s1.cpp", 2, "windows.h"), f"walk: a /* inside a string opens no comment: {got}")
    got = reach("s2.cpp", "#ifdef _WIN32", 'const char* a = "dir/*";', "#endif", 'const char* b = "*/";', "#include <windows.h>")
    check(got == ("s2.cpp", 5, "windows.h"), f"walk: a /* inside a string does not hide the #endif after it: {got}")
    got = reach("s3.cpp", "// see a/* for the files", "#include <windows.h>", "int x; /* later */")
    check(got == ("s3.cpp", 2, "windows.h"), f"walk: a /* inside a // comment opens no comment: {got}")
    got = reach("r1.cpp", 'const char* t = R"(', "#ifdef _WIN32", ')";', "#include <windows.h>")
    check(got == ("r1.cpp", 4, "windows.h"), f"walk: a directive inside a raw string is text: {got}")
    got = reach("r2.cpp", 'const char* t = R"x(', "#include <windows.h>", ')" still inside', ')x";', "#include <vector>")
    check(got is None, f"walk: an #include inside a raw string is text: {got}")
    got = reach("r3.cpp", "int k = 1'000;", "#ifdef _WIN32", "#include <windows.h>", "#endif", "char c = '\"';", "#include <io.h>")
    check(got == ("r3.cpp", 6, "io.h"), f"walk: a digit separator and a quote in a character literal open nothing: {got}")
    # local_includes: one file's quoted includes outside a Windows-only block, which the walk follows
    found, missing = rp.local_includes(os.path.join(w, "sub/fourth.cpp"), w)
    check((found, missing) == ([], [(1, "lib/l.h")])
          and rp.local_includes(os.path.join(w, "u2.cpp"), w) == ([(1, "a/one.h", os.path.normpath(os.path.join(w, "a/one.h")))], [])
          and rp.local_includes(os.path.join(w, "g8.cpp"), w) == ([], []),
          f"walk: local_includes gives a file's resolved and unresolved quoted includes, none from a Windows-only block: {found} {missing}")
    # the second net: a call spelled the Microsoft way outside a Windows-only block
    m1 = src("m1.cpp", "#ifdef _WIN32", "#include <process.h>", "#endif", "#include <string>",  # costumes_host_test.cpp as it was
             'static std::string Name() { return "check_" + std::to_string(unsigned(_getpid())) + ".bin"; }')
    got = rp.msvc_calls(m1, w)
    check(got == [("m1.cpp", 5, "_getpid")], f"calls: _getpid() outside the block that includes <process.h> is found: {got}")
    m2 = src("m2.cpp", "#ifdef _WIN32", "int a = _getpid(); errno_t e = fopen_s(&f, n, m);", "#else",
             "int a = getpid(); x._flush(); ns::_init(); p->_go(); int _Big(); int size = sizeof(a_s);", "#endif",
             "// _getpid() in a comment", 'const char* t = "_getpid()"; /* fopen_s(a) */', 'const char* u = R"(', "_getpid()", ')";')
    got = rp.msvc_calls(m2, w)
    check(got == [], f"calls: none in a Windows-only block, a comment, a string, a member or a qualified name: {got}")
    src("mh.h", "inline int Open() { return fopen_s (0, 0, 0); }")
    got = rp.msvc_calls(src("m3.cpp", "#ifdef _WIN32", "#else", '#include "mh.h"', "#endif", "#define PID _getpid()"), w)
    check(got == [("mh.h", 1, "fopen_s"), ("m3.cpp", 5, "_getpid")], f"calls: found through a local include and in a #define: {got}")

    # the real tree
    _, text, runs, left, errors = real_manifest()
    check(len(runs) >= 1 and not errors, f"reach: the real manifest has run lines ({len(runs)}) and no error: {errors}")
    unresolved = set()
    for name, sources, flags in runs:
        dirs = include_dirs_of(flags)
        hits = [h for h in (rp.windows_reach(os.path.join(REPO, s), REPO, dirs) for s in sources) if h]
        check(not hits, f"reach: run line {name} reaches no Windows header outside a _WIN32 block: {hits}")
        calls = [c for s in sources for c in rp.msvc_calls(os.path.join(REPO, s), REPO, dirs)]
        check(not calls, f"calls: run line {name} makes no Microsoft-spelled call outside a _WIN32 block: {calls}")
        for s in sources:
            unresolved.update(rp.unresolved_includes(os.path.join(REPO, s), REPO, dirs))
        bat = read_runner_bat(os.path.join(HOST, f"run_{name}_test.bat"))
        want = posix_flags(bat["options"])["flags"] + (UPDATER_REFUSAL_FLAGS[3:] if name == "updater_refusal" else [])
        check(bat["shape"] in ("a", "b") and sources == bat["sources"] and flags == want and not bat["outside"],
              f"reach: run line {name} names its .bat's sources and translated flags: shape {bat['shape']}, "
              f"{sources} / {bat['sources']}, {flags} / {want}, outside {bat['outside']}")
    check(unresolved == set(),
          f"reach: the run lines have no unresolved quoted include: {sorted(unresolved)}")
    for name, reason in left:
        path = os.path.join(HOST, f"run_{name}_test.bat")
        bat = read_runner_bat(path) if os.path.isfile(path) else {"shape": None, "sources": []}
        check(bat["shape"] in ("a", "b", "c"), f"reach: run_{name}_test.bat fits one of the three shapes: {bat['shape']}")
        if reason.startswith("windows header: "):
            m = re.fullmatch(r"windows header: (\S+):(\d+) (\S+)", reason)
            hits = [h for h in (rp.windows_reach(os.path.join(REPO, s), REPO) for s in bat["sources"]) if h]
            check(bool(m) and bool(hits) and hits[0] == (m.group(1), int(m.group(2)), m.group(3)),
                  f"reach: left-out {name} names the walk's first Windows header {hits[:1]}: {reason!r}")
        elif reason.startswith("other: multi-step build"):
            check(bat["shape"] == "c" and reason == f"other: multi-step build ({bat['compile_lines']} compile lines)",
                  f"reach: left-out {name} is a multi-step runner with {bat.get('compile_lines')} compile lines: shape {bat['shape']}, {reason!r}")
    # every line is the one the rules give its runner: a left-out reason is the rules' own text, never an invented one
    for name, reason in left:
        want = left_out_reason(name, rp) if os.path.isfile(os.path.join(HOST, f"run_{name}_test.bat")) else "no runner"
        check(reason == want, f"rules: left-out {name} carries the reason the rules give ({want!r}): {reason!r}")
    wrong = [(name, left_out_reason(name, rp)) for name, _, _ in runs]
    check(bool(runs) and all(r is None for _, r in wrong), f"rules: no run line is a runner the rules leave out: {[w for w in wrong if w[1]]}")
    # WINDOWS_HEADERS: the pinned set; every header found inside a Windows-only block, over all the runners' closures,
    # is in it (or is a standard header); a left-out test that reaches one of them unguarded says so
    check(rp.WINDOWS_HEADERS == frozenset(WINDOWS_HEADERS_PIN), f"headers: WINDOWS_HEADERS is the pinned set: "
          f"{sorted(rp.WINDOWS_HEADERS ^ frozenset(WINDOWS_HEADERS_PIN))}")
    guarded, silent = set(), []
    reasons = dict(left)
    for bat_file in sorted(f for f in os.listdir(HOST) if re.fullmatch(r"run_\w+_test\.bat", f)):
        name = bat_file[len("run_"):-len("_test.bat")]
        bat = read_runner_bat(os.path.join(HOST, bat_file))
        dirs = include_dirs_of(posix_flags(bat["options"])["flags"])
        events = [e for s in bat["sources"] for e in rp.walk(os.path.join(REPO, s), REPO, dirs)]
        guarded.update(h.lower() for kind, _, _, h in events if kind == "guarded")
        open_windows = sorted({h.lower() for kind, _, _, h in events if kind == "angle"} & set(WINDOWS_HEADERS_PIN))
        if open_windows and not reasons.get(name, "").startswith("windows header: "):
            silent.append((name, open_windows))
    odd = guarded - set(WINDOWS_HEADERS_PIN) - set(STANDARD_IN_WINDOWS_BLOCKS)
    check(len(guarded) >= 8 and {"bcrypt.h", "mstcpip.h", "wlanapi.h"} <= guarded and not odd,
          f"headers: every header inside a Windows-only block is a known Windows header (or standard): unplaced {sorted(odd)}, seen {sorted(guarded)}")
    check(not silent, f"headers: a runner that reaches a Windows header unguarded is left out for it: {silent}")


FAKE_CXX = r'''"""A stand-in for the C++ compiler (the release-tools suite's): it checks the line it is given and writes a
"program" (a .bat that starts fakeprog.py on the first source) at the -o path. The first source says what it expects
(// argv: the tokens between -O2 and -o) and what its program does (// print:, // eprint:, // sleep:, // exit:)."""
import json
import os
import sys

here = os.path.dirname(os.path.abspath(__file__))
a = sys.argv[1:]
with open(os.path.join(here, "log.jsonl"), "a", encoding="utf-8") as f:
    f.write(json.dumps({"what": "compile", "argv": a, "cwd": os.getcwd(), "pid": os.getpid()}) + "\n")


def fail(why):
    print("fake compiler: " + why)
    sys.exit(9)


if a[:2] != ["-std=c++23", "-O2"] or a.count("-o") != 1 or a.index("-o") != len(a) - 2:
    fail("the line is not '-std=c++23 -O2 ... -o <program>': %r" % (a,))
middle, out = a[2:-2], a[-1]
sources = [t for t in middle if t.endswith(".cpp")]
if not sources or not all(os.path.isfile(s) for s in sources):
    fail("a source is not a file seen from the compiler's folder: %r" % (sources,))
lines = open(sources[0], encoding="utf-8").read().splitlines()
want = [json.loads(l[len("// argv: "):]) for l in lines if l.startswith("// argv: ")]
if len(want) != 1 or middle != want[0]:
    fail("flags and sources differ: got %r, the source says %r" % (middle, want))
if "// compile: fail" in lines:
    print("fixture.cpp:1:1: error: the fake compile failure")
    sys.exit(1)
if "// compile: sleep" in lines:  # a compiler that hangs
    import time
    time.sleep(60)
if "// compile: no program" in lines:  # a compiler that says 0 and writes nothing
    sys.exit(0)
with open(out, "w", encoding="ascii", newline="") as f:
    f.write("@echo off\r\n" + '"%s" -I "%s" "%s"\r\n' % (sys.executable, os.path.join(here, "fakeprog.py"),
                                                       os.path.abspath(sources[0])) + "exit /b %errorlevel%\r\n")
'''

FAKE_PROG = r'''"""The program the fake compiler's .bat starts: does what the fixture source's // lines say."""
import json
import os
import sys
import time

here = os.path.dirname(os.path.abspath(__file__))
lines = open(sys.argv[1], encoding="utf-8").read().splitlines()
try:
    given = sys.stdin.read()
except Exception as e:
    given = "stdin: %r" % (e,)
with open(os.path.join(here, "log.jsonl"), "a", encoding="utf-8") as f:
    f.write(json.dumps({"what": "program", "source": os.path.basename(sys.argv[1]), "cwd": os.getcwd(), "pid": os.getpid(),
                        "stdin": given}) + "\n")
code = 0
for l in lines:
    if l.startswith("// print: "):
        print(l[len("// print: "):], flush=True)
    elif l.startswith("// eprint: "):
        print(l[len("// eprint: "):], file=sys.stderr, flush=True)
    elif l.startswith("// sleep: "):
        time.sleep(float(l[len("// sleep: "):]))
    elif l.startswith("// exit: "):
        code = int(l[len("// exit: "):])
sys.exit(code)
'''


def posix_setup(root):
    """(repo, cxx, log): a stand-in repo folder, the fake compiler's .bat (a space in both paths) and its log."""
    tool = os.path.join(root, "fake cxx")
    write(os.path.join(tool, "fakecxx.py"), FAKE_CXX.encode("ascii"))
    write(os.path.join(tool, "fakeprog.py"), FAKE_PROG.encode("ascii"))
    cxx = os.path.join(tool, "fakecxx.bat")
    write(cxx, ("\r\n".join(["@echo off", f'"{sys.executable}" -I "%~dp0fakecxx.py" %*', "exit /b %errorlevel%"]) + "\r\n").encode("ascii"))
    repo = os.path.join(root, "the repo")
    os.makedirs(os.path.join(repo, "tests", "host"))
    return repo, cxx, os.path.join(tool, "log.jsonl")


def posix_source(repo, rel, argv, *lines):
    """A fixture source: `argv` = the words the fake compiler must get between -O2 and -o (a text, or a list when a
    word may hold a space); `lines` = what its program does."""
    import json
    argv = argv.split() if isinstance(argv, str) else list(argv)
    write(os.path.join(repo, rel), ("\n".join(["// argv: " + json.dumps(argv)] + ["// " + l for l in lines]) + "\n").encode("ascii"))


def posix_run(repo, cxx, log, manifest, *args, env=None, where=None):
    """Runs the POSIX runner on `manifest` (a text, written to the stand-in repo's own manifest path, or to `where` and
    given with --manifest) with the fake compiler; (exit code, output, the fake's records)."""
    import json
    path = where or os.path.join(repo, "tests", "host", "posix_manifest.txt")
    write(path, manifest.encode("utf-8"))
    if os.path.exists(log):
        os.remove(log)
    extra = ["--manifest", where] if where else []
    code, text = run(RUN_POSIX, "--repo", repo, "--cxx", cxx, "--exe-suffix", ".bat", *extra, *args, env=env)
    records = [json.loads(l) for l in read(log).decode("utf-8").splitlines()] if os.path.exists(log) else []
    return code, text, records


def last_line(text):
    lines = text.rstrip("\n").split("\n")
    return lines[-1] if lines else ""


def same_folder(a, b):
    return os.path.normcase(os.path.realpath(a)) == os.path.normcase(os.path.realpath(b))


def pid_alive(pid):
    p = subprocess.run(["tasklist", "/NH", "/FI", f"PID eq {pid}"], capture_output=True, text=True, errors="replace")
    return re.search(rf"\s{pid}\s", p.stdout) is not None


def test_posix_runner_verdicts(root):
    repo, cxx, log = posix_setup(root)
    passed = "print: PASSED: 3 checks, 0 failures"
    posix_source(repo, "tests/host/pass_host_test.cpp", "-DX=1 -I inc tests/host/pass_host_test.cpp src/extra.cpp", "print: working", passed)
    write(os.path.join(repo, "src", "extra.cpp"), b"// a second source\n")
    posix_source(repo, "tests/host/fail.cpp", "tests/host/fail.cpp", "print: FAILED: 3 checks, 1 failures", "exit: 1")
    posix_source(repo, "tests/host/nosum.cpp", "tests/host/nosum.cpp", "print: hello")
    posix_source(repo, "tests/host/nocomp.cpp", "tests/host/nocomp.cpp", "compile: fail")
    run_pass = "pass | tests/host/pass_host_test.cpp src/extra.cpp | -DX=1 -I inc\n"
    mixed = ("# the stand-in manifest\n" + run_pass + "fail | tests/host/fail.cpp |\nnosum | tests/host/nosum.cpp |\n"
             "nocomp | tests/host/nocomp.cpp |\n!gone | windows header: src/x.h:3 windows.h\n")
    code, text, rec = posix_run(repo, cxx, log, mixed)
    check(code == 1, f"posix runner, mixed manifest: exit 1: {code}\n{text}")
    check(line_for(text, "pass") == "pass: passed 3", f"posix runner: 'pass: passed 3': {line_for(text, 'pass')!r}\n{text}")
    check(line_for(text, "fail") == "fail: FAILED (FAILED: 3 checks, 1 failures; exit 1)", f"posix runner: the FAILED line: {line_for(text, 'fail')!r}\n{text}")
    check(line_for(text, "nosum") == "nosum: did not run (no summary line; exit 0)", f"posix runner: no summary line: {line_for(text, 'nosum')!r}\n{text}")
    check(line_for(text, "nocomp") == "nocomp: did not run (compile failed; exit 1)", f"posix runner: a compile failure: {line_for(text, 'nocomp')!r}\n{text}")
    check("left out: gone (windows header: src/x.h:3 windows.h)" in text.split("\n"), f"posix runner: the left-out line\n{text}")
    check(last_line(text) == "posix host tests: 3 ran, 1 passed, 1 left out, manifest 4", f"posix runner: the last line: {last_line(text)!r}\n{text}")
    after_fail = text.split(line_for(text, "fail") or "\0", 1)[-1].split("\n")
    check("    | FAILED: 3 checks, 1 failures" in after_fail, f"posix runner: a failed test's output follows its line\n{text}")
    after_nocomp = text.split(line_for(text, "nocomp") or "\0", 1)[-1].split("\n")
    check("    | fixture.cpp:1:1: error: the fake compile failure" in after_nocomp, f"posix runner: the compiler's output follows a compile failure\n{text}")
    compiles = [r for r in rec if r["what"] == "compile"]
    programs = [r for r in rec if r["what"] == "program"]
    first = compiles[0]["argv"] if compiles else []
    check(first[:-1] == ["-std=c++23", "-O2", "-DX=1", "-I", "inc", "tests/host/pass_host_test.cpp", "src/extra.cpp", "-o"]
          and os.path.basename(first[-1]) == "pass.bat",
          f"posix runner: the compile line is -std=c++23 -O2, the flags, every source, -o <tmp>/<name><suffix>: {first}")
    check(len(compiles) == 4 and [p["source"] for p in programs] == ["pass_host_test.cpp", "fail.cpp", "nosum.cpp"],
          f"posix runner: four compiles, three programs started, in the manifest's order: {rec}")
    check(bool(compiles) and all(same_folder(c["cwd"], repo) for c in compiles), f"posix runner: the compiler runs in the repo root: {[c['cwd'] for c in compiles]}")
    check(bool(programs) and all(same_folder(p["cwd"], os.path.join(repo, "tests", "host")) for p in programs),
          f"posix runner: a test program runs in tests/host: {[p['cwd'] for p in programs]}")
    check(bool(programs) and all(p["stdin"] == "" for p in programs), f"posix runner: a test program gets no input: {[p['stdin'] for p in programs]}")
    check(bool(first) and not os.path.exists(os.path.dirname(first[-1])), f"posix runner: the run's temporary folder is removed: {first[-1:]}")
    # --only
    code, text, rec = posix_run(repo, cxx, log, mixed, "--only", "pass")
    check(code == 0 and line_for(text, "pass") == "pass: passed 3" and line_for(text, "fail") is None
          and last_line(text) == "posix host tests: 1 ran, 1 passed, 1 left out, manifest 4" and len(rec) == 2
          and "left out: gone (windows header: src/x.h:3 windows.h)" in text.split("\n"),
          f"posix runner --only pass: exit 0, one test, the whole manifest's counts: exit {code}, {len(rec)} records\n{text}")
    code, text, rec = posix_run(repo, cxx, log, mixed, "--only", "pass", "fail")
    check(code == 1 and last_line(text) == "posix host tests: 2 ran, 1 passed, 1 left out, manifest 4",
          f"posix runner --only pass fail: exit 1 (one named test failed): exit {code}\n{text}")
    code, text, rec = posix_run(repo, cxx, log, mixed, "--only", "zz")
    check(code == 1 and "zz" in text and rec == [], f"posix runner --only zz: refused, nothing compiled: exit {code}, {rec}\n{text}")
    code, text, rec = posix_run(repo, cxx, log, mixed, "--only", "pass", "gone")
    check(code == 1 and "gone" in text and rec == [], f"posix runner --only with a left-out name: refused, nothing compiled: exit {code}, {rec}\n{text}")
    # the passing test alone, its manifest given with --manifest
    code, text, rec = posix_run(repo, cxx, log, run_pass, where=os.path.join(root, "elsewhere", "m.txt"))
    check(code == 0 and last_line(text) == "posix host tests: 1 ran, 1 passed, 0 left out, manifest 1",
          f"posix runner, one passing test (--manifest): exit 0: exit {code}\n{text}")
    # ran == manifest alone decides: one pass, one compile failure
    code, text, rec = posix_run(repo, cxx, log, run_pass + "nocomp | tests/host/nocomp.cpp |\n")
    check(code == 1 and last_line(text) == "posix host tests: 1 ran, 1 passed, 0 left out, manifest 2",
          f"posix runner, a pass and a compile failure: exit 1, '1 ran, 1 passed': exit {code}\n{text}")
    code, text, rec = posix_run(repo, cxx, log, "!gone | other: why\n")
    check(code == 1 and last_line(text) == "posix host tests: 0 ran, 0 passed, 1 left out, manifest 0" and rec == [],
          f"posix runner, a manifest with no run line: exit 1: exit {code}\n{text}")
    # judged by the test's own summary shape and by the exit code; stderr counts
    posix_source(repo, "tests/host/speakers.cpp", "tests/host/speakers.cpp", "print: all speakers checks passed")
    posix_source(repo, "tests/host/x3.cpp", "tests/host/x3.cpp", passed, "exit: 3")
    posix_source(repo, "tests/host/err.cpp", "tests/host/err.cpp", "eprint: PASSED: 5 checks, 0 failures")
    code, text, rec = posix_run(repo, cxx, log, "speakers | tests/host/speakers.cpp |\nx3 | tests/host/x3.cpp |\nerr | tests/host/err.cpp |\n")
    check(line_for(text, "speakers") == "speakers: passed", f"posix runner: a test with an older summary shape is judged by its own: {line_for(text, 'speakers')!r}\n{text}")
    check(line_for(text, "x3") == "x3: FAILED (PASSED: 3 checks, 0 failures; exit 3)", f"posix runner: a PASSED line with exit 3 is FAILED: {line_for(text, 'x3')!r}\n{text}")
    check(line_for(text, "err") == "err: passed 5", f"posix runner: a summary on stderr is read: {line_for(text, 'err')!r}\n{text}")
    check(code == 1 and last_line(text) == "posix host tests: 3 ran, 2 passed, 0 left out, manifest 3", f"posix runner, exit 3: exit 1 and the counts: exit {code}\n{text}")
    # {SDK}
    env = {k: v for k, v in os.environ.items() if k.upper() != "REXSDK_DIR"}
    sdk = os.path.join(root, "sdk dir")
    os.makedirs(sdk)
    posix_source(repo, "tests/host/sdk.cpp", ["-I", sdk + "/thirdparty", "tests/host/sdk.cpp"], passed)
    one_sdk = "sdk | tests/host/sdk.cpp | -I {SDK}/thirdparty\n"
    for what, e in (("unset", env), ("not a folder", dict(env, REXSDK_DIR=os.path.join(root, "no such folder")))):
        code, text, rec = posix_run(repo, cxx, log, one_sdk, env=e)
        check(code == 1 and (line_for(text, "sdk") or "").startswith("sdk: did not run (") and "REXSDK_DIR" in (line_for(text, "sdk") or "")
              and last_line(text) == "posix host tests: 0 ran, 0 passed, 0 left out, manifest 1" and rec == [],
              f"posix runner, {{SDK}} with REXSDK_DIR {what}: did not run, nothing compiled: exit {code}, {rec}\n{text}")
    code, text, rec = posix_run(repo, cxx, log, one_sdk, env=dict(env, REXSDK_DIR=sdk))
    got = rec[0]["argv"] if rec else []
    check(got[2:4] == ["-I", sdk + "/thirdparty"], f"posix runner, {{SDK}}: the compiler gets REXSDK_DIR's folder in its place, as one word: {got}")
    # a parser error: exit 1 and nothing compiled, with and without --only
    bad = run_pass + "pass | tests/host/fail.cpp |\n"
    for args in ((), ("--only", "pass")):
        code, text, rec = posix_run(repo, cxx, log, bad, *args)
        check(code == 1 and "line 2" in text and rec == [] and line_for(text, "pass") is None,
              f"posix runner, a manifest error {args}: exit 1, the error printed, nothing compiled: exit {code}, {rec}\n{text}")
    # the output tail is 40 lines
    posix_source(repo, "tests/host/long.cpp", "tests/host/long.cpp", *[f"print: row {i:02d}" for i in range(1, 51)],
                 "print: FAILED: 2 checks, 1 failures", "exit: 1")
    code, text, rec = posix_run(repo, cxx, log, "long | tests/host/long.cpp |\n")
    tail = [l for l in text.split("\n") if l.startswith("    | ")]
    check(len(tail) == 40 and tail[0] == "    | row 12" and tail[-1] == "    | FAILED: 2 checks, 1 failures",
          f"posix runner: the last 40 lines of a failed test's 51: {len(tail)}, {tail[:1]} .. {tail[-1:]}\n{text}")
    # a program that hangs is stopped with its children, and did not run
    posix_source(repo, "tests/host/hang.cpp", "tests/host/hang.cpp", passed, "sleep: 60")
    t0 = time.time()
    code, text, rec = posix_run(repo, cxx, log, "hang | tests/host/hang.cpp |\n", "--timeout", "2")
    took = time.time() - t0
    check(code == 1 and line_for(text, "hang") == "hang: did not run (timed out after 2 s)"
          and last_line(text) == "posix host tests: 0 ran, 0 passed, 0 left out, manifest 1",
          f"posix runner, a hung program: did not run, '0 ran', exit 1: exit {code}\n{text}")
    check(took < 40, f"posix runner, a hung program: stopped at the limit, not after its sleep ({took:.0f} s)")
    pids = [r["pid"] for r in rec if r["what"] == "program"]
    gone = False
    for _ in range(20):
        gone = bool(pids) and not any(pid_alive(p) for p in pids)
        if gone or not pids:
            break
        time.sleep(0.5)
    check(gone, f"posix runner, a hung program: its process (a child of the started .bat) is gone afterwards: pids {pids}")
    # a compiler that hangs is stopped the same way, and the test did not run
    posix_source(repo, "tests/host/slowcc.cpp", "tests/host/slowcc.cpp", "compile: sleep", passed)
    t0 = time.time()
    code, text, rec = posix_run(repo, cxx, log, "slowcc | tests/host/slowcc.cpp |\n", "--compile-timeout", "2")
    took = time.time() - t0
    check(code == 1 and line_for(text, "slowcc") == "slowcc: did not run (compile timed out after 2 s)"
          and last_line(text) == "posix host tests: 0 ran, 0 passed, 0 left out, manifest 1" and took < 40
          and not [r for r in rec if r["what"] == "program"],
          f"posix runner, a hung compiler: did not run, '0 ran', exit 1, stopped at the limit ({took:.0f} s): exit {code}\n{text}")
    pids = [r["pid"] for r in rec if r["what"] == "compile"]
    gone = False
    for _ in range(20):
        gone = bool(pids) and not any(pid_alive(p) for p in pids)
        if gone or not pids:
            break
        time.sleep(0.5)
    check(gone, f"posix runner, a hung compiler: its process (a child of the compiler's .bat) is gone afterwards: pids {pids}")
    code, text, rec = posix_run(repo, cxx, log, "slowcc | tests/host/slowcc.cpp |\n" + run_pass, "--only", "pass", "--compile-timeout", "30")
    check(code == 0 and line_for(text, "pass") == "pass: passed 3", f"posix runner, a compile within its limit is judged as before: exit {code}\n{text}")
    # a compiler that exits 0 and writes no program did not compile the test
    posix_source(repo, "tests/host/noprog.cpp", "tests/host/noprog.cpp", "compile: no program", passed)
    code, text, rec = posix_run(repo, cxx, log, "noprog | tests/host/noprog.cpp |\n")
    check(code == 1 and line_for(text, "noprog") == "noprog: did not run (compile failed; exit 0)"
          and last_line(text) == "posix host tests: 0 ran, 0 passed, 0 left out, manifest 1",
          f"posix runner, a compile that says 0 and writes no program: did not run, '0 ran': exit {code}\n{text}")
    check(load("run_host_tests_posix").DEFAULT_COMPILE_TIMEOUT == 1800, "posix runner: the default compile timeout is 1800 s")
    check(load("run_host_tests_posix").DEFAULT_TIMEOUT == 600 and load("run_host_tests_posix").TAIL == 40,
          "posix runner: the default timeout is 600 s and the tail 40 lines")
    check(not os.path.exists(os.path.join(TOOLS, "__pycache__")), "posix runner: running and loading it leaves no tools/__pycache__")


def test_posix_check_names(root):
    # --check-names: the manifest's names against the run_<name>_test.bat files of tests/host; nothing is compiled
    repo, cxx, log = posix_setup(root)
    host = os.path.join(repo, "tests", "host")
    path = os.path.join(host, "posix_manifest.txt")
    posix_source(repo, "src/a.cpp", "src/a.cpp", "print: PASSED: 1 checks, 0 failures")
    three = "# the stand-in manifest\na | src/a.cpp |\nb | src/a.cpp | -DX=1\n!c | other: a reason\n"

    def runners(*files):
        for f in os.listdir(host):
            if f != "posix_manifest.txt":
                os.remove(os.path.join(host, f))
        for f in files:
            write(os.path.join(host, f), b"@echo off\r\n")

    def names_run(manifest, *args):
        code, text, rec = posix_run(repo, cxx, log, manifest, "--check-names", *args)
        return code, text.rstrip("\n").split("\n"), rec

    def no_line(name):
        return f"run_host_tests_posix: run_{name}_test.bat is on no line of {path}"

    def no_runner(name):
        return f"run_host_tests_posix: {path} names {name}, and tests/host has no run_{name}_test.bat"

    def last(m, r, equal):
        return f"posix manifest names: {m} lines, {r} runners, {'equal' if equal else 'NOT equal'}"

    runners("run_a_test.bat", "run_b_test.bat", "run_c_test.bat")
    code, lines, rec = names_run(three)
    check(code == 0 and lines == [last(3, 3, True)] and rec == [],
          f"check-names, 2 run lines + 1 left-out line and their 3 runners: exit 0, the one line, no compile: {code}, {lines}, {rec}")
    # the recorder's control: the same folder without the option does compile, and prints no names line
    code, text, rec = posix_run(repo, cxx, log, three, "--only", "a")
    check(code == 0 and [r["what"] for r in rec] == ["compile", "program"] and "posix manifest names:" not in text,
          f"check-names control: without the option the fake compiler is called and no names line is printed: {code}, {rec}\n{text}")
    runners("run_a_test.bat", "run_b_test.bat", "run_c_test.bat", "run_d_test.bat")
    code, lines, rec = names_run(three)
    check(code == 1 and lines == [no_line("d"), last(3, 4, False)] and rec == [],
          f"check-names, a runner on no line: exit 1, its line, NOT equal: {code}, {lines}, {rec}")
    runners("run_a_test.bat", "run_c_test.bat")
    code, lines, rec = names_run(three)
    check(code == 1 and lines == [no_runner("b"), last(3, 2, False)] and rec == [],
          f"check-names, a run line with no runner: exit 1, its line, NOT equal: {code}, {lines}, {rec}")
    runners("run_a_test.bat", "run_b_test.bat")
    code, lines, rec = names_run(three)
    check(code == 1 and lines == [no_runner("c"), last(3, 2, False)] and rec == [],
          f"check-names, a left-out line with no runner: exit 1, its line, NOT equal: {code}, {lines}, {rec}")
    # both at once, with as many lines as runners: runner lines first, each list sorted by name
    runners("run_e_test.bat", "run_a_test.bat", "run_d_test.bat", "run_b_test.bat")
    code, lines, rec = names_run(three + "z | src/a.cpp |\n")
    check(code == 1 and lines == [no_line("d"), no_line("e"), no_runner("c"), no_runner("z"), last(4, 4, False)] and rec == [],
          f"check-names, 4 lines and 4 runners that differ: exit 1, runner lines then manifest lines, sorted: {code}, {lines}, {rec}")
    runners()
    code, lines, rec = names_run(three)
    check(code == 1 and lines == [f"run_host_tests_posix: no run_<name>_test.bat in {host}"] and rec == [],
          f"check-names, no runner in the folder: exit 1 and the one line, never 'equal': {code}, {lines}, {rec}")
    # names that are not a runner's: a longer name, no middle part, a prefix
    others = ("run_x_test.bat.bak", "run_test.bat", "xrun_a_test.bat")
    runners(*others)
    code, lines, rec = names_run(three)
    check(code == 1 and lines == [f"run_host_tests_posix: no run_<name>_test.bat in {host}"] and rec == [],
          f"check-names, only files that are not runners: exit 1 and the no-runner line: {code}, {lines}, {rec}")
    runners("run_a_test.bat", "run_b_test.bat", "run_c_test.bat", *others)
    code, lines, rec = names_run(three)
    check(code == 0 and lines == [last(3, 3, True)] and rec == [],
          f"check-names, {others} beside the 3 runners do not count: exit 0, the one line: {code}, {lines}, {rec}")
    code, lines, rec = names_run("a | src/a.cpp\nb | src/a.cpp |\n!c | other: a reason\n")
    check(code == 1 and lines == [f"run_host_tests_posix: {path}: line 1: a run line is '<name> | <sources> | <flags>' (both | are there): 'a | src/a.cpp'"]
          and rec == [],
          f"check-names, a manifest error: exit 1, the parser's line and no names line: {code}, {lines}, {rec}")
    code, lines, rec = names_run(three, "--only", "a")
    check(code == 1 and lines == ["run_host_tests_posix: --check-names takes no --only"] and rec == [],
          f"check-names with --only: refused with one line, exit 1, no compile: {code}, {lines}, {rec}")
    # letter case: the fixed parts of a runner's file name match in any case, as in tools/run_host_tests.py; the name in
    # the middle keeps the file's spelling and equals a manifest name only letter for letter
    four = three + "d | src/a.cpp |\n"
    runners("run_a_test.bat", "run_b_test.bat", "run_c_test.bat", "Run_d_TEST.Bat")
    code, lines, rec = names_run(three)
    check(code == 1 and lines == [f"run_host_tests_posix: Run_d_TEST.Bat is on no line of {path}", last(3, 4, False)] and rec == [],
          f"check-names, Run_d_TEST.Bat on no line: exit 1, a line with the file's own name, NOT equal: {code}, {lines}, {rec}")
    code, lines, rec = names_run(four)
    check(code == 0 and lines == [last(4, 4, True)] and rec == [],
          f"check-names, Run_d_TEST.Bat and a line d: the name is d, exit 0, equal: {code}, {lines}, {rec}")
    runners("run_a_test.bat", "run_b_test.bat", "run_c_test.bat", "run_D_test.bat")
    code, lines, rec = names_run(four)
    check(code == 1 and lines == [f"run_host_tests_posix: run_D_test.bat is on no line of {path}", no_runner("d"), last(4, 4, False)] and rec == [],
          f"check-names, run_D_test.bat and a line d: two lines, NOT equal: {code}, {lines}, {rec}")
    # a repository with no tests/host folder (the manifest given from elsewhere) has no runner: refused, never exit 0
    bare = os.path.join(root, "bare repo")
    os.makedirs(bare)
    code, text = run(RUN_POSIX, "--check-names", "--repo", bare, "--manifest", path)
    check(code == 1 and text == f"run_host_tests_posix: no run_<name>_test.bat in {os.path.join(bare, 'tests', 'host')}\n",
          f"check-names, no tests/host folder: exit 1, the no-runner line and no names line: {code}\n{text}")
    # the real tree: the numbers are this suite's own counts of the real runners and of the real manifest's lines
    rp, text, runs, left, errors = real_manifest()
    bats = [f for f in os.listdir(HOST) if re.fullmatch(r"run_\w+_test\.bat", f)]
    code, text = run(RUN_POSIX, "--check-names")
    check(len(bats) >= 30 and code == 0 and text == last(len(runs) + len(left), len(bats), True) + "\n",
          f"check-names on the real tree: exit 0 and '{last(len(runs) + len(left), len(bats), True)}' alone: {code}\n{text}")


def workflow_steps(text):
    """The steps of a workflow text (each '      - ' item after a '    steps:' line), as texts."""
    m = re.search(r"(?m)^    steps:\n", text)
    return [s for s in re.split(r"(?m)^      - ", text[m.end():]) if s.strip()] if m else []


def upload_paths(step):
    """The path entries of one step: the lines under 'path: |', or the single value; None when it has no path key."""
    lines = step.split("\n")
    for i, l in enumerate(lines):
        m = re.match(r"(\s*)path:\s*(.*)$", l)
        if not m:
            continue
        if m.group(2).strip() not in ("|", "|-", "|+", ">", ">-"):
            return [m.group(2).strip().strip("'\"")]
        out = []
        for k in lines[i + 1:]:
            if k.strip() and len(k) - len(k.lstrip()) <= len(m.group(1)):
                break
            if k.strip():
                out.append(k.strip())
        return out
    return None


def upload_path_problems(text):
    """What is wrong with the upload steps of a workflow text: each actions/upload-artifact step must name its files,
    every one a .log file by its exact path (no folder, no *, nothing of the build's output or programs)."""
    problems = []
    for step in workflow_steps(text):
        if "actions/upload-artifact" not in step:
            continue
        paths = upload_paths(step)
        if not paths:
            problems.append("an upload step names no path")
            continue
        for p in paths:
            if not p.endswith(".log"):
                problems.append(f"{p}: not a .log file")
            elif "*" in p or "out/" in p or "bin" in p or p.endswith("/.log"):
                problems.append(f"{p}: a pattern or a build output path")
    return problems


def workflow_fixture(*paths):
    block = "path: " + paths[0] if len(paths) == 1 else "path: |\n" + "\n".join("            " + p for p in paths)
    return ("name: x\njobs:\n  linux:\n    steps:\n      - uses: actions/checkout@v5\n        with: { path: doa4-recomp }\n"
            "      - name: Upload logs\n        if: always()\n        uses: actions/upload-artifact@v4\n        with:\n"
            "          name: logs\n          " + block + "\n")


def test_linux_workflow(root):
    raw = read(LINUX_WORKFLOW) if os.path.isfile(LINUX_WORKFLOW) else b""
    t = raw.decode("utf-8")
    steps = workflow_steps(t)
    check(len(steps) >= 6, f"linux workflow: the file is there and its steps are found: {len(steps)}")
    check(b"\r" not in raw and b"\t" not in raw and bool(raw), "linux workflow: no CR byte and no tab")
    on = re.search(r"(?ms)^on:\n(.*?)^(?=\S)", t)
    on = on.group(1) if on else ""
    check(re.search(r"(?m)^  push:\n    branches: \[main, linux-native\]$", on) is not None and re.search(r"(?m)^  workflow_dispatch:", on) is not None,
          f"linux workflow: runs on a push to main and linux-native and on workflow_dispatch: {on!r}")
    check(bool(t) and re.search(r"(?m)^\s*(paths|paths-ignore|tags|tags-ignore)\s*:", t) is None, "linux workflow: no paths: key and no tags: key")
    check(re.search(r"(?m)^permissions:\n  contents: read\n(?=\S)", t) is not None, "linux workflow: permissions is contents: read and nothing else")
    check(bool(t) and re.search(r":\s*write\b", t) is None, "linux workflow: no line gives a write permission")
    check(re.findall(r"(?m)^\s*runs-on:\s*(.*)$", t) == ["ubuntu-24.04"], f"linux workflow: runs-on ubuntu-24.04: {re.findall(r'(?m)^ *runs-on:.*$', t)}")
    check(re.search(r"(?m)^    timeout-minutes: \d+\s*(#.*)?$", t) is not None, "linux workflow: the job has a timeout-minutes")
    group = re.search(r"(?m)^concurrency:\n(?:  .*\n)*?  group:\s*(\S.*)$", t)
    check(group is not None and "netplay-release" not in group.group(1),
          f"linux workflow: a concurrency group of its own (never the release's): {group.group(1) if group else None!r}")
    checkouts = [s for s in steps if "actions/checkout@" in s and "repository: dwreckgg/doa4-generated" not in s]
    check(len(checkouts) == 1 and "actions/checkout@v5" in checkouts[0] and re.search(r"persist-credentials:\s*false\b", checkouts[0]) is not None,
          f"linux workflow: one checkout (v5) of the game with persist-credentials: false: {checkouts}")
    # the "Manifest names" and "SDK host tests" steps call the same runner and have their own checks below
    named = [s for s in steps if s.split("\n")[0].strip() == "name: Manifest names"]
    sdk_named = [s for s in steps if s.split("\n")[0].strip() == "name: SDK host tests"]
    tests = [s for s in steps if "run_host_tests_posix.py" in s and s not in named and s not in sdk_named]
    calls = [l.strip() for s in tests for l in s.split("\n") if "run_host_tests_posix.py" in l and not l.strip().startswith("#")]
    call = calls[0] if len(calls) == 1 else ""
    check(len(tests) == 1 and "python3 -I tools/run_host_tests_posix.py --cxx clang++-23" in call
          and not any(o in call for o in ("--exe-suffix", "--only", "--manifest", "--repo", "--compile-timeout", "--timeout")),
          f"linux workflow: one step calls 'python3 -I tools/run_host_tests_posix.py --cxx clang++-23' and no test-only option: {calls}")
    check(re.search(r"(?<!\w)DOA4_CI=1(?!\w)", call) is not None or (bool(tests) and re.search(r"(?m)^\s*DOA4_CI:\s*['\"]?1['\"]?\s*$", tests[0]) is not None),
          f"linux workflow: DOA4_CI is 1 for the test step: {call!r}")
    check("| tee host_tests.log" in call and bool(tests) and "set -o pipefail" in tests[0].split(call)[0],
          f"linux workflow: the test step's result survives the tee (set -o pipefail before it): {call!r}")
    name_calls = [l.strip() for s in named for l in s.split("\n") if "run_host_tests_posix.py" in l and not l.strip().startswith("#")]
    check(len(named) == 1 and name_calls == ["run: python3 -I tools/run_host_tests_posix.py --check-names"]
          and re.search(r"(?m)^        working-directory: doa4-recomp$", named[0]) is not None
          and not any(w in named[0] for w in ("REXSDK_DIR", "tee ", "--cxx", "pipefail")),
          f"linux workflow: one step 'Manifest names' in doa4-recomp whose run line is "
          f"'python3 -I tools/run_host_tests_posix.py --check-names' and nothing more: {name_calls}, {named}")
    check(len(named) == 1 and "continue-on-error" not in named[0] and re.search(r"(?m)^\s*if:", named[0]) is None,
          f"linux workflow: the 'Manifest names' step can fail the job: no continue-on-error and no if: key: {named}")
    order = ["checkout" if s in checkouts else "names" if s in named else "other" for s in steps]
    check(order[:2] == ["checkout", "names"] and "checkout" not in order[1:] and "names" not in order[2:],
          f"linux workflow: 'Manifest names' is the step after the checkout and before every other step: {order}")
    check(len([s for s in steps if "run_host_tests_posix.py" in s]) == 3 and bool(call) and "--check-names" not in call,
          f"linux workflow: three steps call the runner, and the host tests' call has no --check-names: {call!r}")
    # the "SDK host tests" step: the SDK's list (tests/host/posix_sdk_manifest.txt) against the SDK checkout's runners,
    # then the run, compiled in the SDK checkout, its result through the tee
    sdk_step = sdk_named[0] if len(sdk_named) == 1 else ""
    sdk_calls = [l.strip() for l in sdk_step.split("\n") if "run_host_tests_posix.py" in l and not l.strip().startswith("#")]
    sdk_where = '--repo "$GITHUB_WORKSPACE/rexglue-sdk" --manifest tests/host/posix_sdk_manifest.txt'
    sdk_run = sdk_calls[1] if len(sdk_calls) == 2 else ""
    check(len(sdk_named) == 1 and len(sdk_calls) == 2
          and sdk_calls[0] == "python3 -I tools/run_host_tests_posix.py --check-names " + sdk_where
          and sdk_run.startswith("python3 -I tools/run_host_tests_posix.py ") and "--check-names" not in sdk_run
          and sdk_where + " --cxx clang++-23" in sdk_run and "| tee host_tests_sdk.log" in sdk_run,
          f"linux workflow: one step 'SDK host tests' whose runner lines are the --check-names line, then the run line "
          f"({sdk_where} --cxx clang++-23, | tee host_tests_sdk.log): {len(sdk_named)} steps, {sdk_calls}")
    check(bool(sdk_run) and "set -o pipefail" in sdk_step.split(sdk_run)[0]
          and re.search(r"(?m)^        working-directory: doa4-recomp$", sdk_step) is not None,
          f"linux workflow: the 'SDK host tests' step runs in doa4-recomp and its run survives the tee (set -o pipefail before it)")
    check(len(sdk_named) == 1 and "continue-on-error" not in sdk_step and re.search(r"(?m)^\s*if:", sdk_step) is None,
          f"linux workflow: the 'SDK host tests' step can fail the job: no continue-on-error and no if: key: {sdk_named}")
    # the "SDK thread test" step: the SDK's unit_tests ([kernel][threads]), configured with the tests on and the -march
    # pair of the game's configure (the SDK does not compile without SSSE3), built, found once and run, all through tee
    thr = [s for s in steps if s.split("\n")[0].strip() == "name: SDK thread test"]
    thr_step = thr[0] if len(thr) == 1 else ""
    thr_code = "\n".join(l for l in thr_step.split("\n") if not l.strip().startswith("#"))
    thr_words = thr_code.split()
    check(len(thr) == 1 and "-DREXGLUE_BUILD_TESTS=ON" in thr_words and "--target" in thr_words
          and "unit_tests" in thr_words[thr_words.index("--target") + 1:][:1]
          and '"-DCMAKE_C_FLAGS=-march=x86-64-v2"' in thr_words and '"-DCMAKE_CXX_FLAGS=-march=x86-64-v2"' in thr_words,
          f"linux workflow: one step 'SDK thread test' with -DREXGLUE_BUILD_TESTS=ON, the -march=x86-64-v2 pair for C and "
          f"C++ and --target unit_tests: {len(thr)} steps, {thr_step!r}")
    check("| tee thread_tests.log" in thr_code and "set -o pipefail" in thr_code.split("| tee thread_tests.log")[0]
          and re.search(r"(?m)^        working-directory: doa4-recomp$", thr_step) is not None,
          f"linux workflow: the 'SDK thread test' step runs in doa4-recomp and its output goes through | tee "
          f"thread_tests.log with set -o pipefail before it")
    check(len(thr) == 1 and "continue-on-error" not in thr_step and re.search(r"(?m)^\s*if:", thr_step) is None,
          f"linux workflow: the 'SDK thread test' step can fail the job: no continue-on-error and no if: key: {thr}")
    thr_script = [l.strip() for l in thr_code.split("\n")]

    def thr_at(pattern):
        """The index of the one 'SDK thread test' line that matches pattern in full, else -1 (none, or more than one)."""
        hits = [i for i, l in enumerate(thr_script) if re.fullmatch(pattern, l)]
        return hits[0] if len(hits) == 1 else -1
    thr_find = thr_at(r'mapfile -t bins < <\(find "\$GITHUB_WORKSPACE/sdk-tests" -type f -name unit_tests -perm -u\+x\)')
    thr_n = thr_at(r'n=\$\{#bins\[@\]\}')
    thr_one = thr_at(r'if \[ "\$n" -ne 1 \]; then (.*; )?exit 1; fi')
    thr_run = thr_at(r'"\$\{bins\[0\]\}" "\[kernel\]\[threads\]"')
    check(0 < thr_find < thr_n < thr_one < thr_run,
          f"linux workflow: the 'SDK thread test' step finds unit_tests under sdk-tests, fails unless exactly one is "
          f"found, then runs [kernel][threads]: lines {thr_find}, {thr_n}, {thr_one}, {thr_run}")
    ups = [s for s in steps if "actions/upload-artifact" in s]
    up = upload_paths(ups[0]) if len(ups) == 1 else None
    check(up is not None and "doa4-recomp/host_tests_sdk.log" in up and "doa4-recomp/thread_tests.log" in up,
          f"linux workflow: 'Upload logs' lists doa4-recomp/host_tests_sdk.log and doa4-recomp/thread_tests.log: {up}")
    builds = [s for s in steps if "cmake --build --preset linux-amd64-release" in s]
    conf = [l.strip() for s in steps for l in s.split("\n") if "cmake --preset linux-amd64-release" in l and not l.strip().startswith("#")]
    check(len(conf) == 1 and "-DCMAKE_C_COMPILER=clang-23" in conf[0].split() and "-DCMAKE_CXX_COMPILER=clang++-23" in conf[0].split(),
          f"linux workflow: cmake --preset linux-amd64-release with clang-23 and clang++-23: {conf}")
    check(len(builds) == 1 and "| tee build.log" in builds[0] and "set -o pipefail" in builds[0].split("| tee build.log")[0],
          "linux workflow: one build step, its output to build.log with set -o pipefail before it")
    check(any("objects built:" in s for s in steps), "linux workflow: a step prints 'objects built:'")
    check(len(conf) == 1 and '"-DCMAKE_C_FLAGS=-march=x86-64-v2"' in conf[0].split() and '"-DCMAKE_CXX_FLAGS=-march=x86-64-v2"' in conf[0].split(),
          f"linux workflow: the configure passes -march=x86-64-v2 for C and C++, as every other build of this code: {conf}")
    check(len(conf) == 1 and any(w.startswith("-DREXSDK_DIR=") and len(w) > len("-DREXSDK_DIR=") for w in conf[0].split()),
          f"linux workflow: the configure names the SDK folder with -DREXSDK_DIR=: {conf}")
    counts = [s for s in steps if "objects built:" in s]
    check(len(counts) == 1 and re.search(r'(?m)^\s*if \[ "\$n" -eq 0 \]; then exit 1; fi$', counts[0]) is not None
          and re.search(r"(?m)^\s*n=\$\(find out/build/linux-amd64-release -name '\*\.o' \| wc -l\)$", counts[0]) is not None,
          "linux workflow: the object count step counts the build's .o files and fails on zero")
    # the "Runtime libraries" step: the game binary resolves its shared libraries (a fresh build once stopped at start-up
    # with "librexruntime.so: cannot open shared object file", the binary's RUNPATH being $ORIGIN), checked by ldd
    rt = [s for s in steps if s.split("\n")[0].strip() == "name: Runtime libraries"]
    rts = rt[0] if len(rt) == 1 else ""
    rti = steps.index(rts) if rts else -1
    check(len(rt) == 1, f"linux workflow: exactly one step 'Runtime libraries': {len(rt)}")
    obj_i = [i for i, s in enumerate(steps) if "objects built:" in s]
    host_i = [i for i, s in enumerate(steps) if "run_host_tests_posix.py --cxx" in s]
    check(rti > 0 and obj_i == [rti - 1] and len(host_i) == 1 and host_i[0] > rti,
          f"linux workflow: 'Runtime libraries' is the step directly after 'Objects built' and before the host tests: "
          f"runtime {rti}, objects {obj_i}, host tests {host_i}")
    check(bool(rts) and re.search(r"(?m)^        working-directory: doa4-recomp$", rts) is not None,
          "linux workflow: the 'Runtime libraries' step runs in doa4-recomp")
    check(bool(rts) and "continue-on-error" not in rts and re.search(r"(?m)^\s*if:", rts) is None,
          f"linux workflow: the 'Runtime libraries' step can fail the job: no continue-on-error and no if: key: {rt}")
    rm = re.search(r"(?m)^        run: \|\n", rts)
    script = [l.strip() for l in rts[rm.end():].split("\n")] if rm else []
    script = [l for l in script if l and not l.startswith("#")]
    def at(pattern):
        """The index of the one script line that matches pattern in full, else -1 (none, or more than one)."""
        hits = [i for i, l in enumerate(script) if re.fullmatch(pattern, l)]
        return hits[0] if len(hits) == 1 else -1
    check(script[:1] in (["set -o pipefail"], ["set -euo pipefail"]),
          f"linux workflow: the 'Runtime libraries' script starts with set -o pipefail: {script[:1]}")
    find_at = at(r"mapfile -t bins < <\(find out/build/linux-amd64-release -type f -name dead_or_alive_4\)")
    n_at = at(r'n=\$\{#bins\[@\]\}')
    one_at = at(r'if \[ "\$n" -ne 1 \]; then (.*; )?exit 1; fi')
    bin_at = at(r'bin=\$\{bins\[0\]\}')
    check(0 < find_at < n_at < one_at < bin_at,
          f"linux workflow: the 'Runtime libraries' step finds the game binary dead_or_alive_4 under the build folder and "
          f"fails unless exactly one is found: lines {find_at}, {n_at}, {one_at}, {bin_at}")
    ldd_at = at(r'libs=\$\(ldd "\$bin" 2>&1\) \|\| \{ echo "\$libs"; (.*; )?exit 1; \}')
    print_at = at(r'echo "\$libs"')
    nf_at = at(r"if grep -q 'not found' <<< \"\$libs\"; then (.*; )?exit 1; fi")
    check(0 < bin_at < ldd_at < print_at < nf_at,
          f"linux workflow: the 'Runtime libraries' step runs ldd on the binary, prints its output and fails on a "
          f"'not found' line: lines {ldd_at}, {print_at}, {nf_at}")
    dir_at = at(r'if \[ ! -e "\$\(dirname "\$bin"\)/librexapp\.so" \]; then (.*; )?exit 1; fi')
    check(0 < bin_at < dir_at, f"linux workflow: the 'Runtime libraries' step fails when librexapp.so is not in the "
          f"binary's own folder: line {dir_at}")
    check(bool(script) and not any(re.search(r"\|\|\s*true\b|\bexit 0\b|^set \+e", l) for l in script),
          f"linux workflow: the 'Runtime libraries' script swallows no failure (no '|| true', 'exit 0' or 'set +e'): {script}")
    # an allowlist over the whole script, so the checks above pin what the step does, not only that its lines exist:
    # every line is one of these, each exactly once, or an echo line of one shape: echo "<text>", where the text holds
    # no quote, back quote or backslash and '$' only as $name or ${name} (an allowed shape, not a ban: printf -v,
    # $[...] and ${a[i=1]} assign without any banned character)
    rt_pinned = (("set -o pipefail", "set -euo pipefail"),
                 ("mapfile -t bins < <(find out/build/linux-amd64-release -type f -name dead_or_alive_4)",),
                 ('n=${#bins[@]}',),
                 (r'''printf '%s\n' "${bins[@]}"''',),
                 ('if [ "$n" -ne 1 ]; then echo "want exactly one game binary"; exit 1; fi',),
                 ('bin=${bins[0]}',),
                 ('libs=$(ldd "$bin" 2>&1) || { echo "$libs"; echo "ldd failed on $bin"; exit 1; }',),
                 ('echo "$libs"',),
                 ("if grep -q 'not found' <<< \"$libs\"; then echo \"a shared library of $bin is not found\"; exit 1; fi",),
                 ('if [ ! -e "$(dirname "$bin")/librexapp.so" ]; then echo "librexapp.so is not in $(dirname "$bin")"; '
                  'exit 1; fi',))
    rt_seen = [sum(1 for l in script if l in alts) for alts in rt_pinned]
    rt_free = [l for l in script if not any(l in alts for alts in rt_pinned)]
    def rt_echo(l):
        return re.fullmatch(r'echo "(?:[^"`\\$]|\$[A-Za-z_]\w*|\$\{[A-Za-z_]\w*\})*"', l) is not None
    rt_bad = [l for l in rt_free if not rt_echo(l)]
    check(bool(script) and rt_seen == [1] * len(rt_pinned) and rt_bad == [],
          f"linux workflow: the 'Runtime libraries' script is its {len(rt_pinned)} pinned lines, each once, and lines "
          f'echo "<text>" with $ only as $name or ${{name}}: counts {rt_seen}, other lines {rt_bad}')
    # the exit form reads commands, not echo text
    rt_exits = re.findall(r"\bexit\b[^;}\n]*", "\n".join(l for l in script if not rt_echo(l)))
    check(bool(rt_exits) and all(e.strip() == "exit 1" for e in rt_exits),
          f"linux workflow: the only exit in the 'Runtime libraries' script is 'exit 1': {rt_exits}")
    rt_keys = (["name"] if rts.startswith("name:") else []) + re.findall(r"""(?m)^        ["']?([A-Za-z_][\w-]*)["']?\s*:""", rts)
    check(rt_keys == ["name", "working-directory", "run"],
          f"linux workflow: the 'Runtime libraries' step has the keys name, working-directory and run and no other: {rt_keys}")
    check(bool(t) and "LD_LIBRARY_PATH" not in t and "LD_PRELOAD" not in t,
          "linux workflow: no LD_LIBRARY_PATH and no LD_PRELOAD anywhere (no env: key, no run: line): the game binary "
          "finds its libraries by itself")
    pins = [s for s in steps if "netplay_sdk.txt" in s]
    check(len(pins) == 1 and re.search(r'(?m)^\s*if \[ -z "\$repo" \] \|\| \[ -z "\$commit" \]; then .*exit 1; fi$', pins[0]) is not None
          and pins[0].index("exit 1; fi") < pins[0].index("git clone"),
          "linux workflow: the SDK step stops on an empty repo or commit before it clones")
    installs = [l.strip() for s in steps for l in s.split("\n") if l.strip().startswith("sudo apt-get install ")]
    check(any("libstdc++-14-dev" in l.split() for l in installs), f"linux workflow: libstdc++-14-dev is installed (std::print): {installs}")
    uploads = [s for s in steps if "actions/upload-artifact" in s]
    check(len(uploads) == 1 and re.search(r"(?m)^\s*if:\s*always\(\)\s*$", uploads[0]) is not None and upload_path_problems(t) == [],
          f"linux workflow: one upload step, if: always(), .log files by exact path only: {upload_path_problems(t)}, {uploads}")
    check(bool(t) and not any(w in t for w in ("gh release", "upload-release", "contents: write")), "linux workflow: nothing publishes a release")
    # the upload rule, on stand-in workflow texts
    good = workflow_fixture("doa4-recomp/build.log", "doa4-recomp/host_tests.log")
    check(len(workflow_steps(good)) == 2 and upload_path_problems(good) == [], f"upload rule: two .log files by exact path pass: {upload_path_problems(good)}")
    check(upload_path_problems(workflow_fixture("doa4-recomp/build.log")) == [], "upload rule: a single .log value passes")
    for what, paths in (("the build folder", ["out/build/linux-amd64-release/**"]), ("a program beside *.log", ["*.log", "dead_or_alive_4"]),
                        ("a folder alone", ["doa4-recomp"]), ("a folder with a slash", ["doa4-recomp/"]),
                        ("a .log pattern", ["doa4-recomp/*.log"]), ("a log under the build folder", ["doa4-recomp/out/build/x.log"]),
                        ("a log under a bin folder", ["doa4-recomp/bin/x.log"])):
        check(upload_path_problems(workflow_fixture(*paths)) != [], f"upload rule: {what} is refused: {paths}")
    check(upload_path_problems(good.replace("          path: |\n            doa4-recomp/build.log\n            doa4-recomp/host_tests.log\n", "")) != [],
          "upload rule: an upload step with no path is refused")
    # the release workflow is still the one the older checks read, and the runner's manifest is the committed one
    check(os.path.basename(WORKFLOW) == "netplay-release.yml" and os.path.isfile(WORKFLOW) and "netplay-release" in workflow_text()
          and os.path.normcase(WORKFLOW) != os.path.normcase(LINUX_WORKFLOW), "WORKFLOW still names netplay-release.yml")
    rp = load("run_host_tests_posix")
    check(rp.MANIFEST == "tests/host/posix_manifest.txt" and same_folder(os.path.join(REPO, rp.MANIFEST), POSIX_MANIFEST),
          f"posix runner: its default manifest is tests/host/posix_manifest.txt: {rp.MANIFEST!r}")


def test_extra_block_wiring(root):
    """X040 Task 10d: the match process's extra-block wiring in the app header, pinned as source text (no host runner
    compiles the header): tests/tools/test_extra_block_wiring.py's checks on the tree's header, and each of its mutants
    landed once and caught."""
    path = os.path.join(REPO, "tests", "tools", "test_extra_block_wiring.py")
    spec = importlib.util.spec_from_file_location("test_extra_block_wiring", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    check(os.path.normcase(module.APP) == os.path.normcase(os.path.join(REPO, "src", "dead_or_alive_4_app.h")),
          f"extra block wiring: it reads {module.APP!r}")
    with open(module.APP, encoding="utf-8") as f:
        text = f.read()
    found = module.problems(text)
    check(not found, f"extra block wiring: {found!r}")
    results = module.mutant_results(text)
    check(len(results) == len(module.MUTANTS) >= 18, f"extra block wiring: {len(results)} mutants")
    for name, landed, mutant_problems in results:
        check(landed and bool(mutant_problems), f"extra block wiring mutant {name!r}: landed {landed}, "
                                                f"caught {bool(mutant_problems)}")


def make_linux_build(build_dir, marker="release"):
    """Synthetic Linux build dir with dead_or_alive_4 and representative runtime .so files."""
    os.makedirs(build_dir, exist_ok=True)
    rel_marker = stage_release_marker() or b"DOA4_RPO_RELEASE"
    test_marker = getattr(load("release_stage"), "TEST_BUILD_MARKER", b"DOA4_RPO_TEST_BUILD")
    if marker == "release":
        exe_bytes = b"\x7fELF" + b"x" * 1024 + rel_marker + b"y" * 1024
    elif marker == "test":
        exe_bytes = b"\x7fELF" + b"x" * 1024 + test_marker + b"y" * 1024
    else:
        exe_bytes = b"\x7fELF" + b"x" * 1024
    write(os.path.join(build_dir, "dead_or_alive_4"), exe_bytes)
    for lib in ("librexapp.so", "librexbase.so", "librexkernel.so", "libSDL3.so.0.2.0", "libTracyClient.so"):
        write(os.path.join(build_dir, lib), b"\x7fELF" + lib.encode("ascii"))
    # Create intra-dir SONAME symlink when OS allows (Linux or Windows Developer Mode)
    can_symlink = False
    try:
        os.symlink("libSDL3.so.0.2.0", os.path.join(build_dir, "libSDL3.so.0"))
        can_symlink = True
    except OSError:
        pass
    return can_symlink


def test_linux_stage_exact_set_and_tarball(root):
    build = os.path.join(root, "build")
    out = os.path.join(root, "staging-linux")
    changelog = os.path.join(root, "CHANGELOG.md")
    write(changelog, b"## 0.3.0 (2026-12-06)\n\n- Linux release support.\n")
    can_symlink = make_linux_build(build, marker="release")
    code, text = run(STAGE_LINUX, "--build", build, "--out", out, "--tag", TAG,
                     "--port-commit", PORT, "--sdk-commit", SDK, "--changelog", changelog)
    check(code == 0, f"linux stage: exit {code}\n{text}")
    tar_name = f"DOA4-{TAG}-Linux-x64.tar.gz"
    sums_name = "SHA256SUMS-linux.txt"
    got_files = sorted(os.listdir(out)) if os.path.isdir(out) else []
    check(got_files == sorted([tar_name, sums_name]),
          f"linux stage: staging holds only tarball and SHA256SUMS-linux.txt (no Windows asset collisions): {got_files}")
    if code != 0:
        return
    tar_path = os.path.join(out, tar_name)
    tar_sha = hashlib.sha256(read(tar_path)).hexdigest()
    sums_text = read(os.path.join(out, sums_name)).decode("ascii")
    check(sums_text == f"{tar_sha}  {tar_name}\n",
          f"linux stage: SHA256SUMS-linux.txt hashes the tarball: {sums_text!r}")
    with tarfile.open(tar_path, "r:gz") as tf:
        members = {m.name: m for m in tf.getmembers()}
        want_regular = ["dead_or_alive_4", "libSDL3.so.0.2.0", "libTracyClient.so", "librexapp.so", "librexbase.so", "librexkernel.so"]
        for name in want_regular + ["SHA256SUMS.txt", "THIRD_PARTY_NOTICES.md", "README-netplay.txt"]:
            check(name in members, f"linux tarball: contains {name}")
        if "dead_or_alive_4" in members:
            check((members["dead_or_alive_4"].mode & 0o777) == 0o755,
                  f"linux tarball: dead_or_alive_4 mode 0755: {oct(members['dead_or_alive_4'].mode)}")
        if can_symlink:
            check("libSDL3.so.0" in members and members["libSDL3.so.0"].issym()
                  and members["libSDL3.so.0"].linkname == "libSDL3.so.0.2.0",
                  f"linux tarball: preserves intra-dir SONAME symlink: {members.get('libSDL3.so.0')}")
        inner_sums = tf.extractfile("SHA256SUMS.txt").read().decode("ascii")
        expected_inner = "".join(
            f"{hashlib.sha256(read(os.path.join(build, n))).hexdigest()}  {n}\n"
            for n in ["dead_or_alive_4"] + sorted(want_regular[1:], key=lambda s: (s.lower(), s))
        )
        check(inner_sums == expected_inner, f"linux tarball: inner SHA256SUMS.txt matches binary + regular .so files:\n{inner_sums!r}\nvs\n{expected_inner!r}")
        readme = tf.extractfile("README-netplay.txt").read().decode("utf-8")
        check("Linux release support." in readme and "./dead_or_alive_4" in readme and TAG in readme,
              f"linux tarball: README-netplay.txt has changelog + Linux run instructions")


def test_linux_stage_refusals(root):
    changelog = os.path.join(root, "CHANGELOG.md")
    write(changelog, b"## 0.3.0 (2026-12-06)\n\n- Notes.\n")
    # 1. Refuses TEST_BUILD_MARKER
    b_test = os.path.join(root, "b_test")
    make_linux_build(b_test, marker="test")
    code, text = run(STAGE_LINUX, "--build", b_test, "--out", os.path.join(root, "o_test"),
                     "--tag", TAG, "--port-commit", PORT, "--sdk-commit", SDK, "--changelog", changelog)
    check(code == 1 and "DOA4_RPO_TEST_BUILD" in text, f"linux stage: refuses TEST_BUILD_MARKER: {code} {text}")
    # 2. Refuses missing RELEASE_MARKER
    b_dev = os.path.join(root, "b_dev")
    make_linux_build(b_dev, marker="none")
    code, text = run(STAGE_LINUX, "--build", b_dev, "--out", os.path.join(root, "o_dev"),
                     "--tag", TAG, "--port-commit", PORT, "--sdk-commit", SDK, "--changelog", changelog)
    check(code == 1 and "DOA4_RPO_RELEASE" in text, f"linux stage: refuses missing RELEASE_MARKER: {code} {text}")
    # 3. Refuses missing librexapp.so
    b_nolib = os.path.join(root, "b_nolib")
    make_linux_build(b_nolib, marker="release")
    os.remove(os.path.join(b_nolib, "librexapp.so"))
    code, text = run(STAGE_LINUX, "--build", b_nolib, "--out", os.path.join(root, "o_nolib"),
                     "--tag", TAG, "--port-commit", PORT, "--sdk-commit", SDK, "--changelog", changelog)
    check(code == 1 and "librexapp.so" in text, f"linux stage: refuses missing librexapp.so: {code} {text}")
    # 4. Refuses game data via --extra
    b_ok = os.path.join(root, "b_ok")
    make_linux_build(b_ok, marker="release")
    write(os.path.join(b_ok, "default.xex"), b"xex")
    code, text = run(STAGE_LINUX, "--build", b_ok, "--out", os.path.join(root, "o_xex"),
                     "--tag", TAG, "--port-commit", PORT, "--sdk-commit", SDK, "--changelog", changelog,
                     "--extra", "default.xex")
    check(code == 1 and "game data" in text, f"linux stage: refuses game data: {code} {text}")
    # 5. Refuses non-empty staging dir
    o_used = os.path.join(root, "o_used")
    write(os.path.join(o_used, "leftover"), b"x")
    code, text = run(STAGE_LINUX, "--build", b_ok, "--out", o_used,
                     "--tag", TAG, "--port-commit", PORT, "--sdk-commit", SDK, "--changelog", changelog)
    check(code == 1 and "not empty" in text, f"linux stage: refuses non-empty staging dir: {code} {text}")
    # 6. Symlink target validation (escaping, broken, subdirectory, or non-runtime-lib targets refused)
    mod = load("release_stage_linux")
    try:
        mod.validate_symlink_target(b_ok, "libSDL3.so.0", "../escape.so")
        check(False, "linux stage: escaping symlink must be refused")
    except mod.Refused as e:
        check("outside" in str(e) or "escapes" in str(e), f"linux stage: escaping symlink reason: {e}")
    try:
        mod.validate_symlink_target(b_ok, "libSDL3.so.0", "libmissing.so.9")
        check(False, "linux stage: broken symlink must be refused")
    except mod.Refused as e:
        check("missing" in str(e) or "broken" in str(e), f"linux stage: broken symlink reason: {e}")
    write(os.path.join(b_ok, "sub", "libSDL3.so.0.2.0"), b"\x7fELF")
    try:
        mod.validate_symlink_target(b_ok, "libSDL3.so.0", "sub/libSDL3.so.0.2.0")
        check(False, "linux stage: subdirectory symlink target must be refused")
    except mod.Refused as e:
        check("same folder" in str(e) or "subdirectory" in str(e), f"linux stage: subdir symlink reason: {e}")
    write(os.path.join(b_ok, "libother.so.1"), b"\x7fELF")
    try:
        mod.validate_symlink_target(b_ok, "librexfoo.so", "libother.so.1")
        check(False, "linux stage: symlink to non-runtime lib must be refused")
    except mod.Refused as e:
        check("runtime library" in str(e) or "not bundled" in str(e), f"linux stage: non-runtime symlink reason: {e}")
    check(mod.is_runtime_lib("libc++.so.1") and mod.is_runtime_lib("libc++abi.so.1"),
          "linux stage: recognizes bundled libc++.so.1 and libc++abi.so.1")


def test_netplay_release_linux_job(root):
    t = workflow_text()
    check("workflow_dispatch" not in t, "netplay-release: keeps strict PUBLISH RULE (no workflow_dispatch)")
    # Windows build job passes cross-play release commit defines
    win_cm = [l for l in configure_step(t) if l.startswith("cmake --preset win-amd64-release")]
    check(len(win_cm) == 1
          and "-DDOA4_RELEASE_PORT_COMMIT=" in win_cm[0]
          and "-DDOA4_RELEASE_SDK_COMMIT=" in win_cm[0],
          f"netplay-release: Windows configure passes DOA4_RELEASE_PORT_COMMIT and DOA4_RELEASE_SDK_COMMIT: {win_cm}")
    # Linux build job exists on ubuntu-22.04 with release defines, ABI check, and Linux staging
    m_linux = re.search(r"(?ms)^  build-linux:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    check(m_linux is not None, "netplay-release: has build-linux job")
    lj = m_linux.group(1) if m_linux else ""
    check("ubuntu-22.04" in lj and "ubuntu-24.04" not in lj, "netplay-release build-linux: defaults to ubuntu-22.04 (never 24.04)")
    check("glslc" not in lj, "netplay-release build-linux: does not install Ubuntu-24.04-only glslc on 22.04")
    check("libc++-23-dev" in lj and "libc++abi-23-dev" in lj and "-stdlib=libc++" in lj,
          "netplay-release build-linux: uses Clang 23 libc++ (supports C++23 <format> with zero GLIBCXX dep)")
    check("-DREXGLUE_ENABLE_TRACY=OFF" in lj,
          "netplay-release build-linux: disables Tracy in Release so POST_BUILD does not require libTracyClient.so")
    check("cmake --preset linux-amd64-release" in lj
          and "-DDOA4_RPO_RELEASE=ON" in lj
          and "-DDOA4_RELEASE_PORT_COMMIT=" in lj
          and "-DDOA4_RELEASE_SDK_COMMIT=" in lj
          and "-march=x86-64-v2" in lj,
          "netplay-release build-linux: configures linux-amd64-release with RPO release, commits, and x86-64-v2")
    check("tools/pgo_source_id.py check --platform linux --sdk-from pin" in lj
          and '-fprofile-use=${pgo_prof}' in lj
          and '-march=x86-64-v2${PGO_USE}' in lj
          and '-stdlib=libc++${PGO_USE}' in lj,
          "netplay-release build-linux: gates Linux PGO on pgo_source_id.py --platform linux")
    check("readelf" in lj and "--version-info" in lj and "2.35" in lj and "3.4.30" in lj,
          "netplay-release build-linux: checks GLIBC <= 2.35 and GLIBCXX <= 3.4.30")
    check('["ldd", t]' in lj,
          "netplay-release build-linux: runs ldd across dead_or_alive_4 and all bundled .so modules")
    check("tools/release_stage_linux.py" in lj and "release-staging-linux" in lj,
          "netplay-release build-linux: stages with release_stage_linux.py and uploads release-staging-linux")
    # publish job waits for build-linux and uploads both Windows and Linux staged assets
    m_pub = re.search(r"(?ms)^  publish:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    pj = m_pub.group(1) if m_pub else ""
    check("build-linux" in pj and "release-staging-linux" in pj and "staging-linux" in pj,
          "netplay-release publish: needs build-linux, downloads release-staging-linux, and uploads staging-linux")
    check("build-macos" not in pj and "build-macos:" not in t,
          "netplay-release: does not block Windows/Linux releases on GitHub macOS runner queue (handled by macos-attach.yml)")
    # macos-attach.yml handles macOS release builds non-blockingly, restricts runners to Xcode 26+ Apple Silicon,
    # verifies SHA256SUMS before upload, and auto-retries only on GitHub hosted runner acquisition timeouts.
    ma = read(os.path.join(REPO, ".github", "workflows", "macos-attach.yml")).decode("utf-8").replace("\r\n", "\n")
    check("types: [published]" in ma and "workflow_dispatch:" in ma,
          "macos-attach: runs automatically on published releases and supports manual workflow_dispatch retries")
    check("sha256sum -c" in ma and "gh release upload" in ma and "--clobber" in ma,
          "macos-attach: verifies SHA256SUMS-macos.txt before uploading assets with --clobber")
    check("macos-14" not in ma and "macos-15" not in ma,
          "macos-attach: drops retired macos-14 and Xcode-16.4-incompatible macos-15 runner labels")
    check("macos-latest" in ma and "macos-26" in ma,
          "macos-attach: allows only verified Apple Silicon Xcode 26+ runners (macos-latest, macos-26)")
    m_retry = re.search(r"(?ms)^  retry-on-queue-timeout:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", ma)
    check(m_retry is not None, "macos-attach: has retry-on-queue-timeout job")
    rj = m_retry.group(1) if m_retry else ""
    check("actions: write" in rj and "checks: read" in rj and "contents: read" in rj and "contents: write" not in rj,
          "macos-attach retry: has actions: write + checks: read + contents: read (never contents: write)")
    check("GENERATED_READ_KEY" not in rj, "macos-attach retry: never sees GENERATED_READ_KEY")
    check("tools/macos_retry_check.py" in rj and "gh workflow run macos-attach.yml" in rj,
          "macos-attach retry: delegates decision to tools/macos_retry_check.py and dispatches macos-attach.yml")
    check("max_attempts" in rj.lower() or "--max-attempts" in rj,
          "macos-attach retry: enforces explicit max-attempts cap")


def test_cloth_fast_reference(root):
    # cloth_fast_host_test.cpp compares src/doa4_cloth_native.h with a copy of the recompiled functions it replaces: the
    # copy must be what generated/ holds now, or the test proves nothing about the game.
    maker = os.path.join(HOST, "make_cloth_fast_reference.py")
    p = subprocess.run([sys.executable, "-I", maker, "--check"], capture_output=True, text=True)
    check(p.returncode == 0, f"cloth_fast: the reference text matches generated/default: {p.stdout}{p.stderr}")
    # a maker whose --check cannot fail would pass here for ever: one changed operation in a copy of the tree's layout
    host = os.path.join(root, "tests", "host")
    os.makedirs(host)
    shutil.copy(maker, host)
    shutil.copytree(os.path.join(REPO, "generated", "default"), os.path.join(root, "generated", "default"),
                    ignore=lambda d, names: [n for n in names if "_recomp." not in n])
    inc = read(os.path.join(HOST, "cloth_fast_reference.inc"))
    bad = inc.replace(b"simde_mm_min_ps", b"simde_mm_max_ps", 1)
    check(bad != inc, "cloth_fast: the changed copy differs")
    with open(os.path.join(host, "cloth_fast_reference.inc"), "wb") as f:
        f.write(bad)
    p = subprocess.run([sys.executable, "-I", os.path.join(host, os.path.basename(maker)), "--check"], capture_output=True, text=True)
    check(p.returncode == 1 and "is not what" in p.stderr, f"cloth_fast: a stale reference is refused: {p.returncode} {p.stderr}")


def test_macos_install_names(root):
    # otool -L lists LC_ID_DYLIB before the actual dependencies. A copied
    # Homebrew dylib must get a portable ID, then a valid signature.
    from pathlib import Path
    from unittest.mock import patch, call
    module = load("release_stage_macos")
    binary = Path(root) / "libMoltenVK.dylib"
    with patch.object(module, "run", return_value=f"{binary}:\n/opt/homebrew/opt/molten-vk/lib/libMoltenVK.dylib"), \
         patch.object(module.subprocess, "check_call") as commands:
        module.normalize_bundled_install_name(binary)
        check(commands.call_args_list == [
            call(["install_name_tool", "-id", "@rpath/libMoltenVK.dylib", str(binary)]),
            call(["codesign", "--force", "--sign", "-", str(binary)]),
            call(["codesign", "--verify", "--strict", str(binary)])
        ], "macOS: Homebrew install ID relocated and re-signed")
    with patch.object(module, "run", return_value=f"{binary}:\n@rpath/libMoltenVK.dylib"), \
         patch.object(module.subprocess, "check_call") as commands:
        module.normalize_bundled_install_name(binary)
        check(not commands.called, "macOS: portable library left untouched")
    with patch.object(module, "run", return_value=f"{binary}:\n/opt/homebrew/lib/unrelated.dylib"), \
         patch.object(module.subprocess, "check_call") as commands:
        try:
            module.normalize_bundled_install_name(binary)
            check(False, "macOS: mismatched library ID must fail")
        except ValueError:
            check(not commands.called, "macOS: mismatched library ID rejected without modification")
    runtime = Path(root) / "runtime"
    runtime.mkdir()
    exe = runtime / "dead_or_alive_4"
    (runtime / "librexbase.dylib").touch()
    with patch.object(module, "runtime_search_paths", return_value=["@executable_path"]):
        with patch.object(module, "run", return_value=f"{exe}:\n@rpath/librexbase.dylib (compatibility version 1.0.0)"):
            module.verify_dependencies(exe, runtime, ["@executable_path"])
            check(True, "macOS: dependency resolves in packaged runtime")
        with patch.object(module, "run", return_value=f"{exe}:\n@loader_path/not-present/librexbase.dylib (compatibility version 1.0.0)"):
            try:
                module.verify_dependencies(exe, runtime, ["@executable_path"])
                check(False, "macOS: wrong relative path must fail despite matching basename")
            except ValueError:
                check(True, "macOS: incorrect actual path rejected")
        with patch.object(module, "run", return_value=f"{exe}:\n/opt/homebrew/lib/librexbase.dylib (compatibility version 1.0.0)"):
            try:
                module.verify_dependencies(exe, runtime, ["@executable_path"])
                check(False, "macOS: actual host load command must fail")
            except ValueError:
                check(True, "macOS: actual host dependency rejected")


def test_macos_metal_only_archive(root):
    # The SDL_GPU native renderer uses the null Xenos driver. Old builds
    # may still contain legacy Vulkan/Metal Xenos modules and converter
    # libraries; neither stale nor clean archives should include them.
    from pathlib import Path
    import tarfile
    from unittest.mock import patch
    module = load("release_stage_macos")
    fake = Path(root) / "source"
    build = Path(root) / "build"
    build.mkdir()
    required = {"dead_or_alive_4", "libSDL3.0.dylib", "librexapp.dylib",
                "librexbase.dylib", "librexgpu.dylib", "librexgpu-xenos-null.dylib",
                "librexui-sdl3.dylib", "librexhid-sdl3.dylib", "librexapu-sdl3.dylib"}
    stale_modules = {"librexgpu-xenos-vulkan.dylib", "librexgpu-xenos-metal.dylib",
                     "libdxilconv.dylib", "libmetalirconverter.dylib"}
    for name in required | stale_modules:
        (build / name).touch()
    stale = build / "vulkan/lib"
    stale.mkdir(parents=True)
    (stale / "libvulkan.1.dylib").touch()
    (stale / "libMoltenVK.dylib").touch()
    icd = build / "vulkan/share/vulkan/icd.d/MoltenVK_icd.json"
    icd.parent.mkdir(parents=True)
    icd.touch()
    for name in (
        "tools/run_macos.sh", "Play DOA4 macOS.command", "LICENSE", "THIRD_PARTY_NOTICES.md",
        "out/sdk-source/rexglue-sdk/LICENSE",
        "out/sdk-source/rexglue-sdk/docs/licenses/NOTICE",
        "out/sdk-source/rexglue-sdk/thirdparty/sample/LICENSE",
        "out/sdk-source/DirectXShaderCompiler/LICENSE.TXT",
        "out/sdk-source/DirectXShaderCompiler/ThirdPartyNotices.txt",
        "out/sdk-source/metal-shader-converter/include/LICENSE.txt",
        "out/sdk-source/metal-shader-converter/include/Acknowledgements.rtf",
    ):
        path = fake / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()
    for suffix in ("stale", "clean"):
        out = Path(root) / suffix
        if suffix == "clean":
            for name in stale_modules:
                (build / name).unlink()
            shutil.rmtree(build / "vulkan")
        with patch.object(module, "ROOT", fake), \
             patch.object(module, "runtime_search_paths", return_value=["@loader_path"]), \
             patch.object(module, "run", return_value="arm64"), \
             patch.object(module, "normalize_bundled_install_name"), \
             patch.object(module, "relocate_sdk_search_paths"), \
             patch.object(module, "verify_dependencies"):
            module.stage(build, out, "macos-alpha-v0.4.48", "a" * 40, "b" * 40)
        archive = next(out.glob("*.tar.gz"))
        with tarfile.open(archive) as tf:
            names = tf.getnames()
        check(required <= {Path(n).name for n in names},
              f"macOS {suffix}: executable, SDL_GPU runtime and null Xenos driver included")
        check(not any("/vulkan/" in n or n.endswith("/vulkan") or
                      Path(n).name.startswith(("librexgpu-xenos-vulkan", "librexgpu-xenos-metal")) or
                      Path(n).name in stale_modules | {"libMoltenVK.dylib", "libvulkan.1.dylib"}
                      for n in names),
              f"macOS {suffix}: no legacy Xenos GPU modules, Vulkan runtime or shader converters")


def test_macos_attach_retry(root):
    """tools/macos_retry_check.py retries ONLY when build-macos / build failed to acquire a hosted runner."""
    mod = load("macos_retry_check")
    tag = "alpha-v0.4.50"
    want_archive = f"DOA4-{tag}-macOS-arm64.tar.gz"
    want_sums = "SHA256SUMS-macos.txt"

    def jobs_payload(resolve_conc="success", build_conc="cancelled", runner_id=0, steps=None, attach_conc="skipped"):
        return [
            {"id": 101, "name": "resolve", "status": "completed", "conclusion": resolve_conc, "runner_id": 10, "steps": [{"name": "a"}]},
            {"id": 202, "name": "build-macos / build", "status": "completed", "conclusion": build_conc,
             "runner_id": runner_id, "steps": [] if steps is None else steps},
            {"id": 303, "name": "attach", "status": "completed", "conclusion": attach_conc, "runner_id": None, "steps": []},
        ]

    queue_ann = {
        202: [
            "The job was not acquired by Runner of type hosted even after multiple attempts",
            "Due to capacity constraints, jobs targeting macOS arm64 runners may experience longer queue times.",
        ]
    }
    # 1. Genuine hosted runner acquisition timeout -> retry
    ok, reason = mod.should_retry(jobs_payload(), queue_ann, ["DOA4-alpha-v0.4.50-Windows-x64.zip"], tag, attempt=1, max_attempts=24)
    check(ok, f"macos_retry_check: genuine queue timeout retries: {reason}")
    ok_none, reason = mod.should_retry(jobs_payload(runner_id=None), queue_ann, [], tag, attempt=7, max_attempts=24)
    check(ok_none, f"macos_retry_check: runner_id=None queue timeout retries: {reason}")
    # 2. Real compile failure (like macos-15 xboxkrnl_crypt.cpp) -> MUST NOT retry
    compile_ann = {202: ["Process completed with exit code 1.", "Due to capacity constraints, jobs targeting macOS arm64 runners may experience longer queue times."]}
    ok, reason = mod.should_retry(jobs_payload(build_conc="failure", runner_id=1000000780, steps=[{"name": "build"}]), compile_ann, [], tag, attempt=1, max_attempts=24)
    check(not ok and "cancelled" in reason.lower(), f"macos_retry_check: real compile failure does not retry: {reason}")
    # 3. Retired / unsupported runner label (like macos-14) -> MUST NOT retry
    unsup_ann = {202: ["The configuration 'macos-14-arm64-us-default' is not supported"]}
    ok, reason = mod.should_retry(jobs_payload(), unsup_ann, [], tag, attempt=1, max_attempts=24)
    check(not ok and "annotation" in reason.lower(), f"macos_retry_check: unsupported runner does not retry: {reason}")
    # 4. Manual human cancel (no 'not acquired by runner' annotation) -> MUST NOT retry
    ok, reason = mod.should_retry(jobs_payload(), {202: []}, [], tag, attempt=1, max_attempts=24)
    check(not ok, f"macos_retry_check: manual cancel without runner annotation does not retry: {reason}")
    # 5. Runner was assigned or steps ran despite cancel -> MUST NOT retry
    ok, reason = mod.should_retry(jobs_payload(runner_id=999), queue_ann, [], tag, attempt=1, max_attempts=24)
    check(not ok, f"macos_retry_check: assigned runner does not retry: {reason}")
    ok, reason = mod.should_retry(jobs_payload(steps=[{"name": "Set up job"}]), queue_ann, [], tag, attempt=1, max_attempts=24)
    check(not ok, f"macos_retry_check: job with executed steps does not retry: {reason}")
    # 6. Attempt cap reached -> MUST NOT retry
    ok, reason = mod.should_retry(jobs_payload(), queue_ann, [], tag, attempt=24, max_attempts=24)
    check(not ok and "max" in reason.lower(), f"macos_retry_check: attempt cap stops retries: {reason}")
    ok, reason = mod.should_retry(jobs_payload(), queue_ann, [], tag, attempt=0, max_attempts=24)
    check(not ok, f"macos_retry_check: invalid attempt 0 refused: {reason}")
    # 7. Release already has macOS assets -> MUST NOT retry
    ok, reason = mod.should_retry(jobs_payload(), queue_ann, [want_archive, want_sums], tag, attempt=1, max_attempts=24)
    check(not ok and "already" in reason.lower(), f"macos_retry_check: already-attached assets stop retries: {reason}")
    # 8. resolve failed or attach failed or build succeeded -> MUST NOT retry
    ok, reason = mod.should_retry(jobs_payload(resolve_conc="failure"), queue_ann, [], tag, attempt=1, max_attempts=24)
    check(not ok, f"macos_retry_check: resolve failure does not retry: {reason}")
    ok, reason = mod.should_retry(jobs_payload(attach_conc="failure"), queue_ann, [], tag, attempt=1, max_attempts=24)
    check(not ok, f"macos_retry_check: attach failure does not retry: {reason}")
    ok, reason = mod.should_retry(jobs_payload(build_conc="success", runner_id=999, steps=[{"name": "ok"}]), {202: []}, [], tag, attempt=1, max_attempts=24)
    check(not ok, f"macos_retry_check: succeeded build does not retry: {reason}")
    # 9. Invalid tag refused
    ok, reason = mod.should_retry(jobs_payload(), queue_ann, [], "not-a-tag", attempt=1, max_attempts=24)
    check(not ok, f"macos_retry_check: invalid tag refused: {reason}")


def test_ci_shard_ninja(root):
    """tools/ci_shard_ninja.py partitions compile objects cleanly, merges shard logs/deps, and wires netplay-release.yml."""
    mod = load("ci_shard_ninja")
    # 1. Shard spec parsing & POSIX absolute path preservation
    check(mod.parse_shard_spec("sdk-tp") == ("sdk-tp", 1, 1), "ci_shard_ninja: sdk-tp parses as 1/1")
    check(mod.parse_shard_spec("host-2of3") == ("host", 2, 3), "ci_shard_ninja: host-2of3 parses as 2/3")
    check(mod.norm_path("/home/runner/work/build/foo.h") == "/home/runner/work/build/foo.h",
          "ci_shard_ninja: norm_path preserves leading slash on POSIX absolute paths")
    check(mod.norm_path("./sub/a.o") == "sub/a.o", "ci_shard_ninja: norm_path strips leading ./")
    check(mod.classify_output("CMakeFiles/doa4_fpu_dispatch.dir/src/doa4_fpu_v3.cpp.obj") == "host",
          "ci_shard_ninja: doa4_fpu_dispatch compiles in host shard")
    for bad in ("unknown", "host-0of2", "host-3of2", "host-1of0"):
        got = None
        try:
            mod.parse_shard_spec(bad)
        except ValueError:
            got = "ValueError"
        check(got == "ValueError", f"ci_shard_ninja: rejects invalid shard spec {bad!r}")
    # 2. Target-grouped sdk-rex bin-packing keeps each target's objects together and disjoint
    fake_groups = {
        "sdk-tp": ["rexglue-sdk/thirdparty/a/CMakeFiles/a.dir/x.c.obj"],
        "sdk-rex": [
            "rexglue-sdk/src/kernel/CMakeFiles/rexkernel.dir/a.cpp.obj",
            "rexglue-sdk/src/kernel/CMakeFiles/rexkernel.dir/b.cpp.obj",
            "rexglue-sdk/src/base/CMakeFiles/rexbase.dir/c.cpp.obj",
            "rexglue-sdk/src/base/CMakeFiles/rexbase.dir/d.cpp.obj",
        ],
        "host": [f"CMakeFiles/dead_or_alive_4_common.dir/src/f{i}.cpp.obj" for i in range(6)],
        "recomp": [f"CMakeFiles/dead_or_alive_4_recompiled.dir/r{i}.cpp.obj" for i in range(4)],
    }
    s1 = set(mod.select_shard_objects(fake_groups, "sdk-rex-1of2"))
    s2 = set(mod.select_shard_objects(fake_groups, "sdk-rex-2of2"))
    check(s1.isdisjoint(s2) and (s1 | s2) == set(fake_groups["sdk-rex"]),
          f"ci_shard_ninja: sdk-rex 2-way split is disjoint and complete: {s1}, {s2}")
    t1 = {mod.target_key(p) for p in s1}
    t2 = {mod.target_key(p) for p in s2}
    check(t1.isdisjoint(t2), f"ci_shard_ninja: sdk-rex never splits a PCH target across shards: {t1}, {t2}")
    # 3. Workflow wiring for sharded cloud CI (preserving self-hosted bypass)
    t = workflow_text()
    for job_name in ("build-win-compile", "build-linux-compile"):
        m = re.search(rf"(?ms)^  {job_name}:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
        check(m is not None, f"netplay-release: has {job_name} job")
        jb = m.group(1) if m else ""
        check("vars.USE_SELF_HOSTED_BUILD != 'true'" in jb, f"netplay-release {job_name}: skipped on self-hosted runners")
        check("tools/ci_shard_ninja.py build" in jb, f"netplay-release {job_name}: runs ci_shard_ninja.py build")
    m_win = re.search(r"(?ms)^  build:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    m_lin = re.search(r"(?ms)^  build-linux:\n(.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", t)
    wj = m_win.group(1) if m_win else ""
    lj = m_lin.group(1) if m_lin else ""
    check("tools/ci_shard_ninja.py merge" in wj and "shard-win-*" in wj,
          "netplay-release build: downloads shard-win-* and runs ci_shard_ninja.py merge")
    check("tools/ci_shard_ninja.py merge" in lj and "shard-linux-*" in lj,
          "netplay-release build-linux: downloads shard-linux-* and runs ci_shard_ninja.py merge")
    # 4. End-to-end synthetic multi-shard build + merge when ninja is available on this machine
    ninja = shutil.which("ninja")
    if not ninja and os.name == "nt":
        vsw = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
        if os.path.isfile(vsw):
            vs = subprocess.run([vsw, "-latest", "-products", "*", "-property", "installationPath"],
                                capture_output=True, text=True).stdout.strip()
            cand = os.path.join(vs, "Common7", "IDE", "CommonExtensions", "Microsoft", "CMake", "Ninja", "ninja.exe")
            if os.path.isfile(cand):
                ninja = cand
    if ninja:
        ws = os.path.join(root, "shard_ws")
        shards_dir = os.path.join(root, "shards")
        os.makedirs(shards_dir, exist_ok=True)
        py = sys.executable.replace("\\", "/")
        ext = ".obj" if os.name == "nt" else ".o"
        deps_block = (
            "  deps = msvc\n  msvc_deps_prefix = Note: including file: \n"
            if os.name == "nt" else
            "  depfile = $out.d\n  deps = gcc\n"
        )
        cc_cmd = (
            f'"{py}" -c "import os,sys; os.makedirs(os.path.dirname(sys.argv[1]),exist_ok=True); '
            f'open(sys.argv[1],\'wb\').write(b\'O\'); print(\'Note: including file: hdr.h\')" $out'
            if os.name == "nt" else
            f'"{py}" -c "import os,sys; os.makedirs(os.path.dirname(sys.argv[1]),exist_ok=True); '
            f'open(sys.argv[1],\'wb\').write(b\'O\'); open(sys.argv[1]+\'.d\',\'w\').write(sys.argv[1]+\': hdr.h\\n\')" $out'
        )
        bn = (
            f"rule CUSTOM_COMMAND\n"
            f'  command = "{py}" -c "import os,sys; os.makedirs(os.path.dirname(sys.argv[1]),exist_ok=True); open(sys.argv[1],\'w\').write(\'g\')" $out\n'
            f"rule CXX_COMPILER__dead_or_alive_4_common_unscanned_Release\n"
            f"  command = {cc_cmd}\n  description = Building CXX object $out\n{deps_block}"
            f"rule CXX_EXECUTABLE_LINKER__dead_or_alive_4_Release\n"
            f'  command = "{py}" -c "import sys; open(sys.argv[1],\'wb\').write(b\'E\')" $out\n'
            f"  description = Linking CXX executable $out\n"
            f"build rollback_gen/gen.cpp: CUSTOM_COMMAND hdr.h\n"
            f"build CMakeFiles/dead_or_alive_4_common.dir/a.cpp{ext}: CXX_COMPILER__dead_or_alive_4_common_unscanned_Release rollback_gen/gen.cpp\n"
            f"build CMakeFiles/dead_or_alive_4_common.dir/b.cpp{ext}: CXX_COMPILER__dead_or_alive_4_common_unscanned_Release hdr.h\n"
            f"build dead_or_alive_4: CXX_EXECUTABLE_LINKER__dead_or_alive_4_Release "
            f"CMakeFiles/dead_or_alive_4_common.dir/a.cpp{ext} CMakeFiles/dead_or_alive_4_common.dir/b.cpp{ext}\n"
        )
        for sh in ("host-1of2", "host-2of2"):
            shutil.rmtree(ws, ignore_errors=True)
            os.makedirs(ws, exist_ok=True)
            write(os.path.join(ws, "hdr.h"), b"// h\n")
            write(os.path.join(ws, "build.ninja"), bn.encode("utf-8"))
            rc, out = run(os.path.join(TOOLS, "ci_shard_ninja.py"), "build", "--ninja", ninja,
                          "--build-dir", ws, "--shard", sh, "--jobs", "2",
                          "--out", os.path.join(shards_dir, sh, "shard.tar"),
                          "--targets", "dead_or_alive_4")
            check(rc == 0, f"ci_shard_ninja build {sh}: rc={rc}\n{out}")
        shutil.rmtree(ws, ignore_errors=True)
        os.makedirs(ws, exist_ok=True)
        write(os.path.join(ws, "hdr.h"), b"// h\n")
        write(os.path.join(ws, "build.ninja"), bn.encode("utf-8"))
        rc, out = run(os.path.join(TOOLS, "ci_shard_ninja.py"), "merge", "--ninja", ninja,
                      "--build-dir", ws, "--shards-dir", shards_dir, "--fail-on-recompile",
                      "--targets", "dead_or_alive_4")
        check(rc == 0 and "(0 compiles," in out, f"ci_shard_ninja merge: 0 compiles expected: rc={rc}\n{out}")
        p_link = subprocess.run([ninja, "-C", ws, "dead_or_alive_4"], capture_output=True, text=True)
        check(p_link.returncode == 0 and "Building CXX" not in p_link.stdout and "Linking CXX" in p_link.stdout,
              f"ci_shard_ninja link after merge: links with 0 compiles: rc={p_link.returncode}\n{p_link.stdout}")


def main():
    tests = [(n, f) for n, f in sorted(globals().items()) if n.startswith("test_") and callable(f)]
    # RELEASE_TOOLS_ONLY=<prefix>[,<prefix>...] runs only the tests whose names start with one of them (mutation
    # probes); the full run stays the default, and the line below says what ran so counts compare like with like
    only = [p for p in os.environ.get("RELEASE_TOOLS_ONLY", "").split(",") if p]
    if only:
        tests = [(n, f) for n, f in tests if any(n.startswith(p) for p in only)]
        print(f"selected {len(tests)} tests: {','.join(n for n, _ in tests)}")
    global failures
    for name, fn in tests:
        root = tempfile.mkdtemp(prefix="release_tools_")
        before = failures
        try:
            fn(root)
        except Exception:
            failures += 1
            print("FAIL", name, "raised:")
            traceback.print_exc()
        finally:
            shutil.rmtree(root, ignore_errors=True)
        if failures > before:
            print(f"FAILED TEST {name}: {failures - before} failures")
    print(f"{checks} checks, {failures} failures")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
