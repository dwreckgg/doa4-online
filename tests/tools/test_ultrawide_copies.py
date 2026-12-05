"""Drift test for src/doa4_ultrawide_copies.cpp (the Xenia ultrawide and story-ending patches, doa4_ultrawide.h).

Each CopyOf_ function there is a generated body (generated/default) verbatim plus whole lines that end in `// ultrawide`
or `// story_skip`. This test fails when a copy with its marked lines removed differs from its generated body, when a copy
has no marked line, and when the file is not what tools/make_ultrawide_copies.py writes today (after a regeneration of
generated/default: run that script again).

Run: py -3 -I tests/tools/test_ultrawide_copies.py -v (from the repository root).
"""

import glob
import os
import re
import subprocess
import sys
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
GENERATED = os.path.join(ROOT, "generated", "default")
COPIES = os.path.join(ROOT, "src", "doa4_ultrawide_copies.cpp")
SCRIPT = os.path.join(ROOT, "tools", "make_ultrawide_copies.py")
MARKERS = ("  // ultrawide", "  // story_skip")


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
            return body(lines, header)
    raise AssertionError(f"{name}: not in generated/default")


class UltrawideCopies(unittest.TestCase):
    def setUp(self):
        self.lines = read_lines(COPIES)
        self.names = [m.group(1) for line in self.lines
                      for m in [re.match(r"static void CopyOf_(sub_[0-9A-F]+)\(PPCContext& __restrict ctx, uint8_t\* base\) \{$", line)]
                      if m]

    def test_there_are_copies(self):
        self.assertEqual(len(self.names), 12)

    def test_each_copy_is_its_generated_body_plus_marked_lines(self):
        for name in self.names:
            ours = body(self.lines, f"static void CopyOf_{name}(PPCContext& __restrict ctx, uint8_t* base) {{")
            marked = [line for line in ours if line.endswith(MARKERS)]
            self.assertTrue(marked, f"{name}: no marked line")
            rest = [line for line in ours if not line.endswith(MARKERS)]
            self.assertEqual(rest, generated_body(name), f"{name}: differs from the generated body")

    def test_file_is_the_script_output(self):
        result = subprocess.run([sys.executable, "-I", SCRIPT, "--check"], cwd=ROOT)
        self.assertEqual(result.returncode, 0, "src/doa4_ultrawide_copies.cpp is not what the script writes")


if __name__ == "__main__":
    unittest.main()
