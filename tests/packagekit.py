#!/usr/bin/python3
"""Plays PackageKit. Usage: packagekit.py DIR; writes DIR/calls, and DIR/packagekit when ready.
DIR/refuse means that nobody gives the password, DIR/slow that changes take their time, DIR/key that a source has a
new key."""
import os, sys, dbus, dbus.lowlevel, dbus.mainloop.glib
from gi.repository import GLib

DIR = sys.argv[1]
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.bus.BusConnection(os.environ["DBUS_SYSTEM_BUS_ADDRESS"])
PK, T = "org.freedesktop.PackageKit", "org.freedesktop.PackageKit.Transaction"
flag = lambda name: os.path.exists(f"{DIR}/{name}")
def note(*x):
    with open(f"{DIR}/calls", "a") as f: print("packagekit", *x, file=f)

# name: version, installed, summary, newer version
builtin_all = all
all = {"cowsay": ["3.03", False, "configurable talking cow", ""], "xcowsay": ["1.6", False, "Graphical configurable talking cow", ""], "cowsay-off": ["3.03", True, "configurable talking cow (offensive cows)", ""],
    "perl": ["5.40", False, "Larry Wall's language", ""], "labwc": ["0.9", True, "Wayland compositor", ""], "openssl": ["3.5.9", True, "Secure Sockets Layer toolkit", "3.5.10"], "bash": ["5.2", True, "GNU Bourne Again SHell", "5.3"], "eula-app": ["1", False, "wants a licence", ""]}
for i in range(300): all[f"lib{i:03}"] = ["1.0", True, f"library {i}", ""]
needs = {"cowsay": ["perl"]}
repos = {"main": ["Debian Trixie (main)", True], "extra": ["Extras", False]}
known, accepted, count = False, False, 0
pid = lambda n, new=False: f"{n};{all[n][3] if new else all[n][0]};all;{'installed:' if all[n][1] and not new else ''}main"
name = lambda i: str(i).split(";")[0]

class Transaction:
    def __init__(self, path): self.path, self.timer = path, None
    def send(self, member, sig, *a):
        m = dbus.lowlevel.SignalMessage(self.path, T, member); m.append(*a, signature=sig); bus.send_message(m)
    def far(self, n):
        m = dbus.lowlevel.SignalMessage(self.path, "org.freedesktop.DBus.Properties", "PropertiesChanged")
        m.append(T, {"Percentage": dbus.UInt32(n)}, [], signature="sa{sv}as"); bus.send_message(m)
    def end(self, code=1): self.timer = None; self.send("Finished", "uu", code, 5); return False
    def fail(self, code, text): self.send("ErrorCode", "us", code, text); return self.end(2)
    def packages(self, l): self.send("Packages", "a(uss)", dbus.Array([(dbus.UInt32(i), p, s) for i, p, s in l], signature="(uss)"))
    def change(self, what, l, do):
        """Shows what would happen, or does it."""
        if what & 4: self.packages(l); return self.end()
        if flag("refuse"): return self.fail(48, "Failed to obtain authentication.")
        steps = [0, 40, 80] if flag("slow") else [50]
        def step():
            if steps: self.far(steps.pop(0)); self.timer = GLib.timeout_add(3000 if flag("slow") else 50, step); return False
            do(); self.send("RequireRestart", "us", 4, "x") if any("openssl" in x[1] for x in l) else None
            return self.end()
        step()
    def call(self, member, a):
        global known, accepted
        if member == "SetHints": note(member, *[str(x) for x in a[0]]); return
        if member == "Cancel":
            note("Cancel")
            if self.timer: GLib.source_remove(self.timer); self.end(3)
            return
        note(member, *[[name(y) for y in x] if isinstance(x, list) else str(int(x)) if isinstance(x, int) else str(x) for x in a])
        if member == "SearchNames": self.packages([(1 if p[1] else 2, pid(n), p[2]) for n, p in all.items() if all_in(a[1], n)]); self.end()
        elif member == "GetPackages": self.packages([(1, pid(n), p[2]) for n, p in all.items() if p[1]]); self.end()
        elif member == "GetUpdates": self.packages([(dbus.UInt32(8 << 16 | 8) if n == "openssl" else 5, pid(n, True), p[2]) for n, p in all.items() if p[1] and p[3]]); self.end()
        elif member == "RefreshCache": self.end()
        elif member == "GetRepoList":
            for i, r in repos.items(): self.send("RepoDetail", "ssb", i, r[0], r[1])
            self.end()
        elif member == "RepoEnable":
            if flag("refuse"): return self.fail(48, "Failed to obtain authentication.")
            repos[str(a[0])][1] = bool(a[1]); self.end()
        elif member == "GetDetails":
            n = name(a[0][0]); self.send("Details", "a{sv}", {"package-id": a[0][0], "description": all[n][2] + ", described at length", "license": "GPL-3", "url": "https://example.org/" + n, "size": dbus.UInt64(1234567)}); self.end()
        elif member == "InstallPackages":
            n = name(a[1][0]); l = [n] + needs.get(n, [])
            if not a[0] & 4 and n == "xcowsay" and flag("key") and not known:
                self.send("RepoSignatureRequired", "sssssssu", a[1][0], "Extras", "https://example.org/key", "Extra Person <x@example.org>", "ABCD1234", "1111 2222 3333", "2026", 1); return self.end(4)
            if not a[0] & 4 and n == "eula-app" and not accepted:
                self.send("EulaRequired", "ssss", "eula-1", a[1][0], "Vendor", "You must be nice."); return self.end(5)
            if n == "cowsay-off": return self.fail(10, "already there")
            self.change(a[0], [(12, pid(x), all[x][2]) for x in l], lambda: [all[x].__setitem__(1, True) for x in l])
        elif member == "RemovePackages":
            n = name(a[1][0]); l = [n] + [k for k, v in needs.items() if n in v and all[k][1]]
            self.change(a[0], [(13, pid(x), all[x][2]) for x in l], lambda: [all[x].__setitem__(1, False) for x in l])
        elif member == "UpdatePackages":
            l = [name(x) for x in a[1]]
            self.change(a[0], [(11, pid(x, True), all[x][2]) for x in l], lambda: [all[x].__setitem__(slice(0, 4), [all[x][3], True, all[x][2], ""]) for x in l])
        elif member == "InstallSignature": known = True; self.end()
        elif member == "AcceptEula": accepted = True; self.end()
        else: raise Exception("unknown " + member)

def all_in(words, n): return len(words) > 0 and builtin_all(str(w) in n for w in words)
jobs = {}
def handle(_, m):
    global count
    if not isinstance(m, dbus.lowlevel.MethodCallMessage): return dbus.lowlevel.HANDLER_RESULT_NOT_YET_HANDLED
    path, member, a = m.get_path(), m.get_member(), m.get_args_list()
    r = dbus.lowlevel.MethodReturnMessage(m)
    if member == "CreateTransaction": count += 1; p = f"/{count}_test"; jobs[p] = Transaction(p); r.append(dbus.ObjectPath(p), signature="o"); bus.send_message(r)
    elif member == "Get": r.append("apt", signature="v"); bus.send_message(r)
    else:
        bus.send_message(r)
        try: jobs[path].call(member, a)
        except Exception as e: note("ERROR", member, repr(e)); jobs[path].fail(5, repr(e))
    return dbus.lowlevel.HANDLER_RESULT_HANDLED
bus._register_object_path("/", handle, None, True)
bus.request_name(PK)
open(f"{DIR}/packagekit", "w").close()
GLib.MainLoop().run()
