"""DOA3 costume planner and binary metadata writers (Format 2 eyes/neck + Tag-0 knock-off preservation).

Stdlib only. Reuses sibling `doa2u_importer.heads` and stateless `.cat` cutting helpers in `doa2u_importer.split`
while applying DOA3's `PIVOT_CHARACTERS`, `NECK_CHARACTERS`, `0x2DC578` dim table (`DOA4 -> DOA3` ID translation), and
`tools/doa3_importer/data` tables.
"""
import json
import os
import struct

from . import DATA_DIR, doa3_native

if __package__ and "." in __package__:
    from ..doa2u_importer import heads, split as _doa2u_split
else:
    from doa2u_importer import heads, split as _doa2u_split

EYES_MAGIC = _doa2u_split.EYES_MAGIC
EYES_LIMIT = _doa2u_split.EYES_LIMIT
NECK_MAGIC = _doa2u_split.NECK_MAGIC
NECK_LIMIT = _doa2u_split.NECK_LIMIT
EYE_BONES = _doa2u_split.EYE_BONES
ROUTES = _doa2u_split.ROUTES
FACE_RECORDS = _doa2u_split.FACE_RECORDS
BODY_RECORDS = _doa2u_split.BODY_RECORDS
EMPTY_LAYER_CUTS = _doa2u_split.EMPTY_LAYER_CUTS
LAYER_CUTS_FORMAT = _doa2u_split.LAYER_CUTS_FORMAT

PIVOT_CHARACTERS = doa3_native.PIVOT_CHARACTERS
NECK_CHARACTERS = doa3_native.NECK_CHARACTERS

# Re-export stateless DOA4 converted .cat cutters, file encoders, and plan writer cleanly from doa2u_importer.split.
cut = _doa2u_split.cut
body_cat = _doa2u_split.body_cat
part_cat = _doa2u_split.part_cat
whole_cat = _doa2u_split.whole_cat
morph_pattern = _doa2u_split.morph_pattern
eyes_file = _doa2u_split.eyes_file
neck_file = _doa2u_split.neck_file
write_plan = _doa2u_split.write_plan
check_layer_cuts = _doa2u_split.check_layer_cuts


def editor_sources(table):
    """Return recipe stems needing editor-route conversion, excluding DOA3 `PIVOT_CHARACTERS`."""
    all_srcs = _doa2u_split.editor_sources(table)
    recipes = table.get("recipes", {})
    return {s for s in all_srcs if recipes.get(s, {}).get("character") not in PIVOT_CHARACTERS}


def _load_json(path):
    with open(path, encoding="utf-8") as fh:
        return json.load(fh)


def load_table(path=None):
    """Load `head_sets.json` from `DATA_DIR` (or explicit `path`) and validate format 2 structure."""
    table = _load_json(path or os.path.join(DATA_DIR, "head_sets.json"))
    heads.check_table(table)
    return table


def load_marks(path=None):
    """Load `no_hair_choice.json` from `DATA_DIR` (or explicit `path`)."""
    return _load_json(path or os.path.join(DATA_DIR, "no_hair_choice.json"))


def load_layer_cuts(path=None):
    """Load optional `layer_cuts.json` from `DATA_DIR`, defaulting to `EMPTY_LAYER_CUTS` when absent."""
    target = path or os.path.join(DATA_DIR, "layer_cuts.json")
    if not os.path.isfile(target):
        return dict(EMPTY_LAYER_CUTS)
    table = _load_json(target)
    check_layer_cuts(table)
    return table


def _doa3_char(character):
    if isinstance(character, bool) or not isinstance(character, int):
        raise ValueError(f"character {character!r} must be an int")
    try:
        return doa3_native.translate_doa4_to_doa3(character)
    except ValueError as exc:
        raise ValueError(f"character {character} is not in DOA3: {exc}") from exc


def xbe_pivots(raw: bytes, character: int):
    """Read `(eye_17_xyz, eye_21_xyz)` from a DOA3 XBE dim table for a DOA4 character ID."""
    doa3_char = _doa3_char(character)
    try:
        r17 = doa3_native.read_bone_row(raw, doa3_char, 17)[:3]
        r21 = doa3_native.read_bone_row(raw, doa3_char, 21)[:3]
    except (OSError, struct.error, IndexError, ValueError) as exc:
        raise ValueError(f"xbe: cannot read DOA3 eye pivots for character {character}: {exc}") from exc
    return tuple(float(v) for v in r17), tuple(float(v) for v in r21)


def xbe_neck(raw: bytes, character: int):
    """Read bone 1 `(x, y, z)` neck offset from a DOA3 XBE dim table for a DOA4 character ID."""
    doa3_char = _doa3_char(character)
    try:
        r1 = doa3_native.read_bone_row(raw, doa3_char, 1)[:3]
    except (OSError, struct.error, IndexError, ValueError) as exc:
        raise ValueError(f"xbe: cannot read DOA3 neck row for character {character}: {exc}") from exc
    return tuple(float(v) for v in r1)


class _Planner(_doa2u_split._Planner):
    """DOA3 specialization of `_doa2u_split._Planner` using DOA3's `PIVOT_CHARACTERS` and `NECK_CHARACTERS`."""

    def __init__(self, table, character, recipes, marks, pivots, out_dir, layer_cuts=None, neck_row=None):
        heads.check_table(table)
        self.t, self.c, self.recipes = table, character, recipes
        self.layer_cuts = EMPTY_LAYER_CUTS if layer_cuts is None else layer_cuts
        self.layers = {}
        self.out = os.path.abspath(out_dir)
        self.marked = set(int(x) for x in (marks or {}).get(str(character), []))
        self.plan = {
            "format": 1,
            "character": character,
            "folder": self.out,
            "parts": [],
            "outfits": [],
            "packages": [],
            "report": [],
        }
        self.blobs, self.status, self.tpr_info = {}, {}, {}
        self.body_route = "editor"
        self.eyes = None
        if character in PIVOT_CHARACTERS:
            try:
                if pivots is None:
                    raise ValueError("eyes: no pivot rows read from the player's xbe")
                data = eyes_file(character, *pivots)
                self.eyes = self.path("eyes-%d.bin" % character)
                self.blobs[self.eyes] = data
                self.body_route = "pivot"
            except ValueError as e:
                self.eyes = None
                self.note(None, None, "eyes", "%s; bodies use the editor-route conversions, no eyes file" % e)
        self.neck = None
        if character in NECK_CHARACTERS and neck_row is not None:
            try:
                data = neck_file(character, neck_row)
                self.neck = self.path("neck-%d.bin" % character)
                self.blobs[self.neck] = data
            except ValueError as e:
                self.note(None, None, "neck", "%s; no neck file: its head is drawn at DOA4's height" % e)

    def shared(self):
        c = str(self.c)
        part_route = self.body_route
        rows_by_h, fitted, failed_base = {}, [], set()
        for e in sorted(self.t["hairstyles"].get(c, []),
                        key=lambda e: (e["h"], e["variant"] is not None, e["variant"] or 0)):
            pid = "h%d" % e["h"] if e["variant"] is None else "h%dv%d" % (e["h"], e["variant"])
            if e["variant"] is not None and e["h"] in failed_base:
                self.note(None, e["source"], "row", "fitted variant %s left out with its base row h%d" % (pid, e["h"]))
                continue
            part, why = self.add_part(pid, e["h"], e["variant"], "hair", e["source"], part_route, e["objects"], e["rows"])
            if part is None:
                if e["variant"] is None:
                    failed_base.add(e["h"])
                    self.note(None, e["source"], "row", "row h%d left out of every outfit: %s" % (e["h"], why))
                else:
                    self.note(None, e["source"], "row", "row h%d left out of outfits %s (no base fallback): %s"
                              % (e["h"], e["outfits"], why))
                    fitted.append((e, None))
                continue
            if e["variant"] is None:
                rows_by_h[e["h"]] = part["id"]
            else:
                fitted.append((e, part["id"]))
        survivors = bool(self.plan["parts"])
        if not survivors:
            self.note(None, None, "character", "no hairstyle part survived: every outfit is one costume")
        for cos in sorted(int(o) for o in self.t["outfits"][c]):
            info = self.t["outfits"][c][str(cos)]
            slots = {int(s): a for s, a in info["slots"].items()}
            v0 = slots[min(slots)]
            bad = [(a, self.apply(a, self.body_route)) for a in sorted(set(slots.values()))]
            bad = [(a, why) for a, why in bad if why is not None]
            if bad:
                self.one_costume(cos, v0, "; ".join(why for _, why in bad), recipe=bad[0][0])
                continue
            if not survivors:
                self.one_costume(cos, v0, "no hairstyle part survived")
                continue
            groups = sorted(info["underwear"], key=lambda g: min(s for s, a in slots.items() if a in g["recipes"]))
            if cos in self.marked:
                bodies = [self.whole(g["body"]) for g in groups]
                self.plan["outfits"].append({"cos": cos, "U": len(bodies), "parts": ["none"], "bodies": bodies,
                                             "fallback": "no hairstyle choice"})
                continue
            parts = []
            own_h = self.t.get("recipes", {}).get(v0, {}).get("hairstyle")
            h_order = ([own_h] if own_h in rows_by_h else []) + [h for h in sorted(rows_by_h) if h != own_h]
            for h in h_order:
                fit = [pid for e, pid in fitted if e["h"] == h and cos in e["outfits"]]
                if fit:
                    if fit[0] is not None:
                        parts.append(fit[0])
                else:
                    parts.append(rows_by_h[h])
            bodies = []
            for g in groups:
                objs, rws = _doa2u_split._head_set(self.t["recipes"].get(g["body"]))
                body = self.cut_body(g["body"], objs, rws, keep_records=BODY_RECORDS)
                bodies.append(body)
            self.plan["outfits"].append({"cos": cos, "U": len(bodies), "parts": parts, "bodies": bodies, "fallback": None})


def plan_whole(character, recipes, pivots=None, *, out_dir, layer_cuts=None, neck_row=None):
    """Plan one character as whole outfits (preserving Tag-0 knock-off records and all runtime `.bin` roles)."""
    table = load_table()
    if str(character) in table.get("outfits", {}) or any(
        e.get("character") == character for e in table.get("recipes", {}).values()
    ):
        raise ValueError("character %d is in data/head_sets.json: plan it with plan_character" % character)
    return _Planner(table, character, recipes, {}, pivots, out_dir, layer_cuts, neck_row).whole_outfits()


def plan_character(table, character, recipes, marks, pivots=None, *, out_dir, layer_cuts=None, neck_row=None):
    """Plan one character according to `head_sets` (`table`), delegating split/Leon/whole planning."""
    planner = _Planner(table, character, recipes, marks, pivots, out_dir, layer_cuts, neck_row)
    if str(character) in table.get("outfits", {}) or any(
        e.get("character") == character for e in table.get("recipes", {}).values()
    ):
        return planner.run()
    return planner.whole_outfits()
