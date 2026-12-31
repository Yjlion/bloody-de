#!/usr/bin/python3
"""Plays a GVfs volume monitor with one encrypted USB stick. Usage: drives.py DIR; the stick is DIR/stick, and
DIR/calls says what was asked for. The real monitor needs hardware, which tests/vm.py has."""
import base64, sys, dbus, dbus.lowlevel, dbus.service, dbus.mainloop.glib
from gi.repository import GLib

DIR = sys.argv[1]
NAME, PATH, IFACE = "org.bloody.TestVolumeMonitor", "/org/gtk/Private/RemoteVolumeMonitor", "org.gtk.Private.RemoteVolumeMonitor"
D, V, M = "a(ssssbbbbbbbbuasa{ss}sa{sv})", "a(ssssssbbssa{ss}sa{sv})", "a(ssssssbsassa{sv})"
none = lambda sig: dbus.Dictionary({}, signature=sig)

class Monitor(dbus.service.Object):
    mounted, waiting = False, None

    def note(self, *x):
        with open(f"{DIR}/calls", "a") as f: print(*x, file=f)

    @dbus.service.method(IFACE, out_signature=D + V + M)
    def List(self):
        drives = [("d1", "USB", "", "", True, False, True, True, True, False, False, True, 0, ["v1"], none("ss"), "", none("sv"))]
        volumes = [("v1", "Reisefotos", "", "", "", "", True, False, "d1", "m1" if self.mounted else "", none("ss"), "", none("sv"))]
        mounts = [("m1", "Reisefotos", "", "", "", f"file://{DIR}/stick", True, "v1", dbus.Array([], signature="s"), "", none("sv"))] if self.mounted else []
        return dbus.Array(drives, signature=D[1:]), dbus.Array(volumes, signature=V[1:]), dbus.Array(mounts, signature=M[1:])

    @dbus.service.method(IFACE, in_signature="ssus", async_callbacks=("ok", "bad"), sender_keyword="who")
    def VolumeMount(self, id, cancel, flags, op, ok, bad, who):
        self.waiting = (ok, bad, who, op)
        self.ask(who, op, "Enter a passphrase to unlock the volume\nThe passphrase is needed to access encrypted data on “Reisefotos”.", "", "", 9)

    @dbus.service.method(IFACE, in_signature="sisssiib")
    def MountOpReply(self, op, result, user, domain, password, save, choice, anonymous):
        ok, bad, who, mine = self.waiting
        word = base64.b64decode(password)
        self.note("password", int(result), word)
        if result != 0: return bad(dbus.DBusException("cancelled", name="org.gtk.GDBus.UnmappedGError.Quark._g_2dio_2derror_2dquark.Code30"))
        if word != "schlüssel".encode() + b"\0": return bad(dbus.DBusException("Error unlocking: wrong passphrase", name="org.gtk.GDBus.UnmappedGError.Quark._g_2dio_2derror_2dquark.Code0"))
        self.mounted = True; self.MountAdded(NAME, "m1"); ok()

    @dbus.service.method(IFACE, in_signature="ssus")
    def DriveEject(self, id, cancel, flags, op):
        self.note("eject", id); self.mounted = False; self.MountRemoved(NAME, "m1")

    @dbus.service.signal(IFACE, signature="ss")
    def MountAdded(self, name, id): pass
    @dbus.service.signal(IFACE, signature="ss")
    def MountRemoved(self, name, id): pass
    def ask(self, who, op, *rest):
        m = dbus.lowlevel.SignalMessage(PATH, IFACE, "MountOpAskPassword"); m.set_destination(who); m.append(NAME, op, *rest, signature="sssssu"); self.connection.send_message(m)

dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus(); name = dbus.service.BusName(NAME, bus)
Monitor(bus, PATH)
GLib.MainLoop().run()
