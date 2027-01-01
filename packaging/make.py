#!/usr/bin/env python3
"""Turns a staged file tree into packages, as packages.toml describes them.

make.py debian|arch STAGE OUT    run inside that distribution's builder image"""
import os, pathlib, re, shlex, shutil, subprocess, sys, tomllib

ROOT = pathlib.Path(__file__).resolve().parent.parent
URL = "https://github.com/Yjlion/bloody-de"
WHO = "bloody-de contributors <32956705+Yjlion@users.noreply.github.com>"
distro, stage, out = sys.argv[1], pathlib.Path(sys.argv[2]).resolve(), pathlib.Path(sys.argv[3]).resolve()
version = (ROOT / "VERSION").read_text().strip()
packages = tomllib.loads((ROOT / "packaging/packages.toml").read_text())

def run(*args, **kw): return subprocess.run([str(a) for a in args], check=True, **kw)

def copy(files, into):
    for f in files:
        src, dst = stage / f, into / f
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(src, dst, symlinks=True) if src.is_dir() else shutil.copy2(src, dst, follow_symlinks=False)

def check_complete():
    """Every staged file belongs to exactly one package."""
    owners = {}
    for name, p in packages.items():
        for f in p["files"]:
            path = stage / f
            if not path.exists(): sys.exit(f"{name}: {f} was not staged")
            for x in ([path] if path.is_file() else [y for y in path.rglob("*") if y.is_file()]): owners.setdefault(x, []).append(name)
    for x in stage.rglob("*"):
        if x.is_file() and len(owners.get(x, [])) != 1: sys.exit(f"{x.relative_to(stage)} is in {owners.get(x, 'no package')}")

def legal(p):
    """The licence text that goes with a package."""
    mit = (ROOT / "LICENSE").read_text()
    if not p.get("license", "").startswith("GPL"): return mit
    return f"""This program is linked with Poppler, which is under the GNU General Public License.
The program as a whole is therefore passed on under {p["license"]}:

It is free software; you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation; either version 2 of
the License, or (at your option) any later version. It comes WITHOUT ANY WARRANTY.

The full text of the licence is in /usr/share/common-licenses/GPL-2 on Debian and in
/usr/share/licenses/spdx/GPL-2.0-or-later.txt on Arch, and at https://www.gnu.org/licenses/.
The source code is at {URL}.

Our own source files are also under this licence:

{mit}"""

def debian(work):
    (work / "debian").mkdir()
    (work / "debian/control").write_text("Source: bloody-de\n\nPackage: bloody-de\nArchitecture: any\n")
    for name, p in packages.items():
        root = work / name
        root.mkdir()
        copy(p["files"], root)
        doc = root / "usr/share/doc" / name
        doc.mkdir(parents=True, exist_ok=True)
        (doc / "copyright").write_text(legal(p))
        for f in root.rglob("*"): f.chmod(0o755 if f.is_dir() or f.stat().st_mode & 0o100 else 0o644)
        meta = root / "DEBIAN"
        meta.mkdir()
        deps = [f"{d[1:]} (= {version})" if d[0] == "=" else d for d in p.get("needs", []) + p.get("debian", [])]
        elf = [f for f in root.rglob("*") if f.is_file() and f.open("rb").read(4) == b"\x7fELF"]
        if elf:
            r = run("dpkg-shlibdeps", "-O", "--ignore-missing-info", "-l" + str(stage / "usr/lib/bloody-de"), "-x" + name, *elf, cwd=work, capture_output=True, text=True)
            found = re.search(r"shlibs:Depends=(.*)", r.stdout)
            deps += [d for d in found[1].split(", ") if d] if found else []
        size = sum(f.stat().st_size for f in root.rglob("*") if f.is_file()) // 1024 + 1
        fields = [("Package", name), ("Version", version), ("Section", "x11"), ("Priority", "optional"), ("Architecture", "all" if p.get("any") else "amd64"),
                  ("Maintainer", WHO), ("Installed-Size", size), ("Homepage", URL), ("Depends", ", ".join(deps)),
                  ("Recommends", ", ".join(p.get("debian_opt", []))), ("Suggests", ", ".join(p.get("debian_suggest", []))), ("Description", p["about"] + "\n This is a pre-release for trying out, not for daily use.")]
        (meta / "control").write_text("".join(f"{k}: {v}\n" for k, v in fields if v != ""))
        etc = [f"/{f.relative_to(root)}\n" for f in root.glob("etc/**/*") if f.is_file()]
        if etc: (meta / "conffiles").write_text("".join(etc))
        if "after_install" in p or "note" in p:
            script = "#!/bin/sh\nset -e\nif [ \"$1\" = configure ]; then\n"
            if "after_install" in p: script += f"    {p['after_install']}\n"
            if "note" in p: script += f"    [ -n \"$2\" ] || echo {shlex.quote(p['note'])}\n"
            (meta / "postinst").write_text(script + "fi\n")
            (meta / "postinst").chmod(0o755)
        run("dpkg-deb", "--root-owner-group", "-Zxz", "-b", root, out / f"{name}_{version}_{'all' if p.get('any') else 'amd64'}.deb", stdout=subprocess.DEVNULL)

def arch(work):
    libs = ["glibc", "gcc-libs", "wayland", "libxkbcommon", "libxcb", "harfbuzz", "fontconfig", "freetype2", "fribidi", "dbus"]
    arr = lambda xs: "(" + " ".join(shlex.quote(x) for x in xs) + ")"
    text = f"# Written by packaging/make.py.\npkgbase=bloody-de\npkgname={arr(packages)}\npkgver={version}\npkgrel=1\nurl={URL}\narch=(x86_64)\nlicense=(MIT)\noptions=(!strip !debug)\n"
    for name, p in packages.items():
        has_elf = any((stage / f).is_file() and (stage / f).open("rb").read(4) == b"\x7fELF" for f in p["files"])
        deps = [f"{d[1:]}={version}" if d[0] == "=" else d for d in p.get("needs", []) + p.get("arch", [])] + (libs if has_elf else [])
        text += f"\npackage_{name}() {{\n    pkgdesc={shlex.quote(p['about'])}\n    depends={arr(dict.fromkeys(deps))}\n"
        if "arch_opt" in p: text += f"    optdepends={arr(p['arch_opt'])}\n"
        if p.get("any"): text += "    arch=(any)\n"
        if "license" in p: text += f"    license=({shlex.quote(p['license'])})\n"
        etc = [str(f.relative_to(stage)) for x in p["files"] for f in [stage / x] if x.startswith("etc/")]
        if etc: text += f"    backup={arr(etc)}\n"
        if "after_install" in p or "note" in p:
            (work / f"{name}.install").write_text("post_install() {\n    post_upgrade\n" + (f"    echo {shlex.quote(p['note'])}\n" if "note" in p else "") + "}\npost_upgrade() {\n    " + p.get("after_install", ":") + "\n}\n")
            text += f"    install={name}.install\n"
        for f in p["files"]: text += f"    install -d \"$pkgdir/{os.path.dirname(f)}\"; cp -r --no-preserve=ownership {shlex.quote(str(stage / f))} \"$pkgdir/{f}\"\n"
        (work / f"{name}.licence").write_text(legal(p))
        text += f"    install -Dm644 {shlex.quote(str(work / (name + '.licence')))} \"$pkgdir/usr/share/licenses/{name}/LICENSE\"\n}}\n"
    (work / "PKGBUILD").write_text(text)
    run("makepkg", "-f", "--nodeps", cwd=work, env={**os.environ, "PKGDEST": str(out), "PACKAGER": WHO, "BUILDDIR": str(work / "build")}, stdout=subprocess.DEVNULL)

check_complete()
work = out.parent / (out.name + ".work")
for d in (work, out):
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
{"debian": debian, "arch": arch}[distro](work)
shutil.rmtree(work)
print("\n".join(sorted(f"{f.name} {f.stat().st_size // 1024} kB" for f in out.iterdir())))
