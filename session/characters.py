#!/usr/bin/env python3
"""characters.py FILE: writes the names of all characters for bloody-characters, from the Unicode data of the distribution.

B FROM TO NAME   a block
G GROUP CODES    characters that belong together, as codes and ranges
R FROM TO NAME   characters whose name ends in their code
H FROM TO        Hangul syllables, whose names are put together
CODE KIND NAME   a character: `.`, `~` a mark put over another one, or `_` nothing to see. Other names follow after `|`."""
import pathlib, re, sys

SRC = pathlib.Path("/usr/share/unicode")
lines = lambda f: (SRC / f).read_text("utf-8", "replace").splitlines()

def ranges(codes):
    out = []
    for c in sorted(codes):
        if out and out[-1][1] == c - 1: out[-1][1] = c
        else: out.append([c, c])
    return " ".join(f"{a:X}" if a == b else f"{a:X}-{b:X}" for a, b in out)

other = {}
now = None
for l in lines("NamesList.txt"):
    if m := re.match(r"([0-9A-F]{4,6})\t", l): now = int(m[1], 16)
    elif l.startswith("@"): now = None
    elif now is not None and l.startswith("\t= "): other.setdefault(now, []).extend(x.strip().upper() for x in re.split(r"[,;]", l[3:]) if x.strip())

chars, spans, kinds = [], [], {}
first = None
for l in lines("UnicodeData.txt"):
    f = l.split(";")
    c, name, kind = int(f[0], 16), f[1], f[2]
    if name.endswith(", First>"): first = c; continue
    if name.endswith(", Last>"):
        what = name[1:-7]
        if what == "Hangul Syllable": spans.append(f"H {first:X} {c:X}")
        elif what.startswith("CJK Ideograph"): spans.append(f"R {first:X} {c:X} CJK UNIFIED IDEOGRAPH-")
        elif kind == "Lo": spans.append(f"R {first:X} {c:X} {what.split(',')[0].replace(' Ideograph', '').replace(' Character', '').replace(' Supplement', '').upper()} {'IDEOGRAPH' if 'Ideograph' in what else 'CHARACTER'}-")
        continue
    if kind in ("Cc", "Cs", "Co"): continue
    kinds[c] = kind
    names = list(dict.fromkeys([name] + ([f[10]] if f[10] else []) + other.get(c, [])))
    mark = "~" if kind in ("Mn", "Me") else "_" if kind in ("Zs", "Zl", "Zp", "Cf") else "."
    chars.append(f"{c:X} {mark} {'|'.join(names)}")

blocks = [(int(m[1], 16), int(m[2], 16), m[3]) for l in lines("Blocks.txt") if (m := re.match(r"([0-9A-F]+)\.\.([0-9A-F]+); (.*)", l))]
blocks = [b for b in blocks if "Surrogate" not in b[2] and "Private Use" not in b[2]]
emoji = set()
for l in lines("emoji/emoji-data.txt"):
    if m := re.match(r"([0-9A-F]+)(?:\.\.([0-9A-F]+))?\s*; Emoji_Presentation\b", l): emoji |= set(range(int(m[1], 16), int(m[2] or m[1], 16) + 1))
inside = lambda *rs: {c for c in kinds if any(a <= c <= b for a, b in rs)}
seen = lambda cs: {c for c in cs if c in kinds and kinds[c] not in ("Zs", "Zl", "Zp", "Cf")}
groups = {
    "letters": {c for c in inside((0xC0, 0x24F), (0x1E00, 0x1EFF)) if kinds[c][0] == "L"},
    "punctuation": {c for c in inside((0xA0, 0xBF), (0x2010, 0x205E), (0x2E00, 0x2E7F), (0x3001, 0x3003), (0x3008, 0x3011)) if kinds[c][0] == "P" or c in (0xA7, 0xA9, 0xAE, 0xB0, 0xB6, 0x2122)} | {0xA9, 0xAE, 0xB0, 0x2122},
    "currency": {c for c in kinds if kinds[c] == "Sc"},
    "math": inside((0xB1, 0xB1), (0xD7, 0xD7), (0xF7, 0xF7), (0xB2, 0xB3), (0xB9, 0xB9), (0xBC, 0xBE), (0x2070, 0x209C), (0x2150, 0x215F), (0x2200, 0x22FF), (0x27C0, 0x27EF), (0x2A00, 0x2AFF)),
    "arrows": inside((0x2190, 0x21FF), (0x27F0, 0x27FF), (0x2900, 0x297F), (0x2B00, 0x2B11), (0x2B30, 0x2B4F)),
    "shapes": inside((0x2500, 0x25FF)),
    "symbols": inside((0x2100, 0x214F), (0x2300, 0x23FF), (0x2600, 0x27BF)) - emoji,
    "emoji": emoji - set(range(0x1F1E6, 0x1F200)),
}
out = [f"B {a:X} {b:X} {n}" for a, b, n in blocks] + [f"G {k} {ranges(seen(v))}" for k, v in groups.items()] + spans + chars
p = pathlib.Path(sys.argv[1])
p.parent.mkdir(parents=True, exist_ok=True)
p.write_text("\n".join(out) + "\n", "utf-8")
print(f"{len(chars)} characters, {len(blocks)} blocks")
