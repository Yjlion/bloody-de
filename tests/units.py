#!/usr/bin/python3
"""Plays systemd, and on the system bus also firewalld. Usage: units.py DIR system|own. Writes to DIR/calls.
While DIR/refuse exists, nobody gives the password."""
import os, sys, dbus, dbus.lowlevel, dbus.mainloop.glib
from gi.repository import GLib

DIR, WHICH = sys.argv[1:]
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.bus.BusConnection(os.environ["DBUS_SYSTEM_BUS_ADDRESS" if WHICH == "system" else "DBUS_SESSION_BUS_ADDRESS"])
MANAGER, FIRE = "org.freedesktop.systemd1.Manager", "org.fedoraproject.FirewallD1"
units = {  # name: [description, active, sub, file state]
    "ssh.service": ["OpenBSD Secure Shell server", "active", "running", "enabled"], "broken.service": ["Makes trouble", "failed", "failed", "enabled"],
    "backup.timer": ["Daily backup", "active", "waiting", "enabled"], "dbus.service": ["D-Bus System Message Bus", "active", "running", "static"],
    "cups.service": ["CUPS Scheduler", "inactive", "dead", "disabled"], "firewalld.service": ["Firewall", "active", "running", "enabled"],
    "avahi-daemon.service": ["mDNS/DNS-SD", "active", "running", "enabled"], "avahi-daemon.socket": ["mDNS/DNS-SD", "active", "running", "enabled"],
} if WHICH == "system" else {"pipewire.service": ["Multimedia Service", "active", "running", "enabled"], "notes.service": ["Syncs my notes", "inactive", "dead", "disabled"]}
if WHICH == "system": units.update({f"job-{i}.service": [f"Job number {i}", "inactive", "dead", "static"] for i in range(200)})
zones = {z: {"services": s, "ports": p} for z, s, p in (("public", ["ssh", "dhcpv6-client"], []), ("home", ["ssh", "mdns", "samba-client"], [("8080", "tcp")]), ("trusted", [], []))}
fire = {"on": True, "default": "public", "faces": {"enp1s0": "public", "virbr0": "trusted"}}
kept = {z: {"services": list(v["services"]), "ports": list(v["ports"])} for z, v in zones.items()}

class Refused(Exception): pass
def note(*x):
    with open(f"{DIR}/calls", "a") as f: print(WHICH, *x, file=f)
def signal(path, iface, member, sig, *args):
    m = dbus.lowlevel.SignalMessage(path, iface, member); m.append(*args, signature=sig); bus.send_message(m)
def allowed():
    if os.path.exists(f"{DIR}/refuse"): raise Refused()

def turn(on):
    fire["on"] = on
    if on: bus.request_name(FIRE)
    else: bus.release_name(FIRE)

def systemd(member, a):
    if member == "ListUnits": return "a(ssssssouso)", [(n, u[0], "loaded", u[1], u[2], "", "/", 0, "", "/") for n, u in units.items() if u[1] != "inactive"]
    if member == "ListUnitFiles": return "a(ss)", [("/usr/lib/systemd/system/" + n, u[3]) for n, u in units.items()] + [("/usr/lib/systemd/system/getty@.service", "enabled")]
    if member == "Subscribe": return None
    note(member, [[str(y) for y in x] if isinstance(x, list) else str(bool(x)) if isinstance(x, dbus.Boolean) else str(x) for x in a]); allowed()
    if member in ("StartUnit", "StopUnit", "RestartUnit"):
        n, stop = str(a[0]), member == "StopUnit"
        def later():
            ok = n != "broken.service" or stop
            units[n][1:3] = ["inactive", "dead"] if stop else ["active", "running"] if ok else ["failed", "failed"]
            if n == "firewalld.service": turn(not stop)
            if n == "avahi-daemon.service": open(f"{DIR}/avahi-off", "w").close() if stop else os.path.exists(f"{DIR}/avahi-off") and os.remove(f"{DIR}/avahi-off")
            signal("/org/freedesktop/systemd1", MANAGER, "JobRemoved", "uoss", 7, "/org/freedesktop/systemd1/job/7", n, "done" if ok else "failed")
        GLib.timeout_add(200, later)
        return "o", "/org/freedesktop/systemd1/job/7"
    if member == "EnableUnitFiles": units[str(a[0][0])][3] = "enabled"; return "ba(sss)", True, dbus.Array([], signature="(sss)")
    if member == "DisableUnitFiles": units[str(a[0][0])][3] = "disabled"; return "a(sss)", dbus.Array([], signature="(sss)")

def firewalld(path, iface, member, a):
    a = [int(x) if isinstance(x, int) else str(x) for x in a]
    config = path.startswith("/org/fedoraproject/FirewallD1/config")
    if member == "getDefaultZone": return "s", fire["default"]
    if member == "getZones": return "as", list(zones)
    if member == "listServices": return "as", ["ssh", "dhcpv6-client", "mdns", "samba-client", "http", "https", "ipp", "kdeconnect", "minecraft", "mqtt", "nfs", "ntp", "rdp", "syncthing", "vnc-server"]
    if member == "getActiveZones":
        out = {}
        for i, z in fire["faces"].items(): out.setdefault(z, {"interfaces": []})["interfaces"].append(i)
        return "a{sa{sas}}", out
    if member == "getZoneSettings2":
        if os.path.exists(f"{DIR}/hide"): allowed()
        z = zones[a[0]]
        return "a{sv}", {"services": dbus.Array(z["services"], signature="s"), "ports": dbus.Array(z["ports"], signature="(ss)"), "target": "ACCEPT" if a[0] == "trusted" else "default"}
    if member == "getZoneByName": return "o", "/org/fedoraproject/FirewallD1/config/zone/" + str(list(zones).index(a[0]))
    note("kept" if config else "now", member, path.rsplit("/", 1)[-1] if config else "", a); allowed()
    if member == "setDefaultZone": fire["default"] = a[0]; signal("/org/fedoraproject/FirewallD1", FIRE, "DefaultZoneChanged", "s", a[0]); return None
    where = kept[list(zones)[int(path.rsplit("/", 1)[-1])]] if config else zones[a.pop(0)]
    if member == "changeZoneOfInterface": fire["faces"][a[0]] = [z for z in zones if zones[z] is where][0]
    if "Interface" in member: return ("s", "x") if not config else None
    what, new = ("services", a[0]) if "Service" in member else ("ports", (a[0], a[1]))
    if member.startswith("add"):
        if new in where[what]: raise Exception("ALREADY_ENABLED: so it is")
        where[what].append(new)
    else: where[what].remove(new)
    return None if config else ("s", "x")

def handle(_, m):
    if not isinstance(m, dbus.lowlevel.MethodCallMessage): return dbus.lowlevel.HANDLER_RESULT_NOT_YET_HANDLED
    path, iface, member, a = m.get_path(), m.get_interface(), m.get_member(), m.get_args_list(byte_arrays=False)
    try:
        out = systemd(member, a) if iface == MANAGER else firewalld(path, iface, member, a)
        r = dbus.lowlevel.MethodReturnMessage(m)
        if out: r.append(*out[1:], signature=out[0])
    except Refused: r = dbus.lowlevel.ErrorMessage(m, "org.freedesktop.DBus.Error.AccessDenied", "Permission denied")
    except Exception as e:
        if "ALREADY" not in str(e): note("ERROR", path, iface, member, repr(e))
        r = dbus.lowlevel.ErrorMessage(m, "org.fedoraproject.FirewallD1.Exception", str(e))
    bus.send_message(r)
    return dbus.lowlevel.HANDLER_RESULT_HANDLED

bus._register_object_path("/", handle, None, True)
bus.request_name("org.freedesktop.systemd1")
if WHICH == "system": bus.request_name(FIRE)
open(f"{DIR}/units-{WHICH}", "w").close()
GLib.MainLoop().run()
