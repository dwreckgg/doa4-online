"""Drift test for src/doa4_mode_select_copies.cpp (QUIT GAME on MODE SELECT, doa4_mode_select.h).

The CopyOf_ function there is a generated body (generated/default) verbatim plus whole lines that end in `// mode_select`.
This test fails when the copy with its marked lines removed differs from its generated body, when it has no marked line,
and when the file is not what tools/make_mode_select_copies.py writes today (after a regeneration of generated/default:
run that script again).

Run: py -3 -I tests/tools/test_mode_select_copies.py -v (from the repository root).
"""

import glob
import os
import re
import subprocess
import sys
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from generated_bodies import fold_register_locals  # noqa: E402

GENERATED = os.path.join(ROOT, "generated", "default")
COPIES = os.path.join(ROOT, "src", "doa4_mode_select_copies.cpp")
SCRIPT = os.path.join(ROOT, "tools", "make_mode_select_copies.py")
MARKER = "  // mode_select"


def read_lines(path):
    with open(path, encoding="utf-8", newline="") as f:
        return f.read().replace("\r\n", "\n").split("\n")


def body(lines, header):
    starts = [i for i, line in enumerate(lines) if line == header]
    if len(starts) != 1:
        raise AssertionError(f"{header!r}: {len(starts)} definitions")
    out = []
    i = starts[0] + 1
    while lines[i] != "}":
        out.append(lines[i])
        i += 1
    return out


def generated_body(name):
    header = f"DEFINE_REX_FUNC({name}) {{"
    for path in glob.glob(os.path.join(GENERATED, "dead_or_alive_4_recomp.*.cpp")):
        lines = read_lines(path)
        if header in lines:
            return fold_register_locals(body(lines, header))
    raise AssertionError(f"{name}: not in generated/default")


class ModeSelectCopies(unittest.TestCase):
    def setUp(self):
        self.lines = read_lines(COPIES)
        self.names = [m.group(1) for line in self.lines
                      for m in [re.match(r"static void CopyOf_(sub_[0-9A-F]+)\(PPCContext& __restrict ctx, uint8_t\* base\) \{$", line)]
                      if m]

    def test_there_is_one_copy(self):
        self.assertEqual(self.names, ["sub_8252DAB8"])

    def test_the_copy_is_its_generated_body_plus_marked_lines(self):
        for name in self.names:
            ours = body(self.lines, f"static void CopyOf_{name}(PPCContext& __restrict ctx, uint8_t* base) {{")
            marked = [line for line in ours if line.endswith(MARKER)]
            self.assertEqual(len(marked), 1, f"{name}: {len(marked)} marked lines")
            rest = [line for line in ours if not line.endswith(MARKER)]
            self.assertEqual(rest, generated_body(name), f"{name}: differs from the generated body")

    def test_the_init_hook_runs_the_copy(self):
        # sub_8252DAB8 has one hook, doa4_ta_tag_all_hooks.cpp's; it must call the copy in place of the original, or
        # QUIT GAME and PC SETTINGS leave MODE SELECT without a build error.
        with open(os.path.join(ROOT, "src", "doa4_ta_tag_all_hooks.cpp"), encoding="utf-8") as f:
            text = f.read()
        # exactly one hook in the whole of src (a second one is the linker's duplicate symbol)
        hooks_in_src = 0
        for path in glob.glob(os.path.join(ROOT, "src", "**", "*.cpp"), recursive=True):
            with open(path, encoding="utf-8", errors="replace") as f:
                hooks_in_src += len(re.findall(r"^REX_HOOK(?:_RAW)?\(sub_8252DAB8\)", f.read(), re.M))
        self.assertEqual(hooks_in_src, 1, "src must hook sub_8252DAB8 exactly once")
        hook = re.search(r"REX_HOOK_RAW\(sub_8252DAB8\) \{(.*?)\n\}", text, re.S)
        self.assertIsNotNone(hook, "doa4_ta_tag_all_hooks.cpp has no sub_8252DAB8 hook")
        self.assertIn("doa4_mode_select_init(ctx, base);", hook.group(1))
        self.assertNotIn("__imp__sub_8252DAB8", hook.group(1))

    def test_file_is_the_script_output(self):
        result = subprocess.run([sys.executable, "-I", SCRIPT, "--check"], cwd=ROOT)
        self.assertEqual(result.returncode, 0, "src/doa4_mode_select_copies.cpp is not what the script writes")


if __name__ == "__main__":
    unittest.main()
