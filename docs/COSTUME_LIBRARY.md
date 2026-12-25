# The costume library

DOA4 Online can list extra costumes for a character, up to 255 in all, beside her own. They come from
folders in the game's user data folder (the folder that holds your saves). Each folder is a *source*;
a text file in it, `manifest.txt`, names the costumes and their files.

The library works in offline games and in DOA ONLINE. In a room, a player who has the same costume sees it;
everyone else sees the character's COS. 1. In a room Alpha-152 always wears her original costume, so her
costumes are for offline games. A private match does not read the folders under `costumes`. Neither does a netplay recording
(`DOA4_NP`) or its replay, also one made offline.

## Where the files go

```
<user data>/
  doax2_suits/          the DOAX2 swimsuit import (Esc menu, Extras, "Import DOAX2 swimsuits..."); read first
  costumes/
    my_costumes/        a source: any folder name of A-Z a-z 0-9 . _ - (no spaces)
      manifest.txt
      body.tpr
      body.cat
      ...
    more_costumes/
      manifest.txt
      ...
```

Sources are read in this order: `doax2_suits` first, then the folders under `costumes` sorted by name
(byte order, so `B` comes before `a`). Inside a source, costumes keep the manifest's order. A character's
select list shows her own costumes, then the colour costumes, then the library costumes in that order.
With the costume-set box on Character Select, the costumes of your own folders are in the **CUSTOM** set.
Folders named `doa2u` and `doa3` are the exception: their costumes are in the **DOA2U** and **DOA3** sets.

A folder under `costumes` with no `manifest.txt` is skipped (the log names it). The game reads the
library once, at start: restart the game after changing it.

## manifest.txt

```
doa4-costumes 1
# a comment
costume <character> <head> <label> <tpr file> <size> <sha1> <cat file> <size> <sha1>
costume <character> own <label> <tpr file> <size> <sha1> <cat file> <size> <sha1> <head tpr file> <size> <sha1> <head cat file> <size> <sha1>
```

- The first line that is not blank and not a comment is `doa4-costumes 1`.
- Words are separated by spaces or tabs. Blank lines and lines starting with `#` are skipped. LF or CRLF
  line ends; a UTF-8 BOM is accepted. The file is at most 1 MiB.
- `character`: the character number, 0 to 24 (the game's character ids). 22 and 23 take no costumes.
- `head`: which head the costume is drawn with. A number picks one of the character's own head parts, in
  the order they first appear among her own costumes (0 is the head of her first costume). A character
  with no separate head parts takes `0`. `own` means the costume brings its own head: then the line has
  four more fields, the head's tpr and cat files.
- `label`: 1 to 32 characters of `A-Z a-z 0-9 . _ -`. It is used in the log only.
- Each file: its name (1 to 64 characters of `A-Z a-z 0-9 . _ -`, not starting with `.`; a plain name
  inside the source folder), its size in bytes, and its SHA-1 as 40 lower-case hex digits. A file whose
  size or SHA-1 differs from the line is refused.

## Format 2 (DOA2U outfits)

A source whose manifest starts with `doa4-costumes 2` holds outfits: DOA2U costumes with one body per underwear and a
second list of head parts (hairstyles, or Leon's glasses). The DOA2U importer writes it; it is not meant to be written
by hand. Words, comments, blank lines, the BOM, line ends and the 1 MiB cap are as in format 1.

```
doa4-costumes 2
file <name> <size> <sha1>
part <character> <part-id> <tpr file> <cat file> <row-name>
outfit <character> <label> <U> <parts>
body <tpr file> <cat file>
body default
package <model tpr file> <role>=<file> [<role>=<file> ...]
```

- `file`: every file the other lines name, declared once, before the first line that names it, with its size and
  SHA-1 (names, sizes and SHA-1s as in format 1). Other lines name files by name only.
- `part`: a head part of one character (0 to 24), shared by every outfit of the source that names it. `part-id`
  follows the label rules and is not `none`; one id per character (two characters may each have a part of the same
  id). `row-name`: 1 to 24 characters of `A-Z 0-9 _`, the row's name in the second list (`_` is drawn as a space).
  A part line comes before the outfits that name it.
- `outfit`: `label` as in format 1; `U` = 1 to 4 underwear bodies; `parts` = a comma list of 1 to 16 entries with no
  spaces, each one of: a `part-id` of the outfit's character in this source, `none` (no part: the body is drawn
  whole; its row is named `NO_GLASSES` for Leon, character 8, and `ORIGINAL` for anyone else), or `retail:<n>` (a
  number of the character's own head parts as format 1's `head`, 0 to 254; its row has no name yet). R = the list's
  length.
- `body`: exactly U body lines follow their outfit line, with no other line between (comments and blank lines aside),
  in underwear order: A, X, Y, Start. `body default` repeats body 0 (so it cannot be the first one).
- `package`: the DOA2U runtime files of one model, the model being the tpr of a `body` or `part` line of this source
  (the line may come anywhere after its `file` lines). Roles: `surface` (required), `arm-roll`, `chains`,
  `head-chains`, `grids`, `accessories`, `materials`, `eyes`, `neck`, each at most once. One package per model file.
- Records: an outfit has U x R looks; look `v = r * U + u` is body `u` with row `r`'s part. With R = 1 the confirm
  buttons give `u` directly.

### Format 2 skips and refusals

Any line that breaks the grammar skips the whole source, with the line number (`[doa4][LIBRARY] skipped <source>:
line N: ...`). The texts after `line N: `:

| Text | When |
|---|---|
| `a file line has 4 words, this one has N` | |
| `bad file name '<x>'`, `bad size '<x>'`, `bad sha1 '<x>'` | as format 1 |
| `file '<name>' is declared twice (first on line M)` | a second `file` line for one name, even an equal one |
| `file '<name>' has no file line` | a name used before (or without) its `file` line |
| `a part line has 6 words, this one has N` | |
| `bad character '<x>'` | not 0 to 24 |
| `bad part id '<x>'`, `part id 'none' is reserved` | |
| `bad row name '<x>'` | |
| `part '<id>' of character C is declared twice (first on line M)` | |
| `an outfit line has 5 words, this one has N` | |
| `bad label '<x>'`, `bad underwear count '<x>'` | label rules; U not 1 to 4 |
| `bad parts list '<list>'` | an empty entry (`a,,b`, a trailing comma) |
| `a parts list has 1 to 16 entries, this one has N` | |
| `bad retail head 'retail:<x>'` | not 0 to 254 |
| `'<id>' is not a part of character C in this source` | no `part` line of that character with that id before the outfit |
| `outfit '<label>' is declared twice (first on line M)` | a second outfit with a label already used in this source (an outfit is named `<source>/<label>`) |
| `parts list entry '<x>' is named twice` | one parts list naming a part id, `none` or `retail:N` twice |
| `outfit '<label>' needs U body lines, it has K` | named at the outfit's line: another line came, or the text ended, before its U bodies |
| `a body line that no outfit asked for` | a body line with no outfit before it, or past U |
| `a body line has 3 words, or 2 for body default; this one has N` | |
| `body default cannot be the first body` | |
| `a package line has at least 3 words, this one has N` | |
| `file '<model>' already has a package (line M)` | a second package for one model file |
| `bad package entry '<x>'` | not `<role>=<file>` |
| `unknown package role '<x>'`, `package role '<x>' named twice` | |
| `a package needs a surface file` | |
| `package model '<x>' is not the tpr of a body or part line` | checked when the text ends, at the package's line |
| `unknown line '<x>'` | any other first word (`costume` too) |

An outfit that passes the grammar is then checked at start, like a format 1 costume, and left out whole by its first
failing check, logged as `[doa4][LIBRARY] skipped <source>/<label>: <why>` (the same line as a skipped format 1
costume): `character 22 takes no costumes`, `retail:N is not one of her K head parts`, a body or part file above the
size limit, missing, of another size or SHA-1, shorter than 16 bytes or an empty slot's bytes (format 1's texts), then a
package file missing or of another size or SHA-1. Each file of a source is checked once: a bad file shared by several
outfits refuses each of them with the same reason. A whole source the parser refuses is `[doa4][LIBRARY] skipped
<source>: line N: ...`. Two later steps can still refuse a listed outfit:

- the list (D1's order): `[doa4][LIBRARY] refused <source>/<label>: <why>`, with `the same costume as
  <source>/<label>` (an equal identity already listed) or `no file number left`;
- the costume tables, per character: first `[doa4][LIBRARY] charId <c>: <label>: <why>`, then `[doa4][LIBRARY]
  <source>/<label> refused: <why>`, with `too many costumes (at most 255); not added` for each of the limits below.

### Outfit numbers and limits

An outfit of U bodies and R rows is one costume in her list (COS. number, `max` + 1) with U x R variants, one model
record each: variant v = r x U + u wears body u and row r. Its file numbers follow the entries before it in list order
(see "DOA2U outfits at start" for the order): 2 for each body (a `body default`, or any body with body 0's bytes, reuses that body's 2) and 2 for each part
the first time a listed outfit of its source names it (later outfits naming the part reuse its numbers); `none` and
`retail:N` rows take none. A format 1 costume still takes 4 numbers, so a library without outfits is numbered as before.
An outfit goes into her tables only if all of these hold, counting what went in before it for her: her list length
plus U x R is at most 255, her costumes plus 1 at most 255, and her model records plus U x R at most 255 (model 255
means "none"). One that does not fit is refused whole (none of its records, list entries or costume) and the ones
after it are still tried. Its file numbers stay reserved: the numbers depend only on the list, so two PCs with one list
number it alike.

### Outfit identity

Two outfits with the same files and choices are the same costume. Their identity is the SHA-1 of this text (ASCII, an
LF after every line, numbers in decimal, each sha1 as the file's 40 lower-case hex digits):

```
doa4-outfit-2
character <c>
underwear <U>
rows <R>
body <tpr sha1> <cat sha1>                                    (U lines, in body order; body default = body 0's)
row <tpr sha1> <cat sha1>  |  row none  |  row retail:<n>     (R lines, in row order)
package <role>=<sha1> <role>=<sha1> ...  |  package -         (one line per model: each body in body order, then
                                                               each part row in row order; roles sorted by name)
```

Labels, file names and sizes are not part of it.

### Test cases

`tests/data/library_manifest_cases/` holds format 2 manifests with their expected results (its `README.md` defines
the verdict files). The game's host test and the importer's checks both read it, so both sides agree on what a
manifest means.

### DOA2U outfits at start

A **DOA2U source** is a source folder named exactly `doa2u` (the bytes `doa2u`: not `DOA2U`, not `doa2u_old`) under
`costumes`. The DOA2U importer writes its outfits there.

**The list order.** Per character, in this order: her colour slots; the outfits of the `doa2u` source; the format 1
costumes as before (the swimsuits of `doax2_suits` first, then each source by the bytes of its name); then every other
outfit. Each group keeps the order Load read it in. Only outfits move: a format 1 manifest in a folder named `doa2u` stays
among the format 1 costumes, so a library with no `doa2u` outfit is listed, numbered and logged as before.

**The limits by priority.** When one of her limits (list length 255, 255 costumes, 255 model records) binds, her
`doa2u` outfits give way to her other costumes, which keep their places: first her other costumes are taken in list order
(one that does not fit is refused as always), then her `doa2u` outfits in list order while each still fits beside them.
The first `doa2u` outfit that does not fit, and every `doa2u` outfit of hers after it, are refused with the limit's own
text, `[doa4][LIBRARY] charId <c>: <label>: too many costumes (at most 255); not added` and
`[doa4][LIBRARY] doa2u/<label> refused: too many costumes (at most 255); not added`. The list is still drawn in the order
above. With the test switch `DOA4_LIBRARY_TEST_FORCE`, her "first library costume" is her first `doa2u` outfit when she
has one.

**Packages.** Once the library is in place with its rows on, the DOA2U runtime is given the `package` lines of every
listed outfit the split check kept: one entry per model with a package (a model named twice by one outfit, as
`body default` does, once), named `<source>/<label> <model file>`, each role file read from the source folder. The roles
map to the runtime's files of the same name; `eyes` (31 bytes: `D2EYE1`, the character, then both eyes' DOA2U pivots
as six little-endian floats; no model hash) is checked and compared like the others, and turns that model's eyes about
DOA2U's own pivots. `neck` (20 bytes: `D2NECK1`, the character, then DOA2U's head row, row 1 of that character's pivot
table, as three little-endian floats; no model hash) is checked and compared like the others, and that model's
head is drawn at DOA2U's height. The runtime reads and checks each entry; a refused entry refuses every outfit that holds it (a
part's package shared by two outfits refuses both), with the runtime's reason:

```
[doa4][DOA2U] refused doa2u/kas_beach kas_beach_a.tpr: invalid live surface package
[doa4][DOA2U] 1 packages installed, 1 refused
[doa4][LIBRARY] doa2u/kas_beach refused: invalid live surface package
```

In the count line, `installed` counts distinct packages (entries naming one model with equal role files count once) and
`refused` counts entries. The install runs once per start, in a lobby process only (never in an online session, a
record run or a replay), before any game code runs. Without the library in place, or with its rows off, the list is
empty and the runtime says `[doa4][DOA2U] no packages, native rendering active`. An outfit refused later, by its limit,
leaves its package installed and unused. An outfit refused by one of its install entries (its body's or a part's
package) keeps its other entries installed, and they may switch the runtime on: the same kind of cost as an outfit
refused after the install. Captures stay off unless `doa2u-capture.enabled` is in the user data `logs`
folder.

**Leon's split.** A listed Leon (8) outfit with a `part` row gives Leon the split 0x1000000 / 0x200000 at start (see
Limits), written before the packages are installed: an outfit refused only by its package leaves the split written.

## Limits

- One file is at most 134,215,680 bytes (65535 x 2048).
- A character holds at most 255 costumes, counting her own costumes, the Extras boxes, the colour costumes
  and the library together. The game also numbers each costume's model with one byte, so a character whose
  own costumes already use extra model records reaches that limit a few costumes earlier. A costume past a
  limit is refused by name; the ones before it stay.
- A costume that is already listed (same character, same head and the same file contents, whatever its
  name or label) is listed once: the first one stays.
- The costume select list shows 15 rows and scrolls; each row is numbered (COS. 1 to COS. 255).
- Head parts and model sizes (the split). The game gives each player 20 MiB (0x1400000 bytes) for a
  model's .tpr files and 4 MiB (0x400000) for its .cat files. A costume drawn with a head part (format 1
  `own` or a retail head, a format 2 `part` or `retail:N` row) splits that budget: its body gets the
  character's split and the head part the rest. A costume without a head part gets the whole budget. Many
  characters have no split (0, 1, 4, 6, 8, 9, 11, 16 to 19 and 24): a head part has no room there. Leon
  (8) gets the split 0x1000000 / 0x200000 at start when the library lists a format 2 Leon outfit with a
  `part` row (his glasses); a format 1 Leon `own` head alone does not give him one. At start, after the
  list is made and before the costumes go into the tables, every library costume or outfit is checked;
  one that does not fit is refused by its source and label (its file numbers stay as listed):

  | Check | Refusal (`<why>`) |
  |---|---|
  | a head part on a character with no split | `character <c> has no room for a head part` |
  | with a head part, a body over the split | `body tpr <file> is <size> bytes, over the split <split> (a head part takes the rest)`, and the same with `body cat` |
  | an own head part over the rest | `head part tpr <file> is <size> bytes, over the room left <rest>`, and the same with `head part cat` |
  | without a head part, a body over the whole budget | `body tpr <file> is <size> bytes, over the whole budget 0x1400000`, and `body cat ... 0x400000` |

  Sizes are written as hexadecimal (`0xA00001`). A retail head part's size is not known here; only the
  body is checked against the split. Each refused costume prints
  `[doa4][LIBRARY] <source>/<label> refused: <why>`.

## Reading the log

The game's log is in the `logs` folder beside the game. Library lines start with `[doa4][LIBRARY]`. At
start the game writes how many costumes it listed:

```
[doa4][LIBRARY] 41 costumes listed (7 colour slots, 34 library; 34 loaded, 0 skipped, 0 refused)
```

A source that cannot be read at all is **skipped**, with the reason:

```
[doa4][LIBRARY] skipped my_costumes: line 3: a costume line has 10 or 16 words, this one has 9
[doa4][LIBRARY] skipped my_costumes: manifest.txt is over 1 MiB
[doa4][LIBRARY] skipped old_costumes: no manifest.txt
[doa4][LIBRARY] skipped my costumes: unsafe folder name
```

One costume that fails a check is **refused** by its source and label; the source's other costumes still
load:

```
[doa4][LIBRARY] refused my_costumes/red_dress: body.tpr is shorter than 16 bytes
[doa4][LIBRARY] refused my_costumes/red_dress: head 9 is not one of her 4 head parts
[doa4][LIBRARY] refused my_costumes/red_dress_2: the same costume as my_costumes/red_dress
[doa4][LIBRARY] my_costumes/blue_dress refused: too many costumes (at most 255); not added
```

Other reasons a costume is refused: a character that takes no costumes ("character 22 takes no
costumes"), a missing file ("body.tpr is missing or in use"), a size that differs from its line
("body.tpr is 1000 bytes, the manifest says 2048"), a SHA-1 that differs ("body.tpr does not match its
checksum"), a file above the size limit, and a file whose bytes are an empty costume slot's ("body.tpr is
an empty slot's bytes").

Each listed costume then gets a line with its place in the list and the file numbers the game uses for it:

```
[doa4][LIBRARY] k 0: my_costumes/red_dress charId 0x5 head 0 files 1640-1643
```

When Load kept at least one format 2 outfit, one more line follows the count line, and each listed outfit's line gives
its bodies (U), its rows (R) and the lowest and highest file number it uses:

```
[doa4][LIBRARY] format 2: 3 outfits loaded, 3 listed
[doa4][LIBRARY] k 7: doa2u/kas_beach charId 0x3 outfit U2 R2 files 1668-1673
```

When the archive cannot take the numbers, the start runs without the library:
`[doa4][LIBRARY] not installed: the archive cannot be grown: chrone.afs has <n> entries; <m> more would pass 65536; this
start runs without the costume library`, `<m>` being every file number the list gives out.
