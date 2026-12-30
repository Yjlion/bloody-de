#!/usr/bin/env python3
"""Writes the web site, one page per language: site/build.py OUT [BASE_URL]"""
import html, pathlib, shutil, sys, tomllib

HERE = pathlib.Path(__file__).resolve().parent
out = pathlib.Path(sys.argv[1])
URL = (sys.argv[2] if len(sys.argv) > 2 else "https://yjlion.github.io/bloody-de").rstrip("/")
REPO = "https://github.com/Yjlion/bloody-de"
LANGS = {"en": "English", "es": "Español", "fr": "Français", "de": "Deutsch", "pt-BR": "Português (Brasil)", "ru": "Русский",
         "ar": "العربية", "he": "עברית", "zh-CN": "简体中文", "ja": "日本語"}
version = (HERE.parent / "VERSION").read_text().strip()
fingerprint = (HERE.parent / "packaging/keys/fingerprint").read_text().strip()
grouped = " ".join(fingerprint[i:i + 4] for i in range(0, 40, 4))

DEBIAN = f"""sudo apt install curl
sudo curl -fsSLo /etc/apt/keyrings/bloody-de.asc {URL}/bloody-de.asc
sudo tee /etc/apt/sources.list.d/bloody-de.sources <<END
Types: deb
URIs: {URL}/debian
Suites: trixie
Components: main
Architectures: amd64
Signed-By: /etc/apt/keyrings/bloody-de.asc
END
sudo apt update
sudo apt install bloody-de"""
ARCH = f"""curl -fsSLO {URL}/bloody-de.asc
sudo pacman-key --add bloody-de.asc
sudo pacman-key --lsign-key {fingerprint}
sudo tee -a /etc/pacman.conf <<'END'

[bloody-de]
SigLevel = Required
Server = {URL}/arch/$arch
END
sudo pacman -Syu bloody-de"""
GREETER = {"Debian": "sudo apt install bloody-de-greeter\nsudo bloody-greeter-setup\nsudo bloody-greeter-setup --undo",
           "Arch Linux": "sudo pacman -S bloody-de-greeter\nsudo bloody-greeter-setup\nsudo bloody-greeter-setup --undo"}
REMOVE = {"Debian": "sudo apt purge 'bloody-de*'\nsudo apt autoremove\nsudo rm /etc/apt/sources.list.d/bloody-de.sources /etc/apt/keyrings/bloody-de.asc",
          "Arch Linux": f"sudo pacman -Rs $(pacman -Qq | grep '^bloody-de')\nsudo sed -i '/^\\[bloody-de\\]/,+2d' /etc/pacman.conf\nsudo rm -f /var/lib/pacman/sync/bloody-de.*\nsudo pacman-key --delete {fingerprint}"}

def page(code):
    raw = tomllib.loads((HERE / f"text/{code}.toml").read_text())
    t = {k: html.escape(v, quote=False) for k, v in raw.items()}
    top = "" if code == "en" else "../"
    def code_block(text): return f'<div class="code" dir="ltr"><button type="button" class="copy" hidden data-done="{html.escape(raw["copied"])}" lang="{code}">{t["copy"]}</button><pre tabindex="0"><code>{html.escape(text, quote=False)}</code></pre></div>'
    def shot(name, key, w=1440, h=900, extra=' loading="lazy"'):
        return f'<img src="{top}shots/{name}.png" width="{w}" height="{h}" alt="{html.escape(raw[key])}"{extra}>'
    def figure(name, key, **kw): return f"<figure>{shot(name, key, **kw)}<figcaption>{t[key]}</figcaption></figure>"
    links = "".join(f'<li><a href="{top}{"" if c == "en" else c + "/"}{"./" if c == "en" and not top else ""}" lang="{c}" hreflang="{c}"{" aria-current=page" if c == code else ""}>{n}</a></li>' for c, n in LANGS.items())
    alternates = "\n".join(f'<link rel="alternate" hreflang="{c}" href="{URL}/{"" if c == "en" else c + "/"}">' for c in LANGS)
    parts = "".join(f"<div><dt>{t[k]}</dt><dd>{t[k + '_text']}</dd></div>" for k in ("desktop", "programs", "login", "standards", "looks", "access"))
    both = lambda blocks: "".join(f"<h4>{name}</h4>{code_block(text)}" for name, text in blocks.items())
    return f"""<!DOCTYPE html>
<html lang="{code}" dir="{'rtl' if code in ('ar', 'he') else 'ltr'}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>bloody-de – {t['title']}</title>
<meta name="description" content="{html.escape(raw['lead'])}">
<link rel="canonical" href="{URL}/{'' if code == 'en' else code + '/'}">
{alternates}
<link rel="icon" href="{top}icon.svg" type="image/svg+xml">
<link rel="stylesheet" href="{top}style.css">
</head>
<body>
<header class="hero">
  <div class="wide bar"><a class="name" href="{top or './'}{'' if code == 'en' else code + '/'}" dir="ltr">bloody-de</a>
    <details class="langs"><summary><span>{t['language']}:</span> {LANGS[code]}</summary><ul>{links}</ul></details></div>
  <div class="wide intro">
    <h1>{t['title']}</h1>
    <p>{t['lead']}</p>
    <p class="actions"><a class="button" href="#install">{t['install']} <bdi>{version}</bdi></a> <a href="{REPO}">{t['source']}</a></p>
  </div>
  <div class="wide main-shot">{shot('work-' + code, 'shot_work', extra=' fetchpriority="high"')}</div>
</header>
<main>
  <p class="wide early">{t['early']}</p>
  <section class="wide"><h2>{t['parts']}</h2><dl class="parts">{parts}</dl></section>
  <section class="wide shots">{figure('menu-' + code, 'shot_menu')}{figure('looks-' + code, 'shot_looks')}{figure('login', 'shot_login', w=1280, h=720)}</section>
  <section class="wide" id="install"><h2>{t['install']}</h2><p>{t['needs']}</p>
    <div class="distros"><div><h3>Debian 13</h3>{code_block(DEBIAN)}</div><div><h3>Arch Linux</h3>{code_block(ARCH)}</div></div>
    <p>{t['after']}</p>
    <h3>{t['key']}</h3><p>{t['key_text']}</p><p class="print" dir="ltr">{grouped}</p>
    <details class="more"><summary>{t['greeter']}</summary><p>{t['greeter_text']}</p>{both(GREETER)}</details>
    <details class="more"><summary>{t['remove']}</summary>{both(REMOVE)}</details>
  </section>
  <section class="wide columns"><div><h2>{t['limits']}</h2><ul>{''.join(f"<li>{t[f'limit{i}']}</li>" for i in range(1, 7))}</ul></div>
    <div><h2>{t['translations']}</h2><p>{t['translations_text']}</p><p><a href="{REPO}/issues">{t['report']}</a></p></div></section>
</main>
<footer class="wide"><p>{t['licence']}</p><p><a href="{REPO}">{t['source']}</a></p></footer>
<script src="{top}copy.js" defer></script>
</body>
</html>
"""

out.mkdir(parents=True, exist_ok=True)
for code in LANGS:
    folder = out if code == "en" else out / code
    folder.mkdir(exist_ok=True)
    (folder / "index.html").write_text(page(code))
shutil.copytree(HERE / "shots", out / "shots", dirs_exist_ok=True)
for f in ("style.css", "copy.js"): shutil.copy(HERE / f, out / f)
shutil.copy(HERE.parent / "session/wallpapers/default.svg", out / "hills.svg")
shutil.copy(HERE / "icon.svg", out / "icon.svg")
(out / ".nojekyll").touch()
