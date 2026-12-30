#!/usr/bin/env python3
"""Checks locale/*.toml: every language has every message with the same placeholders and its own
plural forms, and the messages in the programs and in the catalogs are the same set."""
import pathlib, re, sys, tomllib

ROOT = pathlib.Path(__file__).resolve().parent.parent
FORMS = {"en": "one other", "de": "one other", "es": "one many other", "fr": "one many other", "pt-BR": "one many other",
         "ru": "one few many other", "ar": "zero one two few many other", "he": "one two other", "zh-CN": "other", "ja": "other"}
CATEGORIES = {"zero", "one", "two", "few", "many", "other"}
OPTIONAL = re.compile(r"date\.month_alone\.\d+$")
bad = []

def flat(d, prefix=""):
    for k, v in d.items():
        if isinstance(v, dict): yield from flat(v, f"{prefix}{k}.")
        else: yield prefix + k, v

def split(texts):
    """Plain messages, and plural messages as {key: {form: text}}."""
    plain, plural = {}, {}
    for k, v in texts.items():
        base, _, last = k.rpartition(".")
        if last in CATEGORIES: plural.setdefault(base, {})[last] = v
        else: plain[k] = v
    return plain, plural

def holes(s): return set(re.findall(r"\{(\w+)\}", s))

all_texts = {p.stem: dict(flat(tomllib.loads(p.read_text("utf-8")))) for p in (ROOT / "locale").glob("*.toml")}
if set(all_texts) != set(FORMS): bad.append(f"languages: {sorted(set(all_texts) ^ set(FORMS))}")
plain, plural = split(all_texts["en"])
for lang, texts in sorted(all_texts.items()):
    own, forms = split(texts)
    for k in sorted(plain.keys() - own.keys()): bad.append(f"{lang}: {k} is missing")
    for k in sorted(own.keys() - plain.keys()):
        if not OPTIONAL.match(k): bad.append(f"{lang}: {k} is not in en.toml")
    for k in plain.keys() & own.keys():
        if not own[k].strip(): bad.append(f"{lang}: {k} is empty")
        # Date patterns are each language's own.
        if not k.startswith("date.") and holes(own[k]) != holes(plain[k]): bad.append(f"{lang}: {k} has placeholders {holes(own[k])}, not {holes(plain[k])}")
    for k, en in plural.items():
        want = set(FORMS[lang].split())
        if set(forms.get(k, {})) != want: bad.append(f"{lang}: {k} needs the forms {sorted(want)}")
        for form, text in forms.get(k, {}).items():
            missing = holes(en["other"]) ^ holes(text)
            if missing and not (missing == {"n"} and form in ("one", "two", "zero")): bad.append(f"{lang}: {k}.{form} has other placeholders than English")

# Which messages the programs use. A key built as "panel.$name" counts for every quoted last part in that file.
known, sections = set(plain) | set(plural), {k.split(".")[0] for k in all_texts["en"]}
used = set()
sources = {}
for top in ("apps", "lib"):
    for f in (ROOT / top).rglob("*.blood"):
        if "_test" not in f.name: sources[f] = re.sub(r"^\s*//.*$", "", f.read_text("utf-8"), flags=re.M)
shared = {w for g, t in sources.items() if g.parent.name in ("shell", "kit") for w in re.findall(r'"([a-z0-9_]+)"', t)} | {"pagesize", "duplex", "colormodel"}
for f, text in sources.items():
    # Quotes nest inside ${...}, so this looks for quoted words rather than whole strings.
    for s in re.findall(r'"([a-z_]+(?:\.[a-z0-9_]+)+)"', text):
        if s in known: used.add(s)
    for s in re.findall(r'\.[tfn]\([^()"]*"([a-z_]+(?:\.[a-z0-9_]+)+)"', text):
        if s not in known: bad.append(f"{f.relative_to(ROOT)}: no message {s}")
    for s in re.findall(r'\.date\([^"()]*, "([a-z_.]+)"', text):
        if s not in known: bad.append(f"{f.relative_to(ROOT)}: no message {s}")
    words = {w for g, t in sources.items() if g.parent == f.parent for w in re.findall(r'"([a-z0-9_]+)"', t)}
    # The accent and picture position names come from lib/kit and lib/shell, the printer options from CUPS.
    words |= shared
    for prefix in re.findall(r'"([a-z_]+(?:\.[a-z_]+)*[._])\$', text):
        used |= {k for k in known if k.startswith(prefix) and (k[len(prefix):] in words or k[len(prefix):].isdigit())}
for k in sorted(known - used): bad.append(f"en: {k} is not used by any program")
print("\n".join(bad) if bad else f"ok: {len(all_texts)} catalogs with {len(plain) + len(plural)} messages each")
sys.exit(bool(bad))
