#!/usr/bin/env python3
"""tests/archive.py make DIR: archives of many kinds, some of them harmful.
tests/archive.py check PROGRAM DIR: has the archiver's helper work on them and looks at what came out."""
import bz2, io, lzma, os, pathlib, subprocess, sys, tarfile, time, zipfile

def tar(path, entries, mode="w"):
    with tarfile.open(path, mode) as t:
        for name, kind, what in entries:
            i = tarfile.TarInfo(name); i.type = kind; i.mtime = 1700000000; i.mode = 0o6755 if kind == tarfile.REGTYPE else 0o000
            if kind == tarfile.REGTYPE: i.size = len(what); t.addfile(i, io.BytesIO(what))
            else: i.linkname = what; t.addfile(i)

def make(d):
    d.mkdir(parents=True, exist_ok=True)
    F, D, S, H = tarfile.REGTYPE, tarfile.DIRTYPE, tarfile.SYMTYPE, tarfile.LNKTYPE
    with zipfile.ZipFile(d / "holiday.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for name, text in [("Photos/Beach/one.txt", "sand"), ("Photos/Beach/two.txt", "waves" * 1000), ("Photos/Größe ☀.txt", "sun"), ("Photos/list.txt", "one\ntwo\n"), ("notes.txt", "remember the towels\n")]:
            z.writestr(zipfile.ZipInfo(name, (2026, 7, 4, 12, 30, 0)), text)
    # An old program wrote this name in the letters of DOS.
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w") as z: z.writestr("M_sli.txt", "x")
    (d / "dos.zip").write_bytes(b.getvalue().replace(b"M_sli", b"M\x81sli"))
    tar(d / "evil.tar", [("../escaped.txt", F, b"out"), ("a/../../escaped2.txt", F, b"out"), (f"{d}/absolute.txt", F, b"in"), ("way", S, str(d)), ("way/through.txt", F, b"out"), ("hard", H, "../holiday.zip"),
        ("hole", tarfile.FIFOTYPE, ""), ("disk", tarfile.BLKTYPE, ""), ("run.desktop", F, b"[Desktop Entry]\n"), ("tool", F, b"#!/bin/sh\n"), ("good/fine.txt", F, b"fine"), ("line\nbreak", F, b"x"), ("shut", D, "")])
    tar(d / "several.tar.gz", [("one", F, b"1"), ("two", F, b"2")], "w:gz")
    tar(d / "single.tar.xz", [("single/a", F, b"a"), ("single/b", F, b"b"), ("single/same", H, "single/a")], "w:xz")
    (d / "note.txt.bz2").write_bytes(bz2.compress(b"a note"))
    (d / "fake.zip").write_bytes(b"this is only text " * 50)
    raw = bytearray((d / "holiday.zip").read_bytes()); raw[60:70] = b"0123456789"; (d / "damaged.zip").write_bytes(raw)
    whole = lzma.compress(os.urandom(400000)); (d / "cut.xz").write_bytes(whole[:200000])
    # Much smaller than what is in it, for stopping half way.
    with zipfile.ZipFile(d / "large.zip", "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
        with z.open("large.bin", "w", force_zip64=True) as f:
            for _ in range(1500): f.write(bytes(1 << 20))

def ask(prog, *args, password="", items=(), stop=0.0):
    p = subprocess.Popen([prog, "--archive-worker", *map(str, args)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    p.stdin.write(b"\0".join([password.encode(), *(str(i).encode() for i in items), b"", b""]) if items else password.encode() + b"\0\0"); p.stdin.flush()
    if stop: time.sleep(stop); p.stdout.close(); return p.wait(20), []
    out = p.stdout.read().decode()
    return p.wait(), [l.split("\x1f") for l in out.splitlines() if l[0] != "P"]

def check(prog, d):
    bad = []
    def want(ok, what):
        if not ok: bad.append(what); print("archive:", what, file=sys.stderr)
    def of(news, kind): return [n[1:] for n in news if n[0] == kind]
    out = d / "out"; out.mkdir()
    _, n = ask(prog, "list", d / "holiday.zip")
    want([e[4] for e in of(n, "E")] == ["Photos/Beach/one.txt", "Photos/Beach/two.txt", "Photos/Größe ☀.txt", "Photos/list.txt", "notes.txt"], f"list of holiday.zip: {n}")
    want(of(ask(prog, "list", d / "dos.zip")[1], "E")[0][4] == "Müsli.txt", "the name from DOS")
    # Nothing may get out of the folder.
    before = sorted(x.name for x in d.iterdir())
    code, n = ask(prog, "extract", d / "evil.tar", out, "")
    got = out / "evil"
    want(code == 0 and of(n, "D") == [[str(got)]], f"evil.tar: {n}")
    want(sorted(x.name for x in d.iterdir()) == before, "something escaped next to the archives")
    want(len(of(n, "B")) >= 5, f"too little was refused: {of(n, 'B')}")
    want((got / "good/fine.txt").read_text() == "fine", "fine.txt")
    want(not (got / "hole").exists() and not (got / "disk").exists() and not (got / "hard").exists(), "a device, a pipe or a link outward was made")
    want((got / "tool").stat().st_mode & 0o7777 & ~0o022 == 0o755, "the rights of tool")
    want((got / "run.desktop").stat().st_mode & 0o111 == 0, "a starter came out ready to run")
    want((got / "shut").stat().st_mode & 0o700 == 0o700, "a folder nobody can open")
    want((got / str(d).lstrip("/") / "absolute.txt").read_text() == "in", "the absolute path")
    # One thing keeps its name, several get a folder, and nothing is replaced.
    for name, first, second in [("several.tar.gz", "several", "several (2)"), ("single.tar.xz", "single", "single (2)"), ("note.txt.bz2", "note.txt", "note (2).txt")]:
        for w in (first, second): n = ask(prog, "extract", d / name, out, "")[1]; want(of(n, "D") == [[str(out / w)]], f"{name}: {n}")
    want((out / "note.txt").read_text() == "a note" and (out / "single/same").read_text() == "a", "what came out")
    n = ask(prog, "extract", d / "holiday.zip", out, "Photos", items=[0, 1])[1]
    want(of(n, "D") == [[str(out / "Beach")]] and len(list((out / "Beach").iterdir())) == 2, f"only the beach: {n}")
    # What cannot be read says why, and leaves nothing behind.
    for name, why in [("fake.zip", "unknown"), ("damaged.zip", "damaged"), ("cut.xz", "damaged"), ("none.zip", "missing")]:
        for job in [("extract", d / name, out, ""), ("test", d / name)]: code, n = ask(prog, *job); want(code == 1 and of(n, "X") and of(n, "X")[0][0] == why, f"{job[0]} {name}: {n}")
    want(of(ask(prog, "test", d / "holiday.zip")[1], "D") == [[""]], "holiday.zip is fine")
    # Every format, there and back.
    src = d / "Öffnen"; (src / "empty").mkdir(parents=True); (src / "text ☀.txt").write_text("hello" * 999); (src / "run.sh").write_text("#!/bin/sh\n"); (src / "run.sh").chmod(0o755)
    (src / "link").symlink_to("run.sh"); os.utime(src / "run.sh", (1600000000, 1600000000)); os.mkfifo(src / "pipe")
    for kind in ["zip", "7z", "tar", "tar.gz", "tar.xz", "tar.zst", "tar.bz2"]:
        a = d / f"made.{kind}"; n = ask(prog, "create", a, kind, "keep", items=[src, d / "evil.tar"])[1]
        want(of(n, "D") == [[str(a)]] and [m[0].endswith("pipe") for m in of(n, "M")] == [True], f"making {kind}: {n}")
        n = ask(prog, "extract", a, out, "")[1]; back = pathlib.Path(of(n, "D")[0][0]) / "Öffnen"
        want((back / "text ☀.txt").read_text() == "hello" * 999 and (back / "empty").is_dir() and os.readlink(back / "link") == "run.sh", f"reading {kind} back")
        want((back / "run.sh").stat().st_mode & 0o100 and abs((back / "run.sh").stat().st_mtime - 1600000000) < 3, f"rights and time in {kind}")
    want(of(ask(prog, "create", d / "made.tar.gz", "tar.gz", "keep", items=[src])[1], "D") == [[str(d / "made (2).tar.gz")]], "a name that is taken")
    # Passwords.
    a = d / "secret.zip"; n = ask(prog, "create", a, "zip", "keep", password="böse ☠", items=[src])[1]; want(of(n, "D"), f"secret.zip: {n}")
    want(b"hellohello" not in a.read_bytes(), "secret.zip is open")
    want(of(ask(prog, "create", d / "no.7z", "7z", "keep", password="x", items=[src])[1], "X")[0][0] == "encrypted" and not (d / "no.7z").exists(), "7z with a password was made openly")
    want(of(ask(prog, "list", a)[1], "K") == [["1"]], "secret.zip does not look locked")
    for word, says in [("", ""), ("wrong", "wrong")]: want(of(ask(prog, "extract", a, out, "", password=word)[1], "X") == [["password", says]], f"the password {word!r}")
    want(of(ask(prog, "test", a, password="böse ☠")[1], "D"), "the right password")
    # Stopped half way, and told apart from one that is through already.
    code, _ = ask(prog, "extract", d / "large.zip", out, "", stop=0.3); want(code == 1, "stopping")
    want(not (out / "large.bin").exists(), "large.bin was finished before it could be stopped")
    code, _ = ask(prog, "create", d / "stopped.tar.xz", "tar.xz", "keep", items=[d / "holiday.zip", d / "cut.xz", "/usr/lib"], stop=0.3); want(code == 1 and not (d / "stopped.tar.xz").exists(), "stopping while making")
    want(not [x for x in [*out.iterdir(), *d.iterdir()] if x.name.startswith(".bloody")], "unfinished work was left behind")
    return 1 if bad else 0

if __name__ == "__main__":
    if sys.argv[1] == "make": make(pathlib.Path(sys.argv[2]).resolve())
    else: sys.exit(check(sys.argv[2], pathlib.Path(sys.argv[3]).resolve()))
