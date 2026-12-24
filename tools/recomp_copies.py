"""Helpers for the tools that copy a game function's generated body verbatim and add whole lines ending in a marker
comment (tools/make_mode_select_copies.py, tools/make_pc_settings_copies.py): find a function's body in
generated/default, give each line its guest address (PowerPC comment lines counted from the function's start,
re-synchronised at every loc_ label), and insert lines before or after named instructions, refusing when an anchor's
comment is not the instruction expected.
"""

import glob
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script's folder off the path
from generated_bodies import fold_register_locals  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
GENERATED = os.path.join(ROOT, "generated", "default")


def generated_body(func):
    """The body as the copies in src write it: register locals back in ctx (tools/generated_bodies.py)."""
    header = f"DEFINE_REX_FUNC(sub_{func}) {{"
    for path in sorted(glob.glob(os.path.join(GENERATED, "dead_or_alive_4_recomp.*.cpp"))):
        with open(path, encoding="utf-8", newline="") as f:
            lines = f.read().replace("\r\n", "\n").split("\n")
        if header in lines:
            i = lines.index(header) + 1
            out = []
            while lines[i] != "}":
                out.append(lines[i])
                i += 1
            return fold_register_locals(out)
    raise SystemExit(f"sub_{func}: not in generated/default")


def addresses(func, body):
    """For each body line: the guest address of its instruction comment, or None."""
    a = int(func, 16)
    out = []
    for line in body:
        label = re.match(r"loc_([0-9A-F]+):$", line)
        if label:
            a = int(label.group(1), 16)
            out.append(None)
            continue
        if re.match(r"\t// ", line):
            out.append(a)
            a += 4
        else:
            out.append(None)
    return out


def apply(func, edits):
    body = generated_body(func)
    addr = addresses(func, body)
    inserts = {}
    for where, at, expect, new in edits:
        hits = [i for i, x in enumerate(addr) if x == at]
        if len(hits) != 1 or body[hits[0]].strip() != "// " + expect:
            got = body[hits[0]].strip() if len(hits) == 1 else f"{len(hits)} lines"
            raise SystemExit(f"sub_{func} {at:#010x}: expected {expect!r}, found {got!r}")
        i = hits[0]
        if where == "after":
            i += 1
            while i < len(body) and not re.match(r"\t// |loc_[0-9A-F]+:$", body[i]):
                i += 1
        inserts.setdefault(i, []).extend("\t" + line for line in new)
    out = []
    for i, line in enumerate(body):
        out.extend(inserts.get(i, []))
        out.append(line)
    return out
