"""Generate src/doa4_acc_recipe_disc.inc from a DOAX2 itm.afs archive.

Usage:
    py -3 -I tools/gen_acc_recipe.py PATH/TO/itm.afs src/doa4_acc_recipe_disc.inc
"""

import argparse
import hashlib
import os
import struct
import sys

_PREFIX_TO_CAT = (
    ("acc_hea_", "kHead", 0),
    ("acc_fac_", "kEyes", 1),
    ("acc_ank_", "kFeet", 2),
)

_EXPECTED_COUNTS = {
    "kHead": (40, 11),
    "kEyes": (36, 15),
    "kFeet": (18, 11),
}

# itm.afs entry 70/71 (swimming goggles) carries the truncated "acc_hea_" prefix
# even though it sits inside the acc_fac_ eyewear block (indices 36..107).
_EYES_OVERRIDE_INDICES = {70}

# Hat/cap/visor designs excluded from the head catalogue for now (full-crown hats that
# require hair-tuck geometry). Kept head items are side ornaments/flowers, flower crown,
# tiaras, and crowns (40 items across 11 designs).
_EXCLUDED_HEAD_INDICES = (
    set(range(118, 160, 2))   # Baseball caps, berets/newsboy caps, floppy bucket hats (21 items)
    | set(range(206, 222, 2)) # Striped/floral bucket hats, captain/sailor caps (8 items)
    | set(range(240, 254, 2)) # Wide-brim straw hats, sun visors (7 items)
    | set(range(260, 268, 2)) # Cowboy hats (4 items)
)


def read_afs(path):
    """Parse an AFS archive and return (file_obj, entries, names)."""
    f = open(path, "rb")
    hdr = f.read(8)
    if hdr[:4] != b"AFS\0":
        raise ValueError(f"{path}: expected AFS\\0 header, got {hdr[:4]!r}")
    count = struct.unpack_from("<I", hdr, 4)[0]
    tab = f.read(8 * count + 8)
    entries = [struct.unpack_from("<II", tab, 8 * i) for i in range(count)]
    nt_off, nt_size = struct.unpack_from("<II", tab, 8 * count)
    if nt_off == 0 and entries:
        first_off = min(off for off, _ in entries if off)
        f.seek(first_off - 8)
        nt_off, nt_size = struct.unpack("<II", f.read(8))
    names = [""] * count
    if nt_off and nt_size >= 0x30 * count:
        f.seek(nt_off)
        nt = f.read(nt_size)
        for i in range(count):
            raw = nt[0x30 * i : 0x30 * i + 32]
            names[i] = raw.split(b"\0", 1)[0].decode("ascii", "replace")
    return f, entries, names


def xpr2_mdlgeo_obj_count(tpr_bytes):
    """Return MdlGeo object count from a DOAX2 XPR2 .tpr blob."""
    if tpr_bytes[:4] != b"XPR2":
        raise ValueError(f"Expected XPR2 magic, got {tpr_bytes[:4]!r}")
    _hs, _ds = struct.unpack_from(">II", tpr_bytes, 4)
    res_count = struct.unpack_from(">I", tpr_bytes, 12)[0]
    for i in range(res_count):
        base = 16 + i * 16
        rtype = tpr_bytes[base : base + 4]
        off = struct.unpack_from(">I", tpr_bytes, base + 4)[0]
        if rtype == b"USER":
            chunk_off = 12 + off
            magic = tpr_bytes[chunk_off : chunk_off + 8].split(b"\0", 1)[0]
            if magic == b"MdlGeo":
                return struct.unpack_from(">I", tpr_bytes, chunk_off + 0x14)[0]
    raise ValueError("MdlGeo USER chunk not found in XPR2 .tpr")


def cat_girl0_tx(cat_bytes):
    """Return girl 0 attachment X translation from a DOAX2 .cat blob."""
    if cat_bytes[:4] != b"CAT\0":
        raise ValueError(f"Expected CAT\\0 magic, got {cat_bytes[:4]!r}")
    if len(cat_bytes) < 0x1C + 4 + 13 * 4:
        raise ValueError(f".cat too short ({len(cat_bytes)} bytes)")
    return struct.unpack_from(">f", cat_bytes, 0x1C + 4 + 12 * 4)[0]


def sha1_hex(data):
    digest = hashlib.sha1(data).hexdigest()
    if len(digest) != 40:
        raise AssertionError(f"Unexpected SHA-1 length: {len(digest)}")
    return digest


def extract_recipes(itm_afs_path):
    """Extract and group all 134 DOAX2 head/eyes/feet accessories from itm.afs."""
    by_cat = {cat_name: [] for _, cat_name, _ in _PREFIX_TO_CAT}
    f, entries, names = read_afs(itm_afs_path)
    try:
        for i in range(0, len(entries) - 1, 2):
            name = names[i]
            matched = None
            if i in _EYES_OVERRIDE_INDICES:
                matched = "kEyes"
            else:
                for prefix, cat_name, _ in _PREFIX_TO_CAT:
                    if name.startswith(prefix):
                        matched = cat_name
                        break
            if matched is None:
                continue
            if matched == "kHead" and i in _EXCLUDED_HEAD_INDICES:
                continue

            tpr_off, tpr_size = entries[i]
            cat_off, cat_size = entries[i + 1]
            f.seek(tpr_off)
            tpr_bytes = f.read(tpr_size)
            f.seek(cat_off)
            cat_bytes = f.read(cat_size)
            if len(tpr_bytes) != tpr_size or len(cat_bytes) != cat_size:
                raise ValueError(f"Truncated read around itm.afs index {i}")

            obj_count = xpr2_mdlgeo_obj_count(tpr_bytes)
            tx = cat_girl0_tx(cat_bytes)
            by_cat[matched].append(
                {
                    "cat_name": matched,
                    "tpr_index": i,
                    "tpr_size": tpr_size,
                    "tpr_sha1": sha1_hex(tpr_bytes),
                    "cat_index": i + 1,
                    "cat_size": cat_size,
                    "cat_sha1": sha1_hex(cat_bytes),
                    "obj_count": obj_count,
                    "cat_tx": tx,
                }
            )
    finally:
        f.close()

    records = []
    for _, cat_name, _ in _PREFIX_TO_CAT:
        items = by_cat[cat_name]
        # Group contiguous color variants sharing the same base geometry (.tpr size & object count).
        groups = []
        for item in items:
            key = (item["tpr_size"], item["obj_count"])
            if not groups or groups[-1]["key"] != key:
                groups.append({"key": key, "items": [item]})
            else:
                groups[-1]["items"].append(item)

        exp_items, exp_designs = _EXPECTED_COUNTS[cat_name]
        if len(items) != exp_items or len(groups) != exp_designs:
            raise AssertionError(
                f"{cat_name}: got {len(items)} items / {len(groups)} designs, "
                f"expected {exp_items} / {exp_designs}"
            )

        local_id = 0
        for design_id, grp in enumerate(groups, 1):
            color_count = len(grp["items"])
            # Centered headwear/goggles/crowns/tiaras (|tx| < 0.05) can knock off;
            # side-mounted small hair ornaments (|tx| >= 0.05) stay pinned.
            if cat_name == "kEyes":
                knockoff = True
            elif cat_name == "kFeet":
                knockoff = False
            else:
                knockoff = abs(grp["items"][0]["cat_tx"]) < 0.05

            for color_id, item in enumerate(grp["items"], 1):
                local_id += 1
                records.append(
                    {
                        "id": local_id,
                        "cat_name": cat_name,
                        "design_id": design_id,
                        "color_id": color_id,
                        "color_count": color_count,
                        "knockoff": knockoff,
                        **item,
                    }
                )
    return records


def format_inc(records):
    n_head = sum(1 for r in records if r["cat_name"] == "kHead")
    n_eyes = sum(1 for r in records if r["cat_name"] == "kEyes")
    n_feet = sum(1 for r in records if r["cat_name"] == "kFeet")
    lines = [
        "// Included inside doa4::acc's anonymous namespace in doa4_acc_recipe.cpp.",
        f"// Auto-generated by tools/gen_acc_recipe.py from itm.afs ({len(records)} entries: {n_head} Head, {n_eyes} Eyes, {n_feet} Feet).",
        "constexpr AccessoryRecipe kDiscAccessories[] = {",
    ]
    for r in records:
        ko = "true" if r["knockoff"] else "false"
        lines.append(
            f'    {{{r["id"]}, Category::{r["cat_name"]}, {r["design_id"]}, {r["color_id"]}, {r["color_count"]}, {ko}, '
            f'{{suitconv::ArcId::kItm, {r["tpr_index"]}, {r["tpr_size"]}, "{r["tpr_sha1"]}"}}, '
            f'{{suitconv::ArcId::kItm, {r["cat_index"]}, {r["cat_size"]}, "{r["cat_sha1"]}"}}}},'
        )
    lines.append("};")
    return "\n".join(lines) + "\n"


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("itm_afs", help="Path to DOAX2 itm.afs")
    ap.add_argument("out_inc", help="Output C++ .inc file path")
    args = ap.parse_args(argv)

    records = extract_recipes(args.itm_afs)
    text = format_inc(records)
    out_dir = os.path.dirname(os.path.abspath(args.out_inc))
    os.makedirs(out_dir, exist_ok=True)
    with open(args.out_inc, "w", encoding="ascii", newline="\n") as out:
        out.write(text)
    print(f"Wrote {len(records)} accessory recipes to {args.out_inc}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
