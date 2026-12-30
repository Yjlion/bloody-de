#!/usr/bin/python3
"""Asks the portal service like any program does: portal.py open|many|folder|save|names|app|shot [ARG], and prints the answer."""
import sys, dbus, dbus.mainloop.glib
from gi.repository import GLib

dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus, loop = dbus.SessionBus(), GLib.MainLoop()
desktop = bus.get_object("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop")
what, arg = sys.argv[1], (sys.argv + [""])[2]
token = f"t{abs(hash(' '.join(sys.argv)))}"
def plain(x): return {str(k): plain(v) for k, v in sorted(x.items())} if isinstance(x, dict) else [plain(e) for e in x] if isinstance(x, (list, tuple)) else bool(x) if isinstance(x, dbus.Boolean) else int(x) if isinstance(x, int) else str(x)
def answer(code, results):
    print(int(code), plain(results)); loop.quit()
bus.add_signal_receiver(answer, "Response", "org.freedesktop.portal.Request", path=f"/org/freedesktop/portal/desktop/request/{bus.get_unique_name()[1:].replace('.', '_')}/{token}")
path = lambda p: dbus.Array(p.encode() + b"\0", signature="y")
o = {"handle_token": token}
rule = lambda n, x: dbus.Struct((dbus.UInt32(n), x), signature="us")
kinds = [dbus.Struct((n, dbus.Array([rule(*r)], signature="(us)")), signature="sa(us)") for n, r in (("Everything", (0, "*")), ("Texts", (1, "text/plain")))]
chooser = dbus.Interface(desktop, "org.freedesktop.portal.FileChooser")
if what in ("open", "many"):
    o.update(filters=dbus.Array(kinds, signature="(sa(us))"), current_filter=kinds[1], multiple=what == "many", accept_label="_Take it", current_folder=path(arg),
             choices=dbus.Array([("crlf", "Convert", dbus.Array([], signature="(ss)"), "false"), ("enc", "Encoding", dbus.Array([("u8", "Unicode"), ("l1", "Western")], signature="(ss)"), "u8")], signature="(ssa(ss)s)"))
    chooser.OpenFile("", "Pick a text", o)
elif what == "folder": o.update(directory=True, current_folder=path(arg)); chooser.OpenFile("", "", o)
elif what == "save": o.update(current_name="résumé 1.txt", current_folder=path(arg)); chooser.SaveFile("", "Save the résumé", o)
elif what == "names": o.update(files=dbus.Array([path("a.txt"), path("b.txt")], signature="ay"), current_folder=path(arg)); chooser.SaveFiles("", "", o)
elif what == "app": o.update(ask=True); dbus.Interface(desktop, "org.freedesktop.portal.OpenURI").OpenURI("", arg, o)
elif what == "shot": dbus.Interface(desktop, "org.freedesktop.portal.Screenshot").Screenshot("", o)
elif what == "access":
    # The service only asks for programs in a sandbox, so this calls our side itself.
    ours = bus.get_object("org.freedesktop.impl.portal.desktop.bloody", "/org/freedesktop/portal/desktop", introspect=False)
    code, results = ours.AccessDialog(dbus.ObjectPath("/org/bloody/test"), "app", "", "Use the camera?", "Tester wants to see you.", "This can be changed later.", dbus.Dictionary({"grant_label": "_Let it"}, signature="sv"), dbus_interface="org.freedesktop.impl.portal.Access", signature="osssssa{sv}", timeout=20)
    print(int(code), plain(results)); sys.exit()
elif what == "look":
    print(plain(dbus.Interface(desktop, "org.freedesktop.portal.Settings").ReadAll(["org.freedesktop.*"]))); sys.exit()
elif what == "watch":
    bus.add_signal_receiver(lambda *a: (print(plain(a), flush=True)), "SettingChanged", "org.freedesktop.portal.Settings")
if what != "app" and what != "watch": GLib.timeout_add_seconds(20, lambda: (print("no answer"), loop.quit()))
else: GLib.timeout_add_seconds(int(arg) if arg.isdigit() else 8, loop.quit)
loop.run()
